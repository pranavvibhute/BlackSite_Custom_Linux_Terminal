#include "terminal_cli.hpp"
#include "../../extension/session.hpp"
#include <optional>

#include "blacksite/terminal/pty.hpp"
#include "blacksite/terminal/screen.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <iostream>
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#include <vector>

namespace blacksite::ui {
namespace {

volatile std::sig_atomic_t interrupted = 0;

void interrupt(int signal) { interrupted = signal; }

class HostTerminal {
public:
    HostTerminal()
    {
        struct sigaction action {};
        action.sa_handler = interrupt;
        ::sigemptyset(&action.sa_mask);
        for (; installed_ < signals_.size(); ++installed_) {
            if (::sigaction(signals_[installed_], &action, &previous_[installed_]) < 0) {
                return;
            }
        }
        if (::tcgetattr(STDIN_FILENO, &saved_) == 0) {
            auto raw = saved_;
            ::cfmakeraw(&raw);
            active = ::tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0;
        }
    }

    ~HostTerminal()
    {
        if (active) {
            ::tcsetattr(STDIN_FILENO, TCSANOW, &saved_);
        }
        while (installed_ > 0) {
            --installed_;
            ::sigaction(signals_[installed_], &previous_[installed_], nullptr);
        }
    }

    HostTerminal(const HostTerminal&) = delete;
    HostTerminal& operator=(const HostTerminal&) = delete;
    bool active{false};

private:
    static constexpr std::array signals_{SIGINT, SIGQUIT, SIGHUP, SIGTERM, SIGPIPE};
    std::array<struct sigaction, signals_.size()> previous_{};
    std::size_t installed_{};
    termios saved_{};
};

terminal::Size host_size(terminal::Size fallback = {})
{
    winsize dimensions{};
    if (::ioctl(STDIN_FILENO, TIOCGWINSZ, &dimensions) == 0) {
        const terminal::Size reported{dimensions.ws_row, dimensions.ws_col};
        if (reported.valid()) {
            return reported;
        }
    }
    return fallback;
}

int relay(terminal::PtySession& session, terminal::Screen& screen, const extension::Recording* recording)
{
    constexpr std::size_t buffer_size = 8192;
    constexpr std::size_t queue_limit = 65536;
    std::array<char, buffer_size> buffer{};
    std::string queued;
    std::string console;
    bool master_open = true;
    bool host_input = true;

    while (!interrupted) {
        if (!master_open && console.empty()) {
            const auto status = session.status();
            if (!status) {
                std::cerr << "blacksite: terminal: " << status.error().message() << '\n';
                return 1;
            }
            if (*status) {
                return **status;
            }
        }

        if (master_open) {
            const auto old = screen.size();
            const auto updated = host_size(old);
            if (updated.rows != old.rows || updated.columns != old.columns) {
                if (const auto error = session.resize(updated)) {
                    std::cerr << "blacksite: terminal resize: " << error.message() << '\n';
                    return 1;
                }
                screen.resize(updated);
            }
        }
        const bool can_read_host = master_open && host_input && queued.size() <= queue_limit - buffer_size;
        const short master_events = static_cast<short>((console.size() <= queue_limit - buffer_size ? POLLIN : 0)
                                                        | (queued.empty() ? 0 : POLLOUT));
        std::array<pollfd, 3> fds{{
            {can_read_host ? STDIN_FILENO : -1, POLLIN, 0},
            {master_open && master_events != 0 ? session.descriptor() : -1, master_events, 0},
            {console.empty() ? -1 : STDOUT_FILENO, POLLOUT, 0},
        }};
        if (::poll(fds.data(), fds.size(), 75) < 0) {
            if (errno == EINTR) {
                continue;
            }
            std::cerr << "blacksite: terminal poll failed\n";
            return 1;
        }

        if ((fds[0].revents & (POLLHUP | POLLERR | POLLNVAL)) != 0) {
            return 1;
        }
        if ((fds[0].revents & POLLIN) != 0) {
            const auto count = ::read(STDIN_FILENO, buffer.data(), buffer.size());
            if (count > 0) {
                queued.append(buffer.data(), static_cast<std::size_t>(count));
            } else if (count == 0) {
                host_input = false;
            } else if (errno != EINTR && errno != EAGAIN) {
                return 1;
            }
        }
        if ((fds[1].revents & (POLLIN | POLLERR | POLLHUP)) != 0 && console.size() <= queue_limit - buffer_size) {
            const auto count = session.read(buffer);
            if (count && *count != 0) {
                const std::string_view bytes{buffer.data(), *count};
                if (recording && !recording->append(bytes)) {
                    std::cerr << "blacksite: recording write failed\r\n";
                    return 1;
                }
                screen.feed(bytes);
                // The host terminal generates replies in relay mode. A native frontend will use take_input().
                static_cast<void>(screen.take_input());
                console += bytes;
            } else if (count) {
                master_open = false;
                queued.clear();
            } else if (count.error() != std::errc::resource_unavailable_try_again) {
                std::cerr << "blacksite: terminal read: " << count.error().message() << '\n';
                return 1;
            }
        }
        if ((fds[1].revents & POLLOUT) != 0 && !queued.empty()) {
            const auto sent = session.write(queued);
            if (sent) {
                queued.erase(0, *sent);
            } else if (sent.error() != std::errc::resource_unavailable_try_again
                       && sent.error() != std::errc::io_error) {
                std::cerr << "blacksite: terminal input: " << sent.error().message() << '\n';
                return 1;
            }
        }
        if ((fds[2].revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
            return 1;
        }
        if ((fds[2].revents & POLLOUT) != 0) {
            // POLLOUT guarantees progress, but a blocking host descriptor may have little space.
            const auto count = ::write(STDOUT_FILENO, console.data(), std::min<std::size_t>(console.size(), 1024));
            if (count > 0) {
                console.erase(0, static_cast<std::size_t>(count));
            } else if (count < 0 && errno != EINTR && errno != EAGAIN) {
                return 1;
            }
        }
    }
    return 128 + interrupted;
}

}  // namespace

int run_terminal_cli(int argc, char** argv, const char* path)
{
    if (::isatty(STDIN_FILENO) != 1 || ::isatty(STDOUT_FILENO) != 1) {
        std::cerr << "blacksite: --terminal requires an interactive terminal\n";
        return 2;
    }
    std::vector<std::string> arguments;
    if (argc == 0) {
        arguments.emplace_back("/proc/self/exe");
    } else {
        arguments.assign(argv, argv + argc);
    }
    std::optional<extension::Recording> recording;
    if (path) {
        recording.emplace(path);
        std::cerr << "[BLACKSITE recording terminal output. Exit the program to stop.]\n";
    }
    const auto dimensions = host_size();
    const char* term = std::getenv("TERM");
    interrupted = 0;
    HostTerminal host;
    if (!host.active) {
        std::cerr << "blacksite: could not configure host terminal\n";
        return 1;
    }
    auto session = terminal::PtySession::launch(arguments, dimensions, term && *term ? term : "xterm-256color");
    if (!session) {
        std::cerr << "blacksite: terminal launch: " << session.error().message() << '\n';
        return session.error() == std::errc::no_such_file_or_directory ? 127 : 126;
    }
    terminal::Screen screen{dimensions};
    return relay(*session, screen, recording ? &*recording : nullptr);
}

}  // namespace blacksite::ui
