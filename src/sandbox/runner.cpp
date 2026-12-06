#include "policy.hpp"
#include "blacksite/core/unique_fd.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <fcntl.h>
#include <limits>
#include <linux/magic.h>
#include <ostream>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/vfs.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

namespace blacksite::sandbox {
namespace {

using core::UniqueFd;
using Result = std::expected<void, std::string>;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

std::unexpected<std::string> fail(std::string_view operation, int error = errno)
{
    return std::unexpected(system_error(operation, error));
}

int wait_process(pid_t pid, int flags, int& status)
{
    pid_t result{};
    do { result = ::waitpid(pid, &status, flags); } while (result < 0 && errno == EINTR);
    return result;
}

int exit_status(int status)
{
    if (WIFEXITED(status)) { return WEXITSTATUS(status); }
    if (WIFSIGNALED(status)) { return 128 + WTERMSIG(status); }
    return 125;
}

bool contains(const std::filesystem::path& directory, const std::filesystem::path& candidate)
{
    const auto result = std::mismatch(directory.begin(), directory.end(), candidate.begin(), candidate.end());
    return result.first == directory.end();
}

bool cgroup_filesystem(int descriptor)
{
    struct statfs info {};
    return ::fstatfs(descriptor, &info) == 0 && info.f_type == CGROUP2_SUPER_MAGIC;
}

class Cgroup {
public:
    Cgroup() = default;
    Cgroup(const Cgroup&) = delete;
    Cgroup& operator=(const Cgroup&) = delete;

