#include "blacksite/debug/session.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <linux/audit.h>
#include <limits>
#include <spawn.h>
#include <sstream>
#include <system_error>
#include <sys/ptrace.h>
#include <sys/wait.h>
#include <unistd.h>
#include <utility>

namespace blacksite::debug {
namespace {

std::unexpected<std::string> failure(std::string_view call, int error = errno)
{
    return std::unexpected(std::string{call} + ": " + std::generic_category().message(error));
}

long control(__ptrace_request request, pid_t pid, std::uintptr_t address = 0, std::uintptr_t data = 0)
{
    return ::ptrace(request, pid, reinterpret_cast<void*>(address), reinterpret_cast<void*>(data));
}

std::expected<unsigned long, std::string> peek(pid_t pid, std::uint64_t address)
{
    errno = 0;
    const auto value = control(PTRACE_PEEKDATA, pid, address);
    if (value == -1 && errno != 0) { return failure("read tracee memory"); }
    return static_cast<unsigned long>(value);
}

std::expected<void, std::string> replace_byte(pid_t pid, std::uint64_t address, std::uint8_t expected, std::uint8_t value)
{
    const auto aligned = address - address % sizeof(long);
    const auto shift = static_cast<unsigned>(address - aligned) * 8U;
    const auto word = peek(pid, aligned);
    if (!word) { return std::unexpected(word.error()); }
    if (((*word >> shift) & 255UL) != expected) {
        return std::unexpected("breakpoint byte no longer matches");
    }
    const auto replacement = (*word & ~(255UL << shift)) | (static_cast<unsigned long>(value) << shift);
    if (control(PTRACE_POKETEXT, pid, aligned, replacement) < 0) { return failure("write breakpoint"); }
    return {};
}

bool parse_address(std::string_view text, std::uint64_t& address)
{
    const auto end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, address, 16);
    return result.ec == std::errc{} && result.ptr == end;
}

constexpr unsigned options = PTRACE_O_TRACESYSGOOD | PTRACE_O_TRACEEXEC;
constexpr std::uint8_t trap = 0xcc;

}  // namespace

int run_target(int argc, char** argv)
{
    if (argc < 1 || !argv[0] || !*argv[0]) { ::_exit(2); }
    if (control(PTRACE_TRACEME, 0) < 0 || ::raise(SIGSTOP) != 0) {
        std::cerr << "blacksite: ptrace launch: " << std::generic_category().message(errno) << '\n';
        ::_exit(126);
    }
    ::execvp(argv[0], argv);
    const auto error = errno;
    std::cerr << "blacksite: debug target: " << std::generic_category().message(error) << '\n';
    ::_exit(error == ENOENT ? 127 : 126);
}

std::expected<Session, std::string> Session::launch(std::span<const std::string> args)
{
    if (args.empty() || args.front().empty()) { return std::unexpected("expected a program"); }
    std::vector<std::string> words{"/proc/self/exe", "--debug-target"};
    words.insert(words.end(), args.begin(), args.end());
    std::vector<char*> argv;
    for (auto& word : words) { argv.push_back(word.data()); }
    argv.push_back(nullptr);
    pid_t pid{};
    const int error = ::posix_spawn(&pid, argv[0], nullptr, nullptr, argv.data(), environ);
    if (error != 0) { return failure("spawn debug target", error); }
    Session result{pid, true};
    const auto ready = result.wait(Action::run);
    if (!ready) { return std::unexpected(ready.error()); }
    if (!result.stopped_ || ready->kind != StopKind::signal || ready->value != SIGSTOP) {
        return std::unexpected("target did not enter the initial ptrace stop");
    }
    if (control(PTRACE_SETOPTIONS, pid, 0, options | PTRACE_O_EXITKILL) < 0) { return failure("set ptrace options"); }
    if (auto started = result.start(Action::run, 0); !started) { return std::unexpected(started.error()); }
    const auto stopped = result.wait(Action::run);
    if (!stopped) { return std::unexpected(stopped.error()); }
    if (result.stopped_) {
        if (auto regs = result.registers(); !regs) { return std::unexpected(regs.error()); }
    }
    return result;
}

std::expected<Session, std::string> Session::attach(pid_t pid)
{
    if (pid <= 1 || pid == ::getpid() || pid == ::getppid()) {
        return std::unexpected("expected an eligible target PID");
    }
    if (control(PTRACE_SEIZE, pid, 0, options) < 0) { return failure("attach"); }
    Session result{pid, false};
    if (control(PTRACE_INTERRUPT, pid) < 0) { return failure("pause attached target"); }
    if (auto stopped = result.wait(Action::run); !stopped) { return std::unexpected(stopped.error()); }
    if (!result.stopped_) { return std::unexpected("target exited during attach"); }
    if (auto regs = result.registers(); !regs) { return std::unexpected(regs.error()); }
    return result;
}

