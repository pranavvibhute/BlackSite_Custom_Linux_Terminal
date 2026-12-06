#pragma once

#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <istream>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace blacksite::system {

struct CpuTicks {
    std::uint64_t total{};
    std::uint64_t idle{};
};

struct Transfer {
    std::uint64_t read{};
    std::uint64_t written{};
};

struct TransferRate {
    double read{};
    double written{};
};

struct Capacity {
    std::uint64_t total{};
    std::uint64_t available{};
};

struct Memory {
    Capacity ram;
    Capacity swap;
};

struct SystemIdentity {
    std::string hostname;
    std::string kernel;
    std::string architecture;
    std::string distribution;
    std::string cpu_model;
    unsigned logical_cpus{};
};

struct Snapshot {
    std::chrono::steady_clock::time_point captured;
    std::map<std::string, CpuTicks> cpu;
    std::map<std::string, Transfer> disks;
    std::map<std::string, Transfer> network;
    std::map<std::string, double> temperatures;
    std::optional<Memory> memory;
    std::optional<Capacity> filesystem;
    std::optional<double> uptime;
    std::optional<std::array<double, 3>> load;
};

std::map<std::string, CpuTicks> read_cpu(std::istream& input);
std::optional<Memory> read_memory(std::istream& input);
std::map<std::string, Transfer> read_disks(std::istream& input);
std::map<std::string, Transfer> read_network(std::istream& input);
std::optional<double> cpu_percent(CpuTicks before, CpuTicks after);
std::optional<TransferRate> transfer_rate(Transfer before, Transfer after, double seconds);

SystemIdentity identify_system();
Snapshot sample_system(const std::filesystem::path& filesystem_path);

class TelemetryCollector {
public:
    TelemetryCollector(std::filesystem::path filesystem_path, std::chrono::milliseconds interval,
                       std::size_t history_size = 120);
    std::optional<Snapshot> wait_next(std::optional<std::chrono::steady_clock::time_point> previous,
                                     std::chrono::milliseconds timeout);
    std::vector<Snapshot> history() const;

private:
    mutable std::mutex mutex_;
    std::condition_variable_any changed_;
    std::deque<Snapshot> history_;
    std::jthread worker_;
};

}  // namespace blacksite::system
