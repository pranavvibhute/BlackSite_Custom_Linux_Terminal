#include "blacksite/terminal/pty.hpp"

#include <array>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <spawn.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace blacksite::terminal {
namespace {

std::unexpected<std::error_code> failure(int error)
{
    return std::unexpected(std::error_code{error, std::generic_category()});
}

std::error_code apply_size(int descriptor, Size size)
{
    if (!size.valid()) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    winsize dimensions{};
    dimensions.ws_row = static_cast<unsigned short>(size.rows);
    dimensions.ws_col = static_cast<unsigned short>(size.columns);
    return ::ioctl(descriptor, TIOCSWINSZ, &dimensions) < 0 ? std::error_code{errno, std::generic_category()}
                                                         : std::error_code{};
}

}  // namespace

std::expected<PtySession, std::error_code> PtySession::launch(
    std::span<const std::string> arguments, Size size, std::string_view term)
{
    if (arguments.empty() || arguments.front().empty() || !size.valid() || term.empty()
        || term.contains('\0')) {
        return failure(EINVAL);
    }
    core::UniqueFd master{::posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC | O_NONBLOCK)};
    if (!master || ::grantpt(master.get()) < 0 || ::unlockpt(master.get()) < 0) {
        return failure(errno);
    }
    // Keep PTY resources separate from stdio even when the caller closed a standard descriptor.
    if (master.get() <= STDERR_FILENO) {
        const auto duplicate = ::fcntl(master.get(), F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
        if (duplicate < 0) {
            return failure(errno);
        }
        master.reset(duplicate);
    }
    if (const auto error = apply_size(master.get(), size)) {
        return std::unexpected(error);
    }
    std::array<char, 256> slave{};
    if (const auto error = ::ptsname_r(master.get(), slave.data(), slave.size())) {
        return failure(error);
    }

    std::string terminal_variable = "TERM=" + std::string{term};
    std::vector<char*> environment;
    for (auto entry = environ; entry && *entry; ++entry) {
        if (!std::string_view{*entry}.starts_with("TERM=")) {
            environment.push_back(*entry);
        }
    }
    environment.push_back(terminal_variable.data());
    environment.push_back(nullptr);
    std::vector<std::string> storage{arguments.begin(), arguments.end()};
    std::vector<char*> argv;
    argv.reserve(storage.size() + 1);
    for (auto& word : storage) {
        if (word.contains('\0')) {
            return failure(EINVAL);
        }
        argv.push_back(word.data());
    }
    argv.push_back(nullptr);

    posix_spawn_file_actions_t actions{};
    posix_spawnattr_t attributes{};
    int error = ::posix_spawn_file_actions_init(&actions);
    if (error != 0) {
        return failure(error);
    }
    error = ::posix_spawnattr_init(&attributes);
    if (error != 0) {
        ::posix_spawn_file_actions_destroy(&actions);
        return failure(error);
    }

    // The new session leader opens the slave without O_NOCTTY, acquiring a controlling terminal.
    sigset_t defaults, unblocked;
    ::sigemptyset(&defaults);
    ::sigemptyset(&unblocked);
    for (const auto signal : {SIGINT, SIGQUIT, SIGTSTP, SIGTTIN, SIGTTOU, SIGPIPE, SIGHUP, SIGTERM}) {
        ::sigaddset(&defaults, signal);
    }
    error = ::posix_spawnattr_setflags(&attributes,
        POSIX_SPAWN_SETSID | POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK);
    if (error == 0) { error = ::posix_spawnattr_setsigdefault(&attributes, &defaults); }
    if (error == 0) { error = ::posix_spawnattr_setsigmask(&attributes, &unblocked); }
    if (error == 0) {
        error = ::posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, slave.data(), O_RDWR, 0);
    }
    if (error == 0) { error = ::posix_spawn_file_actions_adddup2(&actions, STDIN_FILENO, STDOUT_FILENO); }
    if (error == 0) { error = ::posix_spawn_file_actions_adddup2(&actions, STDIN_FILENO, STDERR_FILENO); }

    pid_t process{};
    if (error == 0) {
        error = ::posix_spawnp(&process, argv[0], &actions, &attributes, argv.data(), environment.data());
    }
    ::posix_spawnattr_destroy(&attributes);
    ::posix_spawn_file_actions_destroy(&actions);
    if (error != 0) {
        return failure(error);
    }
    return PtySession{std::move(master), process};
}

PtySession::PtySession(core::UniqueFd master, pid_t process) noexcept
    : master_{std::move(master)}, process_{process} {}

PtySession::PtySession(PtySession&& other) noexcept
    : master_{std::move(other.master_)}, process_{std::exchange(other.process_, 0)}, status_{other.status_} {}

PtySession::~PtySession()
{
    // Closing the terminal also hangs up its foreground process group.
    master_.reset();
    if (process_ <= 0) {
        return;
    }
    const auto current = status();
    if (current && !*current) {
        ::kill(process_, SIGKILL);
        static_cast<void>(status(true));
    }
}

std::error_code PtySession::resize(Size size) const
{
    return apply_size(master_.get(), size);
}

std::expected<std::size_t, std::error_code> PtySession::read(std::span<char> buffer) const
{
    if (buffer.empty()) {
        return failure(EINVAL);
    }
    ssize_t count{};
    do {
        count = ::read(master_.get(), buffer.data(), buffer.size());
    } while (count < 0 && errno == EINTR);
    if (count < 0 && errno == EIO) {
        return 0;  // Linux PTY masters report EIO when the final slave closes.
    }
    if (count < 0) {
        return failure(errno);
    }
    return static_cast<std::size_t>(count);
}

std::expected<std::size_t, std::error_code> PtySession::write(std::string_view bytes) const
{
    ssize_t count{};
    do {
        count = ::write(master_.get(), bytes.data(), bytes.size());
    } while (count < 0 && errno == EINTR);
    if (count < 0) {
        return failure(errno);
    }
    return static_cast<std::size_t>(count);
}

std::expected<std::optional<int>, std::error_code> PtySession::status(bool wait)
{
    if (process_ == 0) {
        return status_;
    }
    int state{};
    pid_t result{};
    do {
        result = ::waitpid(process_, &state, wait ? 0 : WNOHANG);
    } while (result < 0 && errno == EINTR);
    if (result < 0) {
        return failure(errno);
    }
    if (result != 0) {
        status_ = WIFEXITED(state) ? WEXITSTATUS(state) : 128 + WTERMSIG(state);
        process_ = 0;
    }
    return status_;
}

}  // namespace blacksite::terminal
