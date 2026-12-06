#include "execution.hpp"
#include "debug_commands.hpp"
#include "forensics_commands.hpp"
#include "network_commands.hpp"
#include "sandbox_command.hpp"
#include "system_commands.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <ostream>
#include <system_error>
#include <unistd.h>

namespace blacksite::shell {
namespace {

int usage(std::ostream& errors, std::string_view command, std::string_view syntax)
{
    errors << "blacksite: usage: " << command << syntax << '\n';
    return 2;
}

int report_error(std::ostream& errors, std::string_view command, const std::error_code& error)
{
    errors << "blacksite: " << command << ": " << error.message() << '\n';
    return 1;
}

bool valid_environment_name(std::string_view name)
{
    constexpr std::string_view letters = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_";
    constexpr std::string_view digits = "0123456789";
    return !name.empty() && letters.contains(name.front())
        && std::all_of(name.begin() + 1, name.end(), [&](char character) {
            return letters.contains(character) || digits.contains(character);
        });
}

}  // namespace

bool is_builtin(std::string_view name)
{
    constexpr std::array<std::string_view, 13> names{"cls", "clear",
        "cd", "pwd", "export", "unset", "exit", "help", "sysinfo", "telemetry", "proc", "profile", "net"};
#ifdef BLACKSITE_HAS_FORENSICS
    if (is_forensics_command(name)) { return true; }
#endif
#ifdef BLACKSITE_HAS_DEBUGGER
    if (name == "debug" || name == "trace") { return true; }
#endif
#ifdef BLACKSITE_HAS_SANDBOX
    if (name == "sandbox") { return true; }
#endif
    return std::ranges::find(names, name) != names.end();
}

std::optional<BuiltinResult> run_builtin(const Command& command, int previous_status,
                                         std::ostream& output, std::ostream& errors)
{
    const auto& args = command.arguments;
    const auto& name = args.front();
    if (name == "cls" || name == "clear") {
        if (args.size() != 1) {
            return BuiltinResult{usage(errors, name, "")};
        }
        output << "\x1b[2J\x1b[H";
        return BuiltinResult{output ? 0 : 1};
    }
    if (name == "cd") {
        if (args.size() > 2) {
            return BuiltinResult{usage(errors, name, " [directory]")};
        }
        const char* directory = args.size() == 2 ? args[1].c_str() : std::getenv("HOME");
        if (directory == nullptr || *directory == '\0') {
            errors << "blacksite: cd: " << (directory == nullptr ? "HOME is unset" : "empty directory") << '\n';
            return BuiltinResult{1};
        }
        if (::chdir(directory) != 0) {
            return BuiltinResult{report_error(errors, name, {errno, std::generic_category()})};
        }
        return BuiltinResult{0};
    }
    if (name == "pwd") {
        if (args.size() != 1) {
            return BuiltinResult{usage(errors, name, "")};
        }
        std::error_code error;
        const auto directory = std::filesystem::current_path(error);
        if (error) {
            return BuiltinResult{report_error(errors, name, error)};
        }
        output << directory.native() << '\n';
        return BuiltinResult{output ? 0 : 1};
    }
    if (name == "exit") {
        if (args.size() == 1) {
            return BuiltinResult{previous_status, true};
        }
        int status{};
        const auto value = std::string_view{args[1]};
        const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), status);
        if (args.size() != 2 || error != std::errc{} || end != value.data() + value.size()
            || status < 0 || status > 255) {
            return BuiltinResult{usage(errors, name, " [0-255]")};
        }
        return BuiltinResult{status, true};
    }
    if (name == "export" || name == "unset") {
        const bool exporting = name == "export";
        const auto syntax = exporting ? " NAME=VALUE" : " NAME";
        if (args.size() != 2) {
            return BuiltinResult{usage(errors, name, syntax)};
        }
        const auto separator = args[1].find('=');
        const auto key = args[1].substr(0, exporting ? separator : args[1].size());
        if (!valid_environment_name(key) || (exporting && separator == std::string::npos)) {
            return BuiltinResult{usage(errors, name, syntax)};
        }
        const int result = exporting ? ::setenv(key.c_str(), args[1].c_str() + separator + 1, 1)
                                     : ::unsetenv(key.c_str());
        return BuiltinResult{result == 0 ? 0 : report_error(errors, name, {errno, std::generic_category()})};
    }
    if (name == "help") {
        if (args.size() != 1) {
            return BuiltinResult{usage(errors, name, "")};
        }
        output << "BLACKSITE commands\n"
               << "  cd [directory]     Change the shell's current directory\n"
               << "  pwd                Print the physical working directory\n"
               << "  export NAME=VALUE  Set an inherited environment variable\n"
               << "  unset NAME         Remove an environment variable\n"
               << "  exit [0-255]       Exit with the given or previous status\n"
               << "  help               Show this list\n"
               << "  clear, cls         Clear the terminal screen\n"
               << "External commands support pipelines and file redirections.\n"
               << "Built-ins support pipelines and file redirections.\n"
               << "  jobs               List running and stopped jobs\n"
               << "  fg [%job]          Resume a job in the foreground\n"
               << "  bg [%job]          Resume a job in the background\n"
               << "  sysinfo            Show Linux system identity\n"
               << "  telemetry          Sample CPU, RAM, disks and network\n"
               << "  proc               Inspect and signal processes\n"
               << "  profile program    Measure external command execution\n"
               << "  net                Inspect interfaces, sockets and DNS\n";
#ifdef BLACKSITE_HAS_FORENSICS
        output << "  inspect, hex, strings   Inspect local files\n"
               << "  hash, entropy           Analyze file contents\n"
               << "  elf, checksec, report   Inspect binaries and generate reports\n";
#endif
#ifdef BLACKSITE_HAS_DEBUGGER
        output << "  debug PROGRAM           Open the native debugger\n"
               << "  trace PROGRAM           Trace Linux system calls\n";
#endif
#ifdef BLACKSITE_HAS_SANDBOX
        output << "  sandbox PROGRAM         Run a program with explicit Linux restrictions\n";
#endif
        return BuiltinResult{output ? 0 : 1};
    }
#ifdef BLACKSITE_HAS_SANDBOX
    if (name == "sandbox") { return BuiltinResult{run_sandbox_command(args, output, errors)}; }
#endif
#ifdef BLACKSITE_HAS_DEBUGGER
    if (name == "debug" || name == "trace") { return BuiltinResult{run_debug_command(args, output, errors)}; }
#endif
#ifdef BLACKSITE_HAS_FORENSICS
    if (is_forensics_command(name)) { return BuiltinResult{run_forensics_command(args, output, errors)}; }
#endif
    if (name == "net") { return BuiltinResult{run_network_command(args, output, errors)}; }
    return run_system_command(command, output, errors);
}

}  // namespace blacksite::shell
