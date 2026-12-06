#include "system_commands.hpp"

#include "blacksite/system/process.hpp"
#include "blacksite/system/telemetry.hpp"

#include <algorithm>
#include <charconv>
#include <csignal>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <limits>
#include <ostream>
#include <set>
#include <system_error>
#include <unistd.h>

namespace blacksite::shell {
namespace {

using namespace system;

std::optional<unsigned> positive(std::string_view text, unsigned maximum)
{
    unsigned value{};
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end || value == 0 || value > maximum) {
        return std::nullopt;
    }
    return value;
}

int usage(std::ostream& errors, std::string_view syntax)
{
    errors << "blacksite: usage: " << syntax << '\n';
    return 2;
}

std::string_view available(const std::string& value)
{
    return value.empty() ? std::string_view{"N/A"} : value;
}

void capacity(std::ostream& output, std::string_view label, std::optional<Capacity> value)
{
    output << label << ": ";
    if (value) {
        output << value->total - std::min(value->total, value->available) << " / " << value->total
               << " bytes used (" << value->available << " available)\n";
    } else {
        output << "N/A\n";
    }
}

void rates(std::ostream& output, std::string_view label, const std::map<std::string, Transfer>& previous,
           const std::map<std::string, Transfer>& current, double elapsed, bool disks)
{
    bool printed = false;
    for (const auto& [name, count] : current) {
        std::error_code error;
        if (disks && ((count.read == 0 && count.written == 0)
                      || std::filesystem::exists(std::filesystem::path{"/sys/class/block"} / name / "partition", error))) {
            continue;
        }
        printed = true;
        const auto before = previous.find(name);
        const auto rate = before == previous.end() ? std::nullopt : transfer_rate(before->second, count, elapsed);
        output << label << ' ' << name << ": ";
        if (rate) {
            output << rate->read << " / " << rate->written << " B/s\n";
        } else {
            output << "N/A\n";
        }
    }
    if (!printed) {
        output << label << ": N/A\n";
    }
}

void show_sample(std::ostream& output, const Snapshot& before, const Snapshot& after)
{
    output << std::fixed << std::setprecision(1);
    for (const auto& [name, ticks] : after.cpu) {
        const auto previous = before.cpu.find(name);
        const auto percentage = previous == before.cpu.end() ? std::nullopt : cpu_percent(previous->second, ticks);
        output << "CPU " << name << ": ";
        if (percentage) {
            output << *percentage << "%\n";
        } else {
            output << "N/A\n";
        }
    }
    if (after.cpu.empty()) {
        output << "CPU: N/A\n";
    }
    capacity(output, "RAM", after.memory ? std::optional{after.memory->ram} : std::nullopt);
    capacity(output, "Swap", after.memory ? std::optional{after.memory->swap} : std::nullopt);
    capacity(output, "Filesystem", after.filesystem);
    output << "Uptime: ";
    if (after.uptime) {
        output << *after.uptime << " s\n";
    } else {
        output << "N/A\n";
    }
    output << "Load average: ";
    if (after.load) {
        output << (*after.load)[0] << ' ' << (*after.load)[1] << ' ' << (*after.load)[2] << '\n';
    } else {
        output << "N/A\n";
    }
    for (const auto& [sensor, temperature] : after.temperatures) {
        output << "Temperature " << sensor << ": " << temperature << " C\n";
    }
    if (after.temperatures.empty()) {
        output << "Temperature: N/A\n";
    }
    const auto elapsed = std::chrono::duration<double>(after.captured - before.captured).count();
    rates(output, "Disk read/write", before.disks, after.disks, elapsed, true);
    rates(output, "Network receive/send", before.network, after.network, elapsed, false);
}

int telemetry(std::span<const std::string> args, std::ostream& output, std::ostream& errors)
{
    const auto samples = args.size() > 1 ? positive(args[1], 10000) : std::optional{1U};
    const auto interval = args.size() > 2 ? positive(args[2], 60000) : std::optional{250U};
    if (args.size() > 3 || !samples || !interval) {
        return usage(errors, "telemetry [samples:1-10000 [interval-ms:1-60000]]");
    }

    const auto refresh = std::chrono::milliseconds{*interval};
    TelemetryCollector collector{".", refresh};
    const auto timeout = refresh + std::chrono::seconds{5};
    auto before = collector.wait_next(std::nullopt, timeout);
    for (unsigned index = 0; before && index < *samples; ++index) {
        auto after = collector.wait_next(before->captured, timeout);
        if (!after) {
            before.reset();
            break;
        }
        if (index != 0) {
            output << '\n';
        }
        show_sample(output, *before, *after);
        output.flush();
        if (!output) {
            return 1;
        }
        before = std::move(after);
    }
    if (!before) {
        errors << "blacksite: telemetry: sample timed out\n";
        return 1;
    }
    return 0;
}

std::string display(std::string value)
{
    for (auto& character : value) {
        if (static_cast<unsigned char>(character) < 32 || character == 127) {
            character = '?';
        }
    }
    return value;
}

struct ProcessClock {
    std::optional<double> uptime;
    long ticks_per_second;

