#include "debug_commands.hpp"

#include "blacksite/debug/disassembly.hpp"
#include "blacksite/debug/session.hpp"

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <csignal>
#include <deque>
#include <iomanip>
#include <limits>
#include <ostream>
#include <sstream>
#include <string_view>
#include <sys/syscall.h>
#include <unistd.h>

namespace blacksite::shell {
namespace {

using namespace debug;
volatile std::sig_atomic_t interrupted = 0;
void interrupt(int signal) { interrupted = signal; }

struct InterruptHandler {
    struct sigaction previous {};
    bool ready{};
    InterruptHandler()
    {
        struct sigaction action {};
        action.sa_handler = interrupt;
        ::sigemptyset(&action.sa_mask);
        ready = ::sigaction(SIGINT, &action, &previous) == 0;
    }
    ~InterruptHandler() { if (ready) { ::sigaction(SIGINT, &previous, nullptr); } }
};

std::optional<std::uint64_t> number(std::string_view text)
{
    int base = 10;
    if (text.starts_with("0x") || text.starts_with("0X")) { text.remove_prefix(2); base = 16; }
    if (text.empty()) { return std::nullopt; }
    std::uint64_t result{};
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, result, base);
    return parsed.ec == std::errc{} && parsed.ptr == end ? std::optional{result} : std::nullopt;
}

std::string hex(std::uint64_t value)
{
    std::ostringstream text;
    text << "0x" << std::hex << value;
    return text.str();
}

std::string description(Stop stop)
{
    switch (stop.kind) {
    case StopKind::exec: return "Stopped after exec";
    case StopKind::breakpoint: return "Breakpoint at " + hex(stop.address);
    case StopKind::step: return "Single-step stop";
    case StopKind::signal: return "Stopped on signal " + std::to_string(stop.value);
    case StopKind::syscall: return "Syscall stop";
    case StopKind::paused: return "Paused";
    case StopKind::exited: return "Exited with status " + std::to_string(stop.value);
    case StopKind::terminated: return "Terminated by signal " + std::to_string(stop.value);
    }
    return "Unknown stop";
}

int exit_status(Stop stop)
{
    return stop.kind == StopKind::exited ? stop.value : stop.kind == StopKind::terminated ? 128 + stop.value : 0;
}

std::string syscall_name(std::uint64_t id)
{
    switch (id) {
    case SYS_read: return "read";
    case SYS_write: return "write";
    case SYS_openat: return "openat";
    case SYS_close: return "close";
    case SYS_getpid: return "getpid";
    case SYS_execve: return "execve";
    case SYS_exit: return "exit";
    case SYS_exit_group: return "exit_group";
    case SYS_mmap: return "mmap";
    case SYS_munmap: return "munmap";
    case SYS_mprotect: return "mprotect";
    case SYS_brk: return "brk";
    case SYS_futex: return "futex";
    default: return "syscall#" + std::to_string(id);
    }
}

int trace(Session& session, std::ostream& output, std::ostream& errors)
{
    std::string active;
    while (session.stopped() && output) {
        interrupted = 0;
        const auto stop = session.resume(Action::syscall, &interrupted);
        if (!stop) { errors << "blacksite: trace: " << stop.error() << '\n'; return 1; }
        if (interrupted) { return 130; }
        if (stop->kind == StopKind::syscall) {
            const auto call = session.syscall();
            if (!call) { errors << "blacksite: trace: " << call.error() << '\n'; return 1; }
            if (call->entering) {
                active = syscall_name(call->number);
                output << "enter " << active << " (" << call->number << ")";
                for (const auto argument : call->arguments) { output << ' ' << hex(argument); }
                output << '\n';
            } else {
                output << "leave " << (active.empty() ? "?" : active) << " = " << call->result
                       << (call->error ? " (error)" : "") << '\n';
                active.clear();
            }
        } else {
            output << description(*stop) << '\n';
            if (stop->kind == StopKind::exec) { active.clear(); }
        }
        output.flush();
    }
    return output ? exit_status(session.stop()) : 1;
}

std::expected<std::optional<std::string>, std::string> read_line()
{
    std::string value;
    for (;;) {
        char byte{};
        const auto count = ::read(STDIN_FILENO, &byte, 1);
        if (count < 0) {
            if (errno == EINTR && interrupted) { return std::optional<std::string>{std::string{}}; }
            if (errno == EINTR) { continue; }
            return std::unexpected("could not read debugger input");
        }
        if (count == 0) { return value.empty() ? std::nullopt : std::optional{std::move(value)}; }
        if (byte == '\n') { return std::optional{std::move(value)}; }
        if (value.size() >= 4096) { return std::unexpected("debugger command exceeds 4096 bytes"); }
        value += byte;
    }
}

void print_registers(const user_regs_struct& r, std::ostream& output)
{
    output << "RIP " << hex(r.rip) << "  RSP " << hex(r.rsp) << "  RBP " << hex(r.rbp) << '\n'
           << "RAX " << hex(r.rax) << "  RBX " << hex(r.rbx) << "  RCX " << hex(r.rcx) << "  RDX " << hex(r.rdx) << '\n'
           << "RSI " << hex(r.rsi) << "  RDI " << hex(r.rdi) << "  R8  " << hex(r.r8) << "  R9  " << hex(r.r9) << '\n'
           << "R10 " << hex(r.r10) << "  R11 " << hex(r.r11) << "  R12 " << hex(r.r12) << "  R13 " << hex(r.r13) << '\n'
           << "R14 " << hex(r.r14) << "  R15 " << hex(r.r15) << "  RFLAGS " << hex(r.eflags) << '\n';
}

std::string safe_text(std::string text)
{
    for (auto& character : text) {
        if (static_cast<unsigned char>(character) < 32 || character == 127) { character = '?'; }
    }
    return text;
}

std::expected<void, std::string> print_disassembly(Session& session, std::uint64_t address, std::size_t count,
                                                   std::ostream& output)
{
    const auto maps = session.mappings();
    if (!maps) { return std::unexpected(maps.error()); }
    const auto row = std::ranges::find_if(*maps, [&](const auto& mapping) {
        return address >= mapping.begin && address < mapping.end;
    });
    if (row == maps->end()) { return std::unexpected("address is outside mapped memory"); }
    const auto bytes = session.memory(address, static_cast<std::size_t>(std::min<std::uint64_t>(row->end - address, count * 15)));
    if (!bytes) { return std::unexpected(bytes.error()); }
    const auto instructions = disassemble(*bytes, address, count);
    if (!instructions) { return std::unexpected(instructions.error()); }
    for (const auto& instruction : *instructions) {
        output << hex(instruction.address) << "  " << instruction.mnemonic << ' ' << instruction.operands << '\n';
    }
    return {};
}

int console(Session& session, std::ostream& output, std::ostream& errors)
{
    std::deque<std::string> history;
    const auto log = [&](std::string event) {
        if (history.size() == 128) { history.pop_front(); }
        history.push_back(std::move(event));
        output << history.back() << '\n';
    };
    log("PID " + std::to_string(session.pid()) + " " + description(session.stop()));
    while (session.stopped()) {
        output << "debug> " << std::flush;
        interrupted = 0;
        const auto line = read_line();
        if (!line) { errors << "blacksite: debug: " << line.error() << '\n'; return 1; }
        if (!*line) { break; }
        if (interrupted) { output << '\n'; continue; }
        std::istringstream words{**line};
        std::string command, first, second, extra;
        if (!(words >> command)) { continue; }
        words >> first >> second >> extra;
        const auto only = first.empty();
        const auto error = [&](std::string_view message) { errors << "blacksite: debug: " << message << '\n'; };
        if (command == "help" && only) {
            output << "regs | maps | memory ADDRESS [BYTES] | disasm [ADDRESS [COUNT]]\n"
                   << "break ADDRESS | delete ADDRESS | breakpoints | step | continue | events | detach | quit\n"
                   << "Ctrl+C pauses a running target. Addresses may use a 0x prefix.\n";
        } else if ((command == "step" || command == "continue" || command == "c" || command == "s") && only) {
            const auto mode = command == "step" || command == "s" ? Action::step : Action::run;
            const auto stopped = session.resume(mode, &interrupted);
            if (stopped) { log(description(*stopped)); } else { error(stopped.error()); }
        } else if (command == "regs" && only) {
            const auto regs = session.registers();
            if (regs) { print_registers(*regs, output); } else { error(regs.error()); }
        } else if (command == "maps" && only) {
            const auto rows = session.mappings();
            if (!rows) { error(rows.error()); continue; }
            for (const auto& row : *rows) {
                output << hex(row.begin) << '-' << hex(row.end) << ' ' << row.permission << ' '
                       << hex(row.offset) << ' ' << safe_text(row.path) << '\n';
            }
        } else if ((command == "memory" || command == "disasm") && extra.empty()) {
            auto address = number(first);
            const bool assembly = command == "disasm";
            const auto count = second.empty() ? std::optional<std::uint64_t>{assembly ? 8U : 64U} : number(second);
            if (assembly && first.empty()) {
                const auto regs = session.registers();
                if (!regs) { error(regs.error()); continue; }
                address = regs->rip;
            }
            if (!address || !count || *count == 0 || *count > (assembly ? 128U : 4096U)) {
                error("invalid address or count");
                continue;
            }
            if (assembly) {
                if (auto result = print_disassembly(session, *address, static_cast<std::size_t>(*count), output); !result) {
                    error(result.error());
                }
                continue;
            }
            const auto bytes = session.memory(*address, static_cast<std::size_t>(*count));
            if (!bytes) { error(bytes.error()); continue; }
            for (std::size_t i = 0; i < bytes->size(); i += 16) {
                std::ostringstream row;
                row << hex(*address + i) << "  " << std::hex << std::setfill('0');
                const auto chunk = std::span{*bytes}.subspan(i, std::min<std::size_t>(16, bytes->size() - i));
                for (const auto byte : chunk) { row << std::setw(2) << static_cast<unsigned>(byte) << ' '; }
                output << row.str() << '\n';
            }
        } else if ((command == "break" || command == "delete") && second.empty()) {
            const auto address = number(first);
            if (!address) { error("expected an address"); continue; }
            const auto result = command == "break" ? session.add_breakpoint(*address)
                                                    : session.delete_breakpoint(*address);
            if (result) { log((command == "break" ? "Set breakpoint " : "Deleted breakpoint ") + hex(*address)); }
            else { error(result.error()); }
        } else if (command == "breakpoints" && only) {
            for (const auto address : session.breakpoints()) { output << hex(address) << '\n'; }
        } else if (command == "events" && only) {
            for (const auto& event : history) { output << event << '\n'; }
        } else if (command == "detach" && only) {
            if (auto detached = session.detach(); !detached) { error(detached.error()); continue; }
            log("Detached");
            return 0;
        } else if (command == "quit" && only) {
            return 0;
        } else {
            error("invalid debugger command. Type help for the command list.");
        }
    }
    return exit_status(session.stop());
}

}  // namespace

