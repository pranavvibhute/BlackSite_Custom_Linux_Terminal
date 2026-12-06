#pragma once

#include <filesystem>
#include <iosfwd>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace blacksite::sandbox {

struct Policy {
    unsigned memory_mib{256};
    unsigned cpu_seconds{2};
    unsigned processes{1};
    unsigned timeout_ms{5000};
    bool namespaces{false};
    std::vector<std::filesystem::path> read_paths;
    std::vector<std::filesystem::path> write_paths;
    std::optional<std::filesystem::path> cgroup;
};

struct Capabilities {
    int landlock_abi{};
    bool seccomp{};
    bool cgroup_v2{};
    std::string namespaces_error;
};

Capabilities capabilities();
int execute(const Policy& policy, std::span<const std::string> command, std::ostream& audit);

}  // namespace blacksite::sandbox