Session::Session(Session&& source) noexcept
    : pid_{std::exchange(source.pid_, 0)}, owned_{source.owned_}, stopped_{source.stopped_}, last_{source.last_},
      pending_signal_{source.pending_signal_}, pending_pause_signal_{source.pending_pause_signal_}, breakpoints_{std::move(source.breakpoints_)},
      pending_breakpoint_{source.pending_breakpoint_}
{
}

Session::~Session()
{
    if (pid_ <= 0) { return; }
    if (owned_) {
        ::kill(pid_, SIGKILL);
        int status{};
        while (::waitpid(pid_, &status, __WALL) < 0 && errno == EINTR) {}
    } else {
        if (!stopped_ && control(PTRACE_INTERRUPT, pid_) == 0) { static_cast<void>(wait(Action::run)); }
        if (stopped_) { static_cast<void>(detach()); }
    }
}

std::expected<void, std::string> Session::start(Action action, int signal)
{
    if (!stopped_) { return std::unexpected("target is not stopped"); }
    const auto request = action == Action::run ? PTRACE_CONT : action == Action::step ? PTRACE_SINGLESTEP : PTRACE_SYSCALL;
    if (control(request, pid_, 0, static_cast<std::uintptr_t>(signal)) < 0) { return failure("resume tracee"); }
    stopped_ = false;
    pending_signal_ = 0;
    return {};
}

std::expected<Stop, std::string> Session::wait(Action action, const volatile std::sig_atomic_t* interrupt)
{
    int status{};
    bool pause_requested = false;
    for (;;) {
        pid_t ready = 0;
        if (interrupt && *interrupt != 0 && !pause_requested) {
            pause_requested = true;
            ready = ::waitpid(pid_, &status, __WALL | WNOHANG);
            if (ready == 0) {
                if (owned_) {
                    pending_pause_signal_ = ::kill(pid_, SIGSTOP) == 0 || pending_pause_signal_;
                } else {
                    control(PTRACE_INTERRUPT, pid_);
                }
            }
        }
        if (ready == 0) { ready = ::waitpid(pid_, &status, __WALL); }
        if (ready < 0) {
            if (errno == EINTR) { continue; }
            return failure("wait for tracee");
        }
        if (pending_pause_signal_ && WIFSTOPPED(status) && WSTOPSIG(status) == SIGSTOP) {
            siginfo_t info{};
            if (::ptrace(PTRACE_GETSIGINFO, pid_, nullptr, &info) == 0 && info.si_pid == ::getpid()) {
                pending_pause_signal_ = false;
                // The terminal may deliver SIGINT to the target before our SIGSTOP.
                // After that pause is reported, drain the duplicate stop on resume.
                if (!pause_requested) {
                    stopped_ = true;
                    if (auto resumed = start(action, 0); !resumed) { return std::unexpected(resumed.error()); }
                    continue;
                }
            }
        }
        break;
    }
    if (WIFEXITED(status) || WIFSIGNALED(status)) {
        last_ = WIFEXITED(status) ? Stop{StopKind::exited, WEXITSTATUS(status)}
                                  : Stop{StopKind::terminated, WTERMSIG(status)};
        stopped_ = false;
        pid_ = 0;
        return last_;
    }
    if (!WIFSTOPPED(status)) { return std::unexpected("unexpected tracee wait status"); }
    stopped_ = true;
    const auto signal = WSTOPSIG(status);
    const auto event = static_cast<unsigned>(status) >> 16;
    if (event == PTRACE_EVENT_EXEC) {
        breakpoints_.clear();
        pending_breakpoint_.reset();
        last_ = {StopKind::exec};
    } else if (event == PTRACE_EVENT_STOP
               || (interrupt && *interrupt != 0 && (signal == SIGSTOP || signal == SIGINT))) {
        last_ = {StopKind::paused};
    } else if (signal == (SIGTRAP | 0x80)) {
        last_ = {StopKind::syscall};
    } else {
        siginfo_t info{};
        const bool has_info = ::ptrace(PTRACE_GETSIGINFO, pid_, nullptr, &info) == 0;
        if (signal == SIGTRAP && has_info && action == Action::step && info.si_code == TRAP_TRACE) {
            last_ = {StopKind::step};
        } else if (signal == SIGTRAP && has_info && (info.si_code == TRAP_BRKPT || info.si_code == SI_KERNEL)) {
            auto regs = registers();
            if (!regs) { return std::unexpected(regs.error()); }
            const auto address = regs->rip == 0 ? 0 : regs->rip - 1;
            if (const auto found = breakpoints_.find(address); found != breakpoints_.end() && found->second.armed) {
                if (auto restored = set_trap(address, false); !restored) { return std::unexpected(restored.error()); }
                regs->rip = address;
                if (::ptrace(PTRACE_SETREGS, pid_, nullptr, &*regs) < 0) { return failure("rewind instruction pointer"); }
                pending_breakpoint_ = address;
                last_ = {StopKind::breakpoint, 0, address};
                return last_;
            }
            pending_signal_ = signal;
            last_ = {StopKind::signal, signal};
        } else {
            // Group stops do not carry a delivery signal.
            pending_signal_ = has_info && signal != SIGSTOP ? signal : 0;
            last_ = {StopKind::signal, signal};
        }
    }
    return last_;
}

