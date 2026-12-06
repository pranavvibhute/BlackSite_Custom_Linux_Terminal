#include "blacksite/system/process.hpp"
#include "blacksite/core/unique_fd.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <csignal>
#include <fstream>
#include <iomanip>
#include <ostream>
#include <spawn.h>
#include <sstream>
#include <system_error>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

namespace blacksite::system {
namespace {

std::optional<pid_t> parse_pid(std::string_view text)
{
    pid_t pid{};
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, pid);
    return parsed.ec == std::errc{} && parsed.ptr == end && pid > 0 ? std::optional{pid} : std::nullopt;
}

std::string read_stat(const std::filesystem::path& path)
{
    std::ifstream input{path};
    return {std::istreambuf_iterator<char>{input}, {}};
}

double seconds(timeval value)
{
    return static_cast<double>(value.tv_sec) + static_cast<double>(value.tv_usec) / 1000000;
}

}  // namespace

std::optional<Process> parse_process_stat(std::string_view text, std::uint64_t page_size)
{
    const auto begin = text.find(" (");
    const auto end = text.rfind(')');
    if (begin == text.npos || end == text.npos || end <= begin + 1 || end + 1 == text.size()) {
        return std::nullopt;
    }
    const auto pid = parse_pid(text.substr(0, begin));
    if (!pid) {
        return std::nullopt;
    }
    Process process{};
    process.pid = *pid;
    process.name = text.substr(begin + 2, end - begin - 2);
    // The name can itself contain spaces, right parentheses and newlines.
    std::istringstream fields{std::string{text.substr(end + 1)}};
    std::string ignored;
    std::uint64_t user{}, kernel{};
    std::int64_t resident_pages{};
    if (!(fields >> process.state >> process.parent)) {
        return std::nullopt;
    }
    for (int field = 5; field <= 13; ++field) {
        if (!(fields >> ignored)) {
            return std::nullopt;
        }
    }
    if (!(fields >> user >> kernel >> ignored >> ignored >> ignored >> ignored >> process.threads
                 >> ignored >> process.start_ticks >> process.virtual_bytes >> resident_pages)) {
        return std::nullopt;
    }
    process.cpu_ticks = user + kernel;
    process.resident_bytes = static_cast<std::uint64_t>(std::max(std::int64_t{0}, resident_pages)) * page_size;
    return process;
}

std::optional<Process> inspect_process(pid_t pid, const std::filesystem::path& proc)
{
    if (pid <= 0) {
        return std::nullopt;
    }
    const auto directory = proc / std::to_string(pid);
    const auto page_size = ::sysconf(_SC_PAGESIZE);
    auto process = parse_process_stat(read_stat(directory / "stat"),
                                     page_size > 0 ? static_cast<std::uint64_t>(page_size) : 0);
    if (!process || process->pid != pid) {
        return std::nullopt;
    }
    std::ifstream status{directory / "status"};
    for (std::string line; std::getline(status, line);) {
        if (line.starts_with("Uid:")) {
            std::istringstream values{line.substr(4)};
            uid_t real{}, effective{};
            if (values >> real >> effective) {
                process->uid = effective;
            }
            break;
        }
    }
    std::ifstream command{directory / "cmdline"};
    std::array<char, 4096> buffer{};
    command.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
    process->arguments.assign(buffer.data(), static_cast<std::size_t>(command.gcount()));
    if (process->arguments.ends_with('\0')) {
        process->arguments.pop_back();
    }
    std::ranges::replace(process->arguments, '\0', ' ');

    // Discard mixed snapshots when the original process disappeared and its PID was reused.
    const auto confirmed = parse_process_stat(read_stat(directory / "stat"), 0);
    if (!confirmed || confirmed->pid != pid || confirmed->start_ticks != process->start_ticks) {
        return std::nullopt;
    }
    return process;
}

std::vector<Process> enumerate_processes(const std::filesystem::path& proc)
{
    std::vector<Process> processes;
    std::error_code error;
    for (std::filesystem::directory_iterator entry{proc, error}, end;
         !error && entry != end; entry.increment(error)) {
        if (const auto pid = parse_pid(entry->path().filename().string())) {
            if (auto process = inspect_process(*pid, proc)) {
                processes.push_back(std::move(*process));
            }
        }
    }
    std::ranges::sort(processes, {}, &Process::pid);
    return processes;
}

int signal_process(pid_t pid, int signal)
{
    if (pid <= 0) {
        return EINVAL;
    }
    const core::UniqueFd handle{static_cast<int>(::syscall(SYS_pidfd_open, pid, 0))};
    if (!handle) {
        return errno;
    }
    return ::syscall(SYS_pidfd_send_signal, handle.get(), signal, nullptr, 0) < 0 ? errno : 0;
}

int profile_process(std::span<const std::string> arguments, std::ostream& report)
{
    if (arguments.empty() || arguments.front().empty()) {
        return 2;
    }
    // posix_spawnp borrows these strings until it returns.
    std::vector<std::string> storage(arguments.begin(), arguments.end());
    std::vector<char*> argv;
    argv.reserve(storage.size() + 1);
    for (auto& argument : storage) {
        argv.push_back(argument.data());
    }
    argv.push_back(nullptr);

    sigset_t signals;
    ::sigemptyset(&signals);
    ::sigaddset(&signals, SIGINT);
    ::sigaddset(&signals, SIGQUIT);
    posix_spawnattr_t attributes{};
    const auto initialized = ::posix_spawnattr_init(&attributes);
    if (initialized != 0) {
        report << "blacksite: profile: " << std::generic_category().message(initialized) << '\n';
        return 1;
    }
    int setup = ::posix_spawnattr_setsigdefault(&attributes, &signals);
    if (setup == 0) {
        setup = ::posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSIGDEF);
    }
    if (setup != 0) {
        ::posix_spawnattr_destroy(&attributes);
        report << "blacksite: profile: " << std::generic_category().message(setup) << '\n';
        return 1;
    }

    pid_t child{};
    const auto start = std::chrono::steady_clock::now();
    const auto launch = ::posix_spawnp(&child, argv[0], nullptr, &attributes, argv.data(), environ);
    ::posix_spawnattr_destroy(&attributes);
    if (launch != 0) {
        report << "blacksite: profile: " << arguments.front() << ": " << std::generic_category().message(launch) << '\n';
        return launch == ENOENT ? 127 : 126;
    }
    int status{};
    rusage usage{};
    while (::wait4(child, &status, 0, &usage) < 0) {
        if (errno == EINTR) {
            continue;
        }
        report << "blacksite: profile: " << std::generic_category().message(errno) << '\n';
        return 1;
    }
    const auto wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    const bool signaled = WIFSIGNALED(status);
    const int result = signaled ? 128 + WTERMSIG(status) : WEXITSTATUS(status);
    report << std::fixed << std::setprecision(6)
           << "Wall time: " << wall << " s\n"
           << "User CPU: " << seconds(usage.ru_utime) << " s\n"
           << "System CPU: " << seconds(usage.ru_stime) << " s\n"
           << "Peak RSS: " << usage.ru_maxrss << " KiB\n"
           << "Exit status: " << result << '\n';
    if (signaled) {
        report << "Terminating signal: " << WTERMSIG(status) << '\n';
    }
    return result;
}

}  // namespace blacksite::system