    Result create(const Policy& policy)
    {
        if (!policy.cgroup) { return {}; }
        std::error_code error;
        const auto directory = std::filesystem::canonical(*policy.cgroup, error);
        if (error) { return std::unexpected("cannot resolve delegated cgroup: " + error.message()); }
        root_.reset(::open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
        if (!root_) { return fail("open delegated cgroup"); }
        if (!cgroup_filesystem(root_.get())) { return std::unexpected("delegated path is not a cgroup v2 directory"); }
        for (const auto& path : policy.write_paths) {
            const auto writable = std::filesystem::canonical(path, error);
            if (error) { return std::unexpected("cannot resolve writable path: " + error.message()); }
            const UniqueFd candidate{::open(writable.c_str(), O_PATH | O_CLOEXEC)};
            if (!candidate) { return fail("open writable path"); }
            if (contains(writable, directory) || contains(directory, writable) || cgroup_filesystem(candidate.get())
                || contains(writable, "/sys/fs/cgroup")) {
                return std::unexpected("writable policy overlaps cgroup control files");
            }
        }

        std::uint64_t nonce{};
        if (::getrandom(&nonce, sizeof(nonce), 0) != static_cast<ssize_t>(sizeof(nonce))) {
            return std::unexpected("could not allocate a unique cgroup name");
        }
        const auto name = "blacksite-" + std::to_string(::getpid()) + '-' + std::to_string(nonce);
        if (::mkdirat(root_.get(), name.c_str(), 0755) < 0) { return fail("create delegated cgroup leaf"); }
        name_ = name;
        leaf_.reset(::openat(root_.get(), name_.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
        if (!leaf_) { return fail("open created cgroup leaf"); }
        const auto count = policy.processes + (policy.namespaces ? 1U : 0U);
        if (auto result = set("pids.max", std::to_string(count)); !result) { return result; }
        if (auto result = set("memory.max", std::to_string(static_cast<std::uint64_t>(policy.memory_mib) * 1048576));
            !result) { return result; }
        // Ensure the delegated leaf supports atomically terminating any descendants.
        return set("cgroup.kill", "1");
    }

    Result add(pid_t pid) const
    {
        if (!leaf_) { return {}; }
        return set("cgroup.procs", std::to_string(pid));
    }

    Result kill() const { return leaf_ ? set("cgroup.kill", "1") : Result{}; }

    Result cleanup()
    {
        if (name_.empty()) { return {}; }
        auto stopped = kill();
        leaf_.reset();
        for (int attempt = 0; attempt < 20; ++attempt) {
            if (::unlinkat(root_.get(), name_.c_str(), AT_REMOVEDIR) == 0) {
                name_.clear();
                return stopped;
            }
            if (errno != EBUSY && errno != ENOTEMPTY) { break; }
            std::this_thread::sleep_for(10ms);
        }
        return fail("remove cgroup leaf " + name_);
    }

    ~Cgroup() { static_cast<void>(cleanup()); }

private:
    Result set(const char* name, std::string_view value) const
    {
        const UniqueFd fd{::openat(leaf_.get(), name, O_WRONLY | O_NOFOLLOW | O_CLOEXEC)};
        if (!fd) { return fail(std::string{"open cgroup "} + name); }
        const auto written = ::write(fd.get(), value.data(), value.size());
        if (written < 0) { return fail(std::string{"write cgroup "} + name); }
        if (static_cast<std::size_t>(written) != value.size()) { return fail(std::string{"write cgroup "} + name, EIO); }
        return {};
    }

    UniqueFd root_, leaf_;
    std::string name_;
};

volatile std::sig_atomic_t interrupted = 0;
void interrupt(int signal) { interrupted = signal; }

class Signals {
public:
    Signals()
    {
        struct sigaction action {};
        action.sa_handler = interrupt;
        ::sigemptyset(&action.sa_mask);
        for (; count_ < signals_.size(); ++count_) {
            if (::sigaction(signals_[count_], &action, &previous_[count_]) < 0) { break; }
        }
    }

    ~Signals() { restore(false); }
    bool ready() const { return count_ == signals_.size(); }
    void restore(bool defaults)
    {
        struct sigaction action {};
        action.sa_handler = SIG_DFL;
        ::sigemptyset(&action.sa_mask);
        while (count_ > 0) {
            --count_;
            ::sigaction(signals_[count_], defaults ? &action : &previous_[count_], nullptr);
        }
    }

private:
    static constexpr std::array signals_{SIGINT, SIGTERM, SIGHUP, SIGPIPE};
    std::array<struct sigaction, signals_.size()> previous_{};
    std::size_t count_{};
};

[[noreturn]] void setup_failure(int reporter, std::string_view error)
{
    const char failed = '!';
    const auto noted = ::write(reporter, &failed, 1);
    static_cast<void>(noted);
    std::string message = "sandbox: setup failed: " + std::string{error} + '\n';
    // stderr is one of the caller's existing descriptors. Do not open any log path in the child.
    const auto emitted = ::write(STDERR_FILENO, message.data(), message.size());
    static_cast<void>(emitted);
    ::_exit(125);
}

void close_descriptors(int reporter)
{
    const auto close_range = [reporter](unsigned first, unsigned last) {
        if (first <= last && ::syscall(SYS_close_range, first, last, 0) < 0) {
            setup_failure(reporter, system_error("close inherited descriptors", errno));
        }
    };
    if (reporter < 3) { setup_failure(reporter, "setup channel overlaps standard I/O"); }
    const auto channel = static_cast<unsigned>(reporter);
    close_range(3, channel - 1);
    close_range(channel + 1, std::numeric_limits<unsigned>::max());
}

void check_standard_streams(int reporter)
{
    for (const int descriptor : {STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO}) {
        struct stat metadata {};
        if (::fstat(descriptor, &metadata) == 0 && S_ISSOCK(metadata.st_mode)) {
            setup_failure(reporter, "an inherited standard stream is a socket");
        }
    }
}

void enter_namespace(int reporter)
{
    int guard[2]{};
    if (::pipe2(guard, O_CLOEXEC) < 0) { setup_failure(reporter, system_error("namespace lifeline", errno)); }
    const auto child = ::fork();
    if (child < 0) { setup_failure(reporter, system_error("fork PID namespace init", errno)); }
    if (child != 0) {
        ::close(guard[0]);
        ::close(reporter);
        int status{};
        const auto waited = wait_process(child, 0, status);
        ::close(guard[1]);
        ::_exit(waited > 0 ? exit_status(status) : 125);
    }
    ::close(guard[1]);
    const UniqueFd lifeline{guard[0]};
    if (::prctl(PR_SET_PDEATHSIG, SIGKILL, 0, 0, 0) < 0) {
        setup_failure(reporter, system_error("bind namespace lifetime to supervisor", errno));
    }
    pollfd parent{lifeline.get(), POLLIN, 0};
    if (::poll(&parent, 1, 0) != 0) {
        setup_failure(reporter, "namespace parent exited before setup");
    }
    if (auto mounted = mount_private_proc(); !mounted) { setup_failure(reporter, mounted.error()); }
}

[[noreturn]] void work(const Policy& policy, std::vector<char*>& argv, int reporter)
{
    check_standard_streams(reporter);
    close_descriptors(reporter);
    if (policy.namespaces) {
        if (auto ready = create_namespaces(true); !ready) { setup_failure(reporter, ready.error()); }
        enter_namespace(reporter);
    }
    if (auto applied = enforce(policy); !applied) { setup_failure(reporter, applied.error()); }
    if (::write(reporter, "R", 1) != 1) { ::_exit(125); }
    ::execvp(argv[0], argv.data());
    const int error = errno;
    const char failed = 'E';
    static_cast<void>(::write(reporter, &failed, 1));
    const auto message = system_error("sandbox: exec", error) + '\n';
    static_cast<void>(::write(STDERR_FILENO, message.data(), message.size()));
    ::_exit(error == ENOENT ? 127 : 126);
}

}  // namespace

Capabilities capabilities()
{
    Capabilities result{};
    result.landlock_abi = landlock_version();
    result.seccomp = seccomp_available();
    const UniqueFd root{::open("/sys/fs/cgroup", O_RDONLY | O_DIRECTORY | O_CLOEXEC)};
    result.cgroup_v2 = root && cgroup_filesystem(root.get());

    int output[2]{};
    if (::pipe2(output, O_CLOEXEC) < 0) {
        result.namespaces_error = system_error("namespace probe channel", errno);
        return result;
    }
    UniqueFd input{output[0]}, writer{output[1]};
    const auto child = ::fork();
    if (child == 0) {
        input.reset();
        if (auto ready = create_namespaces(true); !ready) { setup_failure(writer.get(), ready.error()); }
        enter_namespace(writer.get());
        ::_exit(0);
    }
    writer.reset();
    if (child < 0) {
        result.namespaces_error = system_error("namespace probe fork", errno);
    } else {
        int status{};
        if (wait_process(child, 0, status) < 0 || exit_status(status) != 0) {
            result.namespaces_error = "namespace probe failed (see setup error)";
        }
    }
    return result;
}

int execute(const Policy& policy, std::span<const std::string> command, std::ostream& audit)
{
    const auto invalid = [&](std::string_view error) {
        audit << "sandbox: setup failed: " << error << '\n';
        return 125;
    };
    if (command.empty() || command.front().empty() || policy.timeout_ms == 0 || policy.cpu_seconds == 0
        || policy.memory_mib == 0 || policy.processes == 0 || (policy.processes > 1 && !policy.cgroup)) {
        return invalid("invalid limits or missing delegated cgroup for multiple processes");
    }
    Cgroup group;
    if (auto ready = group.create(policy); !ready) { return invalid(ready.error()); }
    std::vector<std::string> copy(command.begin(), command.end());
    std::vector<char*> argv;
    for (auto& word : copy) { argv.push_back(word.data()); }
    argv.push_back(nullptr);
    interrupted = 0;
    Signals signals;
    if (!signals.ready()) { return invalid("could not install supervisor signal handlers"); }

    int gate[2]{}, state[2]{};
    if (::pipe2(gate, O_CLOEXEC) < 0) { return invalid(system_error("create sandbox gate", errno)); }
    UniqueFd gate_input{gate[0]}, gate_output{gate[1]};
    if (::pipe2(state, O_CLOEXEC | O_NONBLOCK) < 0) { return invalid(system_error("create sandbox audit channel", errno)); }
    UniqueFd state_input{state[0]}, state_output{state[1]};
    audit << "sandbox: starting setup (network=off, memory=" << policy.memory_mib << " MiB, cpu="
          << policy.cpu_seconds << " s, processes=" << policy.processes << ", timeout=" << policy.timeout_ms << " ms)\n"
          << std::flush;
    const auto begin = Clock::now();
    const auto deadline = begin + std::chrono::milliseconds{policy.timeout_ms};
    const auto supervisor = ::getpid();
    const auto child = ::fork();
    if (child < 0) { return invalid(system_error("fork sandbox child", errno)); }
    if (child == 0) {
        gate_output.reset();
        state_input.reset();
        signals.restore(true);
        if (::prctl(PR_SET_PDEATHSIG, SIGKILL, 0, 0, 0) < 0) {
            setup_failure(state_output.get(), system_error("bind sandbox lifetime to supervisor", errno));
        }
        if (::getppid() != supervisor) { ::_exit(125); }
        char ready{};
        if (::read(gate_input.get(), &ready, 1) != 1 || ready != 'G') { ::_exit(125); }
        gate_input.reset();
        work(policy, argv, state_output.get());
    }
    gate_input.reset();
    state_output.reset();
    auto allowed = group.add(child);
    if (allowed && ::write(gate_output.get(), "G", 1) != 1) { allowed = fail("release sandbox setup gate"); }
    gate_output.reset();
    if (!allowed) {
        ::kill(child, SIGKILL);
        int status{};
        wait_process(child, 0, status);
        return invalid(allowed.error());
    }

    bool confirmed = false;
    const auto poll_setup = [&] {
        while (state_input) {
            char result{};
            const auto status = ::read(state_input.get(), &result, 1);
            if (status < 0) { return; }
            if (status == 0) {
                if (!confirmed) { audit << "sandbox: setup ended without enforcement confirmation\n"; }
                state_input.reset();
            } else if (result == 'R') {
                confirmed = true;
                audit << "sandbox: enforced Landlock, seccomp, capability drop and no_new_privs"
                      << (policy.namespaces ? ", private namespaces" : "")
                      << (policy.cgroup ? ", delegated cgroup limits" : "") << '\n';
            } else {
                confirmed = true;
                audit << (result == 'E' ? "sandbox: target exec failed\n" : "sandbox: target was not started\n");
            }
        }
    };

    int status{};
    int override = 0;
    for (;;) {
        if (interrupted || Clock::now() >= deadline) {
            override = interrupted == 0 ? 124 : 128 + interrupted;
            if (auto stopped = group.kill(); !stopped) { audit << "sandbox: cleanup: " << stopped.error() << '\n'; }
            ::kill(child, SIGKILL);
            wait_process(child, 0, status);
            break;
        }
        poll_setup();
        const auto stopped = wait_process(child, WNOHANG, status);
        if (stopped > 0) { poll_setup(); break; }
        if (stopped < 0) { override = invalid(system_error("wait for sandbox child", errno)); break; }
        std::this_thread::sleep_for(5ms);
    }
    if (auto cleaned = group.cleanup(); !cleaned) {
        audit << "sandbox: cleanup: " << cleaned.error() << '\n';
        if (override == 0) { override = 125; }
    }
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - begin).count();
    const auto result = override == 0 ? exit_status(status) : override;
    audit << "sandbox: " << (override == 124 ? "timed out" : interrupted ? "interrupted" : "finished")
          << " (status " << result << ", " << elapsed << " ms)\n";
    return result;
}

}  // namespace blacksite::sandbox