std::expected<Stop, std::string> Session::resume(Action action, const volatile std::sig_atomic_t* interrupt)
{
    if (!breakpoints_.empty()) {
        if (auto single = require_single_thread(); !single) { return std::unexpected(single.error()); }
    }
    if (pending_breakpoint_) {
        const auto address = *pending_breakpoint_;
        if (auto started = start(Action::step, pending_signal_); !started) { return std::unexpected(started.error()); }
        auto step = wait(Action::step, interrupt);
        if (!step || !stopped_) { return step; }
        if (!pending_breakpoint_) { return step; }  // exec invalidated the old breakpoint
        auto regs = registers();
        if (!regs) { return std::unexpected(regs.error()); }
        if (step->kind == StopKind::step || regs->rip != address) {
            pending_breakpoint_.reset();
            if (auto armed = set_trap(address, true); !armed) { return std::unexpected(armed.error()); }
        }
        if (action == Action::step || step->kind != StopKind::step) { return step; }
    }
    if (auto started = start(action, pending_signal_); !started) { return std::unexpected(started.error()); }
    return wait(action, interrupt);
}

std::expected<void, std::string> Session::detach()
{
    if (!stopped_) { return std::unexpected("target is not stopped"); }
    for (const auto& [address, breakpoint] : breakpoints_) {
        if (breakpoint.armed) {
            if (auto restored = set_trap(address, false); !restored) { return restored; }
        }
    }
    if (control(PTRACE_DETACH, pid_, 0, static_cast<std::uintptr_t>(pending_signal_)) < 0) {
        return failure("detach");
    }
    pid_ = 0;
    stopped_ = false;
    return {};
}

std::expected<user_regs_struct, std::string> Session::registers() const
{
    if (!stopped_) { return std::unexpected("target is not stopped"); }
    user_regs_struct regs{};
    if (::ptrace(PTRACE_GETREGS, pid_, nullptr, &regs) < 0) { return failure("read registers"); }
    if (regs.cs != 0x33) { return std::unexpected("only native Linux x86-64 targets are supported"); }
    return regs;
}

std::expected<std::vector<Mapping>, std::string> Session::mappings() const
{
    if (!stopped_) { return std::unexpected("target is not stopped"); }
    std::ifstream input{"/proc/" + std::to_string(pid_) + "/maps"};
    if (!input) { return std::unexpected("process maps are unavailable"); }
    std::vector<Mapping> values;
    for (std::string line; std::getline(input, line);) {
        std::istringstream stream{line};
        std::string range, offset, device, inode;
        Mapping value{};
        if (!(stream >> range >> value.permission >> offset >> device >> inode)) { continue; }
        const auto split = range.find('-');
        if (split == range.npos || !parse_address(std::string_view{range}.substr(0, split), value.begin)
            || !parse_address(std::string_view{range}.substr(split + 1), value.end) || value.begin >= value.end
            || !parse_address(offset, value.offset)) { continue; }
        std::getline(stream >> std::ws, value.path);
        values.push_back(std::move(value));
    }
    return values;
}

