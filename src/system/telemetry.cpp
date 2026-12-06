#include "blacksite/system/telemetry.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <string_view>
#include <sys/statvfs.h>
#include <sys/utsname.h>

namespace blacksite::system {
namespace {

std::string trimmed(std::string_view text)
{
    const auto start = text.find_first_not_of(" \t");
    return start == text.npos ? std::string{}
        : std::string{text.substr(start, text.find_last_not_of(" \t\r") - start + 1)};
}

std::string property(const char* path, std::string_view key, char separator)
{
    std::ifstream input{path};
    for (std::string line; std::getline(input, line);) {
        const auto split = line.find(separator);
        if (split == line.npos || trimmed(std::string_view{line}.substr(0, split)) != key) {
            continue;
        }
        auto value = trimmed(std::string_view{line}.substr(split + 1));
        if (value.size() >= 2 && (value.front() == '"' || value.front() == '\'') && value.back() == value.front()) {
            value = value.substr(1, value.size() - 2);
        }
        return value;
    }
    return {};
}

}  // namespace

std::map<std::string, CpuTicks> read_cpu(std::istream& input)
{
    std::map<std::string, CpuTicks> counters;
    for (std::string line; std::getline(input, line);) {
        std::istringstream row{line};
        std::string name;
        std::array<std::uint64_t, 8> ticks{};
        if (!(row >> name) || !name.starts_with("cpu")
            || !(row >> ticks[0] >> ticks[1] >> ticks[2] >> ticks[3])) {
            continue;
        }
        for (std::size_t index = 4; index < ticks.size() && row >> ticks[index]; ++index) {}
        CpuTicks value{0, ticks[3] + ticks[4]};
        // Guest counters are already included in user and nice.
        for (const auto tick : ticks) {
            value.total += tick;
        }
        counters.emplace(std::move(name), value);
    }
    return counters;
}

std::optional<Memory> read_memory(std::istream& input)
{
    std::map<std::string, std::uint64_t> fields;
    for (std::string line; std::getline(input, line);) {
        std::istringstream row{line};
        std::string name, unit;
        std::uint64_t count{};
        if (row >> name >> count >> unit && unit == "kB") {
            fields.emplace(std::move(name), count * 1024);
        }
    }
    if (!fields.contains("MemTotal:") || !fields.contains("MemAvailable:")
        || !fields.contains("SwapTotal:") || !fields.contains("SwapFree:")) {
        return std::nullopt;
    }
    return Memory{{fields.at("MemTotal:"), fields.at("MemAvailable:")},
                  {fields.at("SwapTotal:"), fields.at("SwapFree:")}};
}

std::map<std::string, Transfer> read_disks(std::istream& input)
{
    std::map<std::string, Transfer> counters;
    for (std::string line; std::getline(input, line);) {
        std::istringstream row{line};
        unsigned major{}, minor{};
        std::string name;
        std::uint64_t unused{}, read{}, written{};
        if (row >> major >> minor >> name >> unused >> unused >> read >> unused >> unused >> unused >> written) {
            counters.emplace(std::move(name), Transfer{read * 512, written * 512});
        }
    }
    return counters;
}

std::map<std::string, Transfer> read_network(std::istream& input)
{
    std::map<std::string, Transfer> counters;
    for (std::string line; std::getline(input, line);) {
        const auto separator = line.find(':');
        if (separator == line.npos) {
            continue;
        }
        std::istringstream row{line.substr(separator + 1)};
        std::array<std::uint64_t, 9> fields{};
        if (std::ranges::all_of(fields, [&row](auto& field) { return bool(row >> field); })) {
            counters.emplace(trimmed(std::string_view{line}.substr(0, separator)), Transfer{fields[0], fields[8]});
        }
    }
    return counters;
}

std::optional<double> cpu_percent(CpuTicks before, CpuTicks after)
{
    if (after.total <= before.total || after.idle < before.idle) {
        return std::nullopt;
    }
    const auto total = after.total - before.total;
    const auto idle = after.idle - before.idle;
    if (idle > total) {
        return std::nullopt;
    }
    return 100 * static_cast<double>(total - idle) / static_cast<double>(total);
}

std::optional<TransferRate> transfer_rate(Transfer before, Transfer after, double seconds)
{
    if (seconds <= 0 || after.read < before.read || after.written < before.written) {
        return std::nullopt;
    }
    return TransferRate{static_cast<double>(after.read - before.read) / seconds,
                        static_cast<double>(after.written - before.written) / seconds};
}

SystemIdentity identify_system()
{
    SystemIdentity result;
    utsname identity{};
    if (::uname(&identity) == 0) {
        result.hostname = identity.nodename;
        result.kernel = identity.release;
        result.architecture = identity.machine;
    }
    result.distribution = property("/etc/os-release", "PRETTY_NAME", '=');
    result.cpu_model = property("/proc/cpuinfo", "model name", ':');
    std::ifstream cpu{"/proc/stat"};
    const auto counters = read_cpu(cpu);
    result.logical_cpus = static_cast<unsigned>(counters.size() - counters.contains("cpu"));
    return result;
}

Snapshot sample_system(const std::filesystem::path& filesystem_path)
{
    Snapshot result{};
    result.captured = std::chrono::steady_clock::now();
    std::ifstream cpu{"/proc/stat"}, memory{"/proc/meminfo"}, disks{"/proc/diskstats"}, network{"/proc/net/dev"};
    result.cpu = read_cpu(cpu);
    result.memory = read_memory(memory);
    result.disks = read_disks(disks);
    result.network = read_network(network);
    struct statvfs filesystem {};
    if (::statvfs(filesystem_path.c_str(), &filesystem) == 0) {
        result.filesystem = Capacity{filesystem.f_blocks * filesystem.f_frsize,
                                     filesystem.f_bfree * filesystem.f_frsize};
    }

    double uptime{};
    if (std::ifstream{"/proc/uptime"} >> uptime) {
        result.uptime = uptime;
    }
    std::array<double, 3> load{};
    if (std::ifstream{"/proc/loadavg"} >> load[0] >> load[1] >> load[2]) {
        result.load = load;
    }
    std::error_code error;
    for (std::filesystem::directory_iterator zone{"/sys/class/thermal", error}, end;
         !error && zone != end; zone.increment(error)) {
        const auto id = zone->path().filename().string();
        if (!id.starts_with("thermal_zone")) {
            continue;
        }
        double milli_celsius{};
        std::string label;
        std::getline(std::ifstream{zone->path() / "type"}, label);
        if (std::ifstream{zone->path() / "temp"} >> milli_celsius) {
            result.temperatures.emplace(label.empty() ? id : label + " (" + id + ')', milli_celsius / 1000);
        }
    }
    return result;
}

TelemetryCollector::TelemetryCollector(std::filesystem::path filesystem_path, std::chrono::milliseconds interval,
                                       std::size_t history_size)
    : worker_{[this, path = std::move(filesystem_path), interval = std::max(interval, std::chrono::milliseconds{1}),
               history_size = std::max<std::size_t>(1, history_size)](std::stop_token stop) {
        while (!stop.stop_requested()) {
            auto sample = sample_system(path);
            std::unique_lock lock{mutex_};
            if (history_.size() == history_size) {
                history_.pop_front();
            }
            history_.push_back(std::move(sample));
            changed_.notify_all();
            changed_.wait_for(lock, stop, interval, [] { return false; });
        }
    }}
{
}

std::optional<Snapshot> TelemetryCollector::wait_next(
    std::optional<std::chrono::steady_clock::time_point> previous, std::chrono::milliseconds timeout)
{
    std::unique_lock lock{mutex_};
    if (!changed_.wait_for(lock, timeout, [&] {
        return !history_.empty() && (!previous || history_.back().captured > *previous);
    })) {
        return std::nullopt;
    }
    return history_.back();
}

std::vector<Snapshot> TelemetryCollector::history() const
{
    std::lock_guard lock{mutex_};
    return {history_.begin(), history_.end()};
}

}  // namespace blacksite::system
