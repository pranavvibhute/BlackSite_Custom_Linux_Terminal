#pragma once

#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <sys/types.h>

namespace blacksite::system {

struct Process {
    pid_t pid{};
    pid_t parent{};
    std::string name;
    char state{};
    std::uint64_t cpu_ticks{};
    std::uint64_t start_ticks{};
    std::uint64_t virtual_bytes{};
    std::uint64_t resident_bytes{};
    unsigned threads{};
    std::optional<uid_t> uid;
    std::string arguments;
};

std::optional<Process> parse_process_stat(std::string_view text, std::uint64_t page_size);
std::optional<Process> inspect_process(pid_t pid, const std::filesystem::path& proc = "/proc");
std::vector<Process> enumerate_processes(const std::filesystem::path& proc = "/proc");
int signal_process(pid_t pid, int signal);
int profile_process(std::span<const std::string> arguments, std::ostream& report);

}  // namespace blacksite::system
