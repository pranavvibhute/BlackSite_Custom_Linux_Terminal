#include "cli.hpp"
#include "../../extension/session.hpp"
#include "line_editor.hpp"
#include "terminal_cli.hpp"
#include "../workstation/workstation.hpp"
#include "../../shell/execution.hpp"
#ifdef BLACKSITE_HAS_DEBUGGER
#include "../../shell/debug_commands.hpp"
#include "blacksite/debug/session.hpp"
#endif

#include "blacksite/core/unique_fd.hpp"
#include "blacksite/shell/shell.hpp"

#include <cerrno>
#include <charconv>
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <iostream>
#include <string>
#include <string_view>
#include <system_error>
#include <unistd.h>

namespace blacksite::extension { int plugin_cli(int argc, char** argv); }

namespace blacksite::ui {
namespace {

void usage(std::ostream& stream)
{
    stream << "Usage: blacksite [-c command | script | --terminal [program [args...]] | --session replay FILE | --session record FILE [program [args...]] | --plugin ... | --gui | --tui | --help | --version]\n";
}

void handle_prompt_interrupt(int) {}

int read_commands(shell::Shell& shell, int source, bool interactive)
{
    if (interactive) {
        struct sigaction action {};
        action.sa_handler = handle_prompt_interrupt;
        if (::sigemptyset(&action.sa_mask) < 0 || ::sigaction(SIGINT, &action, nullptr) < 0) {
            std::cerr << "blacksite: sigaction: " << std::generic_category().message(errno) << '\n';
            return 1;
        }
        action.sa_handler = SIG_IGN;
        if (::sigaction(SIGQUIT, &action, nullptr) < 0
            || ::sigaction(SIGTSTP, &action, nullptr) < 0
            || ::sigaction(SIGTTIN, &action, nullptr) < 0
            || ::sigaction(SIGTTOU, &action, nullptr) < 0) {
            std::cerr << "blacksite: sigaction: " << std::generic_category().message(errno) << '\n';
            return 1;
        }
    }

    if (interactive) {
        if (::tcgetpgrp(source) == ::getpgrp()) {
            shell.enable_terminal_jobs();
        }
        LineEditor editor;
        while (!shell.exiting()) {
            const auto line = editor.read_line();
            if (!line) {
                break;
            }
            shell.run_line(*line);
        }
        return shell.status();
    }
    std::string line;
    while (!shell.exiting()) {
        line.clear();
        char character{};
        ssize_t count{};
        // A child that inherits command input through stdin must see unread bytes.
        for (;;) {
            count = ::read(source, &character, 1);
            if (count < 0 && errno == EINTR) {
                continue;
            }
            if (count != 1 || character == '\n') {
                break;
            }
            line += character;
        }
        if (count < 0) {
            const int error = errno;
            std::cerr << "blacksite: command input: " << std::generic_category().message(error) << '\n';
            return 1;
        }
        if (line.ends_with('\r')) {
            line.pop_back();
        }
        if (count == 0 && line.empty()) {
            break;
        }
        shell.run_line(line);
        if (count == 0) {
            break;
        }
    }
    return shell.status();
}

}  // namespace

int run_cli(int argc, char** argv)
{
    shell::Shell shell{std::cout, std::cerr};
    if (argc == 1) {
        return read_commands(shell, STDIN_FILENO, ::isatty(STDIN_FILENO) == 1);
    }
    const std::string_view option{argv[1]};
#ifdef BLACKSITE_HAS_DEBUGGER
    if (option == "--debug-target") {
        return debug::run_target(argc - 2, argv + 2);
    }
    if (option == "--debug-session") {
        std::vector<std::string> arguments{"debug"};
        arguments.insert(arguments.end(), argv + 2, argv + argc);
        return shell::run_debug_command(arguments, std::cout, std::cerr);
    }
#endif
    if (option == "--plugin") {
        return extension::plugin_cli(argc - 2, argv + 2);
    }
    if (option == "--session" && argc >= 4) {
        const std::string_view action{argv[2]};
        if (action == "replay" && argc == 4) { return extension::replay(argv[3]); }
#ifdef BLACKSITE_HAS_TERMINAL
        if (action == "record") {
            try {
                return run_terminal_cli(argc - 4, argv + 4, argv[3]);
            } catch (const std::system_error& error) {
                std::cerr << "blacksite: " << error.what() << '\n';
                return 1;
            }
        }
#endif
        usage(std::cerr);
        return 2;
    }
    if (option == "--terminal") {
#ifdef BLACKSITE_HAS_TERMINAL
        return run_terminal_cli(argc - 2, argv + 2);
#else
        std::cerr << "blacksite: terminal support is disabled in this build\n";
        return 2;
#endif
    }
    if (option == "--builtin-stage" && argc >= 4) {
        const std::string_view status_text{argv[2]};
        int previous_status{};
        const auto end = status_text.data() + status_text.size();
        const auto parsed = std::from_chars(status_text.data(), end, previous_status);
        if (parsed.ec != std::errc{} || parsed.ptr != end || previous_status < 0 || previous_status > 255) {
            return 2;
        }
        shell::Command command;
        command.arguments.assign(argv + 3, argv + argc);
        // The profiler must survive terminal interrupts long enough to report the measured child's status.
        if (command.arguments.front() == "profile" &&
            (::signal(SIGINT, SIG_IGN) == SIG_ERR || ::signal(SIGQUIT, SIG_IGN) == SIG_ERR)) {
            std::cerr << "blacksite: profile: could not configure interrupt handling\n";
            return 1;
        }
        const auto result = shell::run_builtin(command, previous_status, std::cout, std::cerr);
        std::cout.flush();
        return result && std::cout ? result->status : 1;
    }
    if (option == "-c" && argc == 3) {
        return shell.run_line(argv[2]);
    }
    if (option == "--version" && argc == 2) {
        std::cout << "blacksite " BLACKSITE_VERSION "\n";
        return 0;
    }
    if (option == "--help" && argc == 2) {
        usage(std::cout);
        return 0;
    }
    if (option == "--gui") {
#ifdef BLACKSITE_HAS_GUI
        return run_workstation(argc - 2, argv + 2);
#else
        std::cerr << "blacksite: configure with BLACKSITE_GUI=ON to enable the workstation\n";
        return 2;
#endif
    }
    if (option == "--tui" && argc == 2) {
#ifdef BLACKSITE_HAS_TUI
        if (::isatty(STDIN_FILENO) != 1 || ::isatty(STDOUT_FILENO) != 1) {
            std::cerr << "blacksite: --tui requires a terminal\n";
            return 2;
        }
        return run_tui();
#else
        std::cerr << "blacksite: configure with BLACKSITE_TUI=ON to enable the dashboard\n";
        return 2;
#endif
    }
#ifdef BLACKSITE_HAS_GUI
    if (option == "--workstation-shell" && (argc == 3 || argc == 4)) {
        if (::chdir(argv[2]) != 0) {
            std::cerr << "blacksite: workspace: " << std::generic_category().message(errno) << '\n';
            return 1;
        }
        ::setenv("BLACKSITE_COLOR_PROMPT", "1", 1);
        if (argc == 4) {
            std::string_view startup = "sysinfo";
#ifdef BLACKSITE_HAS_SANDBOX
            if (std::string_view{argv[3]} == "--sandbox-info") { startup = "sandbox --capabilities"; }
#endif
            std::cout << terminal_prompt() << startup << '\n';
            shell.run_line(startup);
            std::cout << '\n' << std::flush;
        }
        return read_commands(shell, STDIN_FILENO, true);
    }
#endif
    if (argc != 2 || option.starts_with('-')) {
        usage(std::cerr);
        return 2;
    }

    const core::UniqueFd script{::open(argv[1], O_RDONLY | O_CLOEXEC)};
    if (!script) {
        const int error = errno;
        std::cerr << "blacksite: cannot open " << option << ": " << std::generic_category().message(error) << '\n';
        return 1;
    }
    return read_commands(shell, script.get(), false);
}

}  // namespace blacksite::ui
