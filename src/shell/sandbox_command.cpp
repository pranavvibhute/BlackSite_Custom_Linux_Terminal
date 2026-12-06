#include "sandbox_command.hpp"
#include "blacksite/sandbox/sandbox.hpp"

#include <charconv>
#include <ostream>
#include <string_view>

namespace blacksite::shell {
namespace {

int usage(std::ostream& errors)
{
    errors << "blacksite: usage: sandbox --capabilities\n"
           << "  sandbox [--isolate] [--read PATH] [--write PATH] [--memory-mib N]\n"
           << "          [--cpu-seconds N] [--timeout-ms N] [--cgroup PATH] [--processes N] -- PROGRAM [ARGS...]\n";
    return 2;
}

bool parse_limit(std::string_view text, unsigned maximum, unsigned& value)
{
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, value);
    return parsed.ec == std::errc{} && parsed.ptr == end && value > 0 && value <= maximum;
}

}  // namespace

int run_sandbox_command(std::span<const std::string> args, std::ostream& output, std::ostream& errors)
{
    if (args.size() == 2 && args[1] == "--capabilities") {
        const auto support = sandbox::capabilities();
        output << "Landlock ABI: " << support.landlock_abi << (support.landlock_abi < 3 ? " (unavailable)" : "") << '\n'
               << "Seccomp: " << (support.seccomp ? "available" : "unavailable") << '\n'
               << "User, mount, PID, network, IPC, hostname and cgroup namespaces: "
               << (support.namespaces_error.empty() ? "available" : support.namespaces_error) << '\n'
               << "Cgroup v2: " << (support.cgroup_v2 ? "mounted (delegation requires a writable subtree)" : "unavailable")
               << '\n';
        return output ? 0 : 1;
    }

    sandbox::Policy policy;
    std::size_t index = 1;
    for (; index < args.size() && args[index].starts_with('-'); ++index) {
        const std::string_view flag = args[index];
        if (flag == "--") { ++index; break; }
        if (flag == "--isolate") { policy.namespaces = true; continue; }
        if (++index >= args.size() || args[index].empty()) { return usage(errors); }
        const auto& value = args[index];
        if (flag == "--read") {
            policy.read_paths.emplace_back(value);
        } else if (flag == "--write") {
            policy.write_paths.emplace_back(value);
        } else if (flag == "--cgroup") {
            policy.cgroup = value;
        } else if (flag == "--memory-mib" && parse_limit(value, 65536, policy.memory_mib)) {
            continue;
        } else if (flag == "--cpu-seconds" && parse_limit(value, 86400, policy.cpu_seconds)) {
            continue;
        } else if (flag == "--timeout-ms" && parse_limit(value, 3600000, policy.timeout_ms)) {
            continue;
        } else if (flag == "--processes" && parse_limit(value, 4096, policy.processes)) {
            continue;
        } else {
            return usage(errors);
        }
    }
    if (index >= args.size()) { return usage(errors); }
    return sandbox::execute(policy, args.subspan(index), errors);
}

}  // namespace blacksite::shell