    std::optional<double> age(const Process& process) const
    {
        if (!uptime || ticks_per_second <= 0) {
            return std::nullopt;
        }
        return std::max(0.0, *uptime - static_cast<double>(process.start_ticks) / static_cast<double>(ticks_per_second));
    }

    double cpu(const Process& process) const
    {
        const auto duration = age(process);
        if (!duration || *duration <= 0) {
            return -1;
        }
        return 100 * (static_cast<double>(process.cpu_ticks) / static_cast<double>(ticks_per_second)) / *duration;
    }
};

void print_process(std::ostream& output, const Process& process, const ProcessClock& clock)
{
    const auto cpu = clock.cpu(process);
    output << process.pid << ' ' << process.parent << ' ' << process.state << ' '
           << (process.uid ? std::to_string(*process.uid) : "N/A") << ' ';
    if (cpu < 0) {
        output << "N/A";
    } else {
        output << std::fixed << std::setprecision(1) << cpu;
    }
    output << ' ' << process.resident_bytes << ' ' << process.virtual_bytes << ' ' << process.threads << ' ';
    if (const auto age = clock.age(process)) {
        output << std::fixed << std::setprecision(1) << *age;
    } else {
        output << "N/A";
    }
    output << ' ' << display(process.name);
    if (!process.arguments.empty()) {
        output << " | " << display(process.arguments);
    }
    output << '\n';
}

void process_tree(std::ostream& output, const std::vector<Process>& processes)
{
    std::map<pid_t, const Process*> by_pid;
    std::map<pid_t, std::vector<const Process*>> children;
    for (const auto& process : processes) {
        by_pid.emplace(process.pid, &process);
    }
    for (const auto& process : processes) {
        const auto parent = by_pid.find(process.parent);
        const bool valid_parent = parent != by_pid.end() && process.parent != process.pid
                               && parent->second->start_ticks <= process.start_ticks;
        children[valid_parent ? process.parent : 0].push_back(&process);
    }
    std::vector<std::pair<const Process*, std::size_t>> pending;
    const auto push_children = [&](pid_t pid, std::size_t depth) {
        const auto found = children.find(pid);
        if (found != children.end()) {
            for (auto child = found->second.rbegin(); child != found->second.rend(); ++child) {
                pending.emplace_back(*child, depth);
            }
        }
    };
    std::set<pid_t> seen;
    const auto show_pending = [&] {
        while (!pending.empty()) {
            const auto [process, depth] = pending.back();
            pending.pop_back();
            if (!seen.insert(process->pid).second) {
                continue;
            }
            output << std::string(std::min<std::size_t>(depth, 64) * 2, ' ') << process->pid << ' '
                   << display(process->name) << " [" << process->state << "]\n";
            push_children(process->pid, depth + 1);
        }
    };
    push_children(0, 0);
    show_pending();
    // A process can change parents during enumeration. Keep disconnected rows visible.
    for (const auto& process : processes) {
        if (!seen.contains(process.pid)) {
            pending.emplace_back(&process, 0);
            show_pending();
        }
    }
}

int processes(std::span<const std::string> args, std::ostream& output, std::ostream& errors)
{
    constexpr std::string_view syntax =
        "proc list [--match text] [--state S] [--sort pid|cpu|rss] | tree | info PID | stop PID | resume PID | term PID";
    if (args.size() < 2) {
        return usage(errors, syntax);
    }
    const auto& action = args[1];
    if (action == "tree" && args.size() == 2) {
        process_tree(output, enumerate_processes());
        return output ? 0 : 1;
    }

    if (action == "stop" || action == "resume" || action == "term") {
        const auto pid = args.size() == 3 ? positive(args[2], std::numeric_limits<pid_t>::max()) : std::nullopt;
        if (!pid) {
            return usage(errors, syntax);
        }
        const auto signal = action == "stop" ? SIGSTOP : action == "resume" ? SIGCONT : SIGTERM;
        const int error = signal_process(static_cast<pid_t>(*pid), signal);
        if (error != 0) {
            errors << "blacksite: proc " << action << ' ' << *pid << ": "
                   << std::generic_category().message(error) << '\n';
        }
        return error == 0 ? 0 : 1;
    }

    double boot_seconds{};
    const auto uptime = std::ifstream{"/proc/uptime"} >> boot_seconds
        ? std::optional{boot_seconds} : std::nullopt;
    const ProcessClock clock{uptime, ::sysconf(_SC_CLK_TCK)};
    constexpr std::string_view header = "PID PPID STATE UID CPU% RSS_BYTES VSZ_BYTES THREADS AGE_S NAME | COMMAND\n";
    if (action == "info") {
        const auto pid = args.size() == 3 ? positive(args[2], std::numeric_limits<pid_t>::max()) : std::nullopt;
        if (!pid) {
            return usage(errors, syntax);
        }
        const auto process = inspect_process(static_cast<pid_t>(*pid));
        if (!process) {
            errors << "blacksite: proc: PID " << *pid << " is unavailable\n";
            return 1;
        }
        output << header;
        print_process(output, *process, clock);
        return output ? 0 : 1;
    }
    if (action != "list") {
        return usage(errors, syntax);
    }
    std::string_view match, state, sort = "pid";
    for (std::size_t index = 2; index < args.size(); index += 2) {
        if (index + 1 == args.size()) {
            return usage(errors, syntax);
        }
        const auto& key = args[index];
        const auto& value = args[index + 1];
        if (key == "--match") {
            match = value;
        } else if (key == "--state" && value.size() == 1) {
            state = value;
        } else if (key == "--sort" && (value == "pid" || value == "cpu" || value == "rss")) {
            sort = value;
        } else {
            return usage(errors, syntax);
        }
    }
    auto rows = enumerate_processes();
    std::erase_if(rows, [&](const auto& item) {
        return (!item.name.contains(match) && !item.arguments.contains(match))
            || (!state.empty() && item.state != state.front());
    });
    if (sort == "cpu") {
        std::ranges::stable_sort(rows, std::ranges::greater{}, [&](const auto& item) { return clock.cpu(item); });
    } else if (sort == "rss") {
        std::ranges::stable_sort(rows, std::ranges::greater{}, &Process::resident_bytes);
    }
    output << header;
    for (const auto& row : rows) {
        print_process(output, row, clock);
    }
    return output ? 0 : 1;
}

}  // namespace

