#include "blacksite/system/process.hpp"
#include "blacksite/system/telemetry.hpp"

#include <iostream>
#include <sstream>

using namespace blacksite::system;
using namespace std::chrono_literals;

int main()
{
    std::istringstream cpu{"cpu 10 2 3 20 5 4 3 1 99 99\ncpu0 1 2 3 4\nintr 1 2 3 4\n"};
    const auto ticks = read_cpu(cpu);
    if (ticks.size() != 2 || ticks.at("cpu").total != 48 || ticks.at("cpu").idle != 25
        || cpu_percent({100, 60}, {200, 110}) != 50 || cpu_percent({100, 60}, {90, 70})) {
        std::cerr << "CPU parsing or delta failed\n";
        return 1;
    }
    std::istringstream mem{"MemTotal: 1000 kB\nMemAvailable: 250 kB\nSwapTotal: 20 kB\nSwapFree: 10 kB\n"};
    const auto memory = read_memory(mem);
    if (!memory || memory->ram.total != 1024000 || memory->ram.available != 256000 || memory->swap.available != 10240) {
        std::cerr << "Memory parsing failed\n";
        return 1;
    }
    std::istringstream disk{"8 0 sda 1 2 12 3 4 5 20 6\n"};
    std::istringstream network{"header\n eth0: 80 1 2 3 4 5 6 7 250 9\n"};
    const auto disk_data = read_disks(disk);
    const auto net_data = read_network(network);
    const auto rate = transfer_rate({40, 200}, net_data.at("eth0"), 0.5);
    if (disk_data.at("sda").read != 6144 || disk_data.at("sda").written != 10240
        || !rate || rate->read != 80 || rate->written != 100 || transfer_rate({90, 0}, {80, 2}, 0.5)) {
        std::cerr << "Transfer parsing or rate failed\n";
        return 1;
    }
    const auto process = parse_process_stat("123 (odd ) name\nwith spaces) S 12 1 2 3 4 5 6 7 8 9 "
                                                           "10 11 12 13 14 15 3 0 120 4096 2", 4096);
    if (!process || process->pid != 123 || process->parent != 12 || process->name != "odd ) name\nwith spaces"
        || process->cpu_ticks != 21 || process->threads != 3 || process->start_ticks != 120
        || process->resident_bytes != 8192 || parse_process_stat("10 (broken) S 1", 4096)) {
        std::cerr << "Process stat parsing failed\n";
        return 1;
    }
    TelemetryCollector collector{".", 10ms, 2};
    auto snapshot = collector.wait_next(std::nullopt, 5s);
    for (int index = 0; index < 3 && snapshot; ++index) {
        snapshot = collector.wait_next(snapshot->captured, 5s);
    }
    const auto history = collector.history();
    if (!snapshot || history.size() != 2 || history.front().captured >= history.back().captured) {
        std::cerr << "Collector history failed\n";
        return 1;
    }
}