int run_debug_command(std::span<const std::string> args, std::ostream& output, std::ostream& errors)
{
    if (args.size() < 2 || args[1].empty()) {
        errors << "blacksite: usage: debug PROGRAM [ARGS...] | debug --attach PID | trace PROGRAM [ARGS...]\n";
        return 2;
    }
    InterruptHandler handler;
    if (!handler.ready) { errors << "blacksite: could not configure debugger interrupt handling\n"; return 1; }
    const bool tracing = args[0] == "trace";
    if (args[1] == "--attach") {
        const auto pid = args.size() == 3 ? number(args[2]) : std::nullopt;
        if (tracing || !pid || *pid <= 1 || *pid > static_cast<std::uint64_t>(std::numeric_limits<pid_t>::max())) {
            errors << "blacksite: usage: debug --attach PID\n";
            return 2;
        }
        auto attached = Session::attach(static_cast<pid_t>(*pid));
        if (!attached) { errors << "blacksite: debug: " << attached.error() << '\n'; return 1; }
        return console(*attached, output, errors);
    }
    auto session = Session::launch(args.subspan(1));
    if (!session) { errors << "blacksite: " << args[0] << ": " << session.error() << '\n'; return 1; }
    if (!session->stopped()) { return exit_status(session->stop()); }
    return tracing ? trace(*session, errors, errors) : console(*session, output, errors);
}

}  // namespace blacksite::shell