std::optional<BuiltinResult> run_system_command(const Command& command, std::ostream& output, std::ostream& errors)
{
    const auto& args = command.arguments;
    const auto& name = args.front();
    if (name == "sysinfo") {
        if (args.size() != 1) {
            return BuiltinResult{usage(errors, "sysinfo")};
        }
        const auto identity = identify_system();
        if (std::getenv("BLACKSITE_COLOR_PROMPT")) {
            constexpr std::array mark{"       /\\", "      /  \\", "     / /\\ \\", "    / /  \\ \\",
                "   / / /\\ \\ \\", "  / /_/  \\_\\ \\", " /____________\\"};
            const std::array<std::string_view, 7> labels{"Host", "OS", "Kernel", "CPU", "Logical CPUs", "Architecture", "Shell"};
            const std::array values{identity.hostname, identity.distribution, identity.kernel, identity.cpu_model,
                std::to_string(identity.logical_cpus), identity.architecture, std::string{"BLACKSITE"}};
            for (std::size_t index = 0; index < mark.size(); ++index) {
                output << "  \x1b[96m" << std::left << std::setw(21) << mark[index]
                       << std::setw(15) << (std::string{labels[index]} + ':') << "\x1b[0m"
                       << available(values[index]) << '\n';
            }
            return BuiltinResult{output ? 0 : 1};
        }
        output << "Hostname: " << available(identity.hostname) << "\nKernel: " << available(identity.kernel)
               << "\nArchitecture: " << available(identity.architecture)
               << "\nDistribution: " << available(identity.distribution)
               << "\nCPU model: " << available(identity.cpu_model) << "\nLogical CPUs: ";
        if (identity.logical_cpus != 0) {
            output << identity.logical_cpus << '\n';
        } else {
            output << "N/A\n";
        }
        return BuiltinResult{output ? 0 : 1};
    }
    if (name == "telemetry") {
        return BuiltinResult{telemetry(args, output, errors)};
    }
    if (name == "proc") {
        return BuiltinResult{processes(args, output, errors)};
    }
    if (name == "profile") {
        if (args.size() < 2) {
            return BuiltinResult{usage(errors, "profile program [arguments...]")};
        }
        return BuiltinResult{profile_process(std::span{args}.subspan(1), errors)};
    }
    return std::nullopt;
}

}  // namespace blacksite::shell