std::expected<std::vector<std::uint8_t>, std::string> Session::memory(std::uint64_t address, std::size_t count) const
{
    if (!stopped_) { return std::unexpected("target is not stopped"); }
    if (count > 4096 || count > std::numeric_limits<std::uint64_t>::max() - address) {
        return std::unexpected("invalid memory range");
    }
    std::vector<std::uint8_t> bytes;
    bytes.reserve(count);
    while (bytes.size() < count) {
        const auto current = address + bytes.size();
        const auto aligned = current - current % sizeof(long);
        const auto word = peek(pid_, aligned);
        if (!word) { return std::unexpected(word.error()); }
        std::array<std::uint8_t, sizeof(long)> buffer{};
        std::memcpy(buffer.data(), &*word, sizeof(long));
        const auto first = static_cast<std::size_t>(current - aligned);
        const auto amount = std::min(buffer.size() - first, count - bytes.size());
        bytes.insert(bytes.end(), buffer.begin() + static_cast<std::ptrdiff_t>(first),
                      buffer.begin() + static_cast<std::ptrdiff_t>(first + amount));
    }
    return bytes;
}

std::expected<Syscall, std::string> Session::syscall() const
{
    if (!stopped_ || last_.kind != StopKind::syscall) { return std::unexpected("not at a syscall stop"); }
    struct __ptrace_syscall_info info {};
    if (control(PTRACE_GET_SYSCALL_INFO, pid_, sizeof(info), reinterpret_cast<std::uintptr_t>(&info)) < 0) {
        return failure("read syscall information");
    }
    if (info.arch != AUDIT_ARCH_X86_64) { return std::unexpected("unsupported syscall architecture"); }
    if (info.op == PTRACE_SYSCALL_INFO_ENTRY) {
        if ((info.entry.nr & 0x40000000U) != 0) { return std::unexpected("x32 syscall ABI is unsupported"); }
        Syscall entry{true, info.entry.nr, 0, false, {}};
        std::ranges::copy(info.entry.args, entry.arguments.begin());
        return entry;
    }
    if (info.op == PTRACE_SYSCALL_INFO_EXIT) { return Syscall{false, 0, info.exit.rval, info.exit.is_error != 0, {}}; }
    return std::unexpected("unrecognized syscall stop");
}

std::expected<void, std::string> Session::require_single_thread() const
{
    std::error_code error;
    std::size_t count = 0;
    for (std::filesystem::directory_iterator entry{"/proc/" + std::to_string(pid_) + "/task", error}, end;
         !error && entry != end; entry.increment(error)) {
        if (++count > 1) { return std::unexpected("software breakpoints require a single-threaded target"); }
    }
    if (error || count != 1) { return std::unexpected("could not verify target thread count"); }
    return {};
}

std::expected<void, std::string> Session::set_trap(std::uint64_t address, bool armed)
{
    auto& point = breakpoints_.at(address);
    if (auto changed = replace_byte(pid_, address, armed ? point.original : trap, armed ? trap : point.original); !changed) {
        return changed;
    }
    point.armed = armed;
    return {};
}

std::expected<void, std::string> Session::add_breakpoint(std::uint64_t address)
{
    if (!owned_) { return std::unexpected("software breakpoints require a debugger-launched target"); }
    if (breakpoints_.contains(address)) { return std::unexpected("breakpoint already exists"); }
    if (breakpoints_.size() >= 256) { return std::unexpected("breakpoint table is full"); }
    if (auto single = require_single_thread(); !single) { return single; }
    const auto maps = mappings();
    if (!maps) { return std::unexpected(maps.error()); }
    if (std::ranges::none_of(*maps, [&](const auto& row) {
        return address >= row.begin && address < row.end && row.permission.contains('x');
    })) { return std::unexpected("breakpoint address is outside executable mappings"); }
    const auto original = memory(address, 1);
    if (!original) { return std::unexpected(original.error()); }
    if (original->front() == trap) { return std::unexpected("address already contains an INT3 instruction"); }
    breakpoints_.emplace(address, Breakpoint{original->front(), false});
    if (auto armed = set_trap(address, true); !armed) {
        breakpoints_.erase(address);
        return armed;
    }
    return {};
}

std::expected<void, std::string> Session::delete_breakpoint(std::uint64_t address)
{
    const auto found = breakpoints_.find(address);
    if (found == breakpoints_.end()) { return std::unexpected("no breakpoint at that address"); }
    if (found->second.armed) {
        if (auto restored = set_trap(address, false); !restored) { return restored; }
    }
    if (pending_breakpoint_ == address) { pending_breakpoint_.reset(); }
    breakpoints_.erase(found);
    return {};
}

std::vector<std::uint64_t> Session::breakpoints() const
{
    std::vector<std::uint64_t> result;
    for (const auto& [address, point] : breakpoints_) { result.push_back(address); }
    return result;
}

}  // namespace blacksite::debug
