#include "dashboard.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <optional>
#include <pwd.h>
#include <sstream>
#include <unistd.h>

namespace blacksite::ui::workstation {
namespace {

std::string address(std::string_view field, bool ipv6)
{
    const auto split = field.find(':');
    const std::size_t length = ipv6 ? 32U : 8U;
    if (split != length) {
        return "?";
    }
    std::array<std::uint32_t, 4> words{};
    for (std::size_t index = 0; index < length / 8; ++index) {
        const auto start = field.data() + index * 8;
        const auto parsed = std::from_chars(start, start + 8, words[index], 16);
        if (parsed.ec != std::errc{} || parsed.ptr != start + 8) {
            return "?";
        }
    }
    unsigned port{};
    const auto end = field.data() + field.size();
    const auto parsed = std::from_chars(field.data() + split + 1, end, port, 16);
    if (parsed.ec != std::errc{} || parsed.ptr != end) {
        return "?";
    }
    std::array<char, INET6_ADDRSTRLEN> text{};
    if (!::inet_ntop(ipv6 ? AF_INET6 : AF_INET, words.data(), text.data(), text.size())) {
        return "?";
    }
    if (port == 0 && std::ranges::all_of(words, [](auto word) { return word == 0; })) {
        return "*:*";
    }
    return (ipv6 ? "[" + std::string{text.data()} + "]" : std::string{text.data()}) + ':' + std::to_string(port);
}

std::string state(std::string_view code, bool datagram)
{
    constexpr std::array names{"?", "ESTABLISHED", "SYN SENT", "SYN RECV", "FIN WAIT 1", "FIN WAIT 2",
                               "TIME WAIT", "CLOSE", "CLOSE WAIT", "LAST ACK", "LISTEN", "CLOSING", "NEW SYN RECV"};
    if (datagram && code == "07") {
        return "UNCONNECTED";
    }
    unsigned value{};
    const auto parsed = std::from_chars(code.data(), code.data() + code.size(), value, 16);
    return parsed.ec == std::errc{} && value < names.size() ? names[value] : "?";
}

bool add_connections(Activity& result, std::string_view table, std::string_view protocol, bool ipv6)
{
    std::ifstream file{"/proc/net/" + std::string{table}};
    if (!file) {
        return false;
    }
    std::string line;
    std::getline(file, line);
    while (result.connections.size() < 2000 && std::getline(file, line)) {
        std::istringstream row{line};
        std::string slot, local, peer, status;
        if (row >> slot >> local >> peer >> status) {
            result.connections.push_back({std::string{protocol}, address(local, ipv6), address(peer, ipv6),
                                          state(status, protocol == "UDP")});
        }
    }
    return true;
}

std::string decimal(double value, int places = 0)
{
    std::ostringstream output;
    output << std::fixed << std::setprecision(places) << value;
    return output.str();
}

std::optional<double> percent(system::Capacity capacity)
{
    if (capacity.total == 0) {
        return std::nullopt;
    }
    return 100 * (1 - static_cast<double>(std::min(capacity.available, capacity.total))
        / static_cast<double>(capacity.total));
}

std::optional<double> overall_cpu(const system::Snapshot& previous, const system::Snapshot& current)
{
    const auto before = previous.cpu.find("cpu"), after = current.cpu.find("cpu");
    if (before == previous.cpu.end() || after == current.cpu.end()) {
        return std::nullopt;
    }
    return system::cpu_percent(before->second, after->second);
}

std::optional<double> overall_network(const system::Snapshot& previous, const system::Snapshot& current)
{
    const auto elapsed = std::chrono::duration<double>(current.captured - previous.captured).count();
    std::optional<double> total;
    for (const auto& [name, value] : current.network) {
        const auto before = previous.network.find(name);
        if (before != previous.network.end()) {
            if (const auto rate = system::transfer_rate(before->second, value, elapsed)) {
                total = total.value_or(0) + rate->read + rate->written;
            }
        }
    }
    return total;
}

void graph(Canvas& canvas, Rect area, const std::vector<double>& values, double ceiling)
{
    canvas.fill(area, rgb(0x071b22));
    canvas.line(area.x, area.y + area.h - 1, area.x + area.w, area.y + area.h - 1, border);
    if (values.size() < 2) {
        return;
    }
    const float step = area.w / static_cast<float>(values.size() - 1);
    const auto y = [&](double value) {
        return area.y + area.h - 2 - static_cast<float>(std::clamp(value / ceiling, 0.0, 1.0)) * (area.h - 5);
    };
    for (std::size_t index = 1; index < values.size(); ++index) {
        canvas.line(area.x + step * static_cast<float>(index - 1), y(values[index - 1]),
                    area.x + step * static_cast<float>(index), y(values[index]), accent);
    }
}

void meter(Canvas& canvas, Rect area, std::optional<double> amount, Color color)
{
    canvas.fill(area, rgb(0x1b3c4a));
    if (amount) {
        canvas.fill({area.x, area.y, area.w * static_cast<float>(std::clamp(*amount, 0.0, 100.0) / 100), area.h}, color);
    }
    canvas.line(area.x, area.y + area.h, area.x + area.w, area.y + area.h, border);
}

double usage(const system::Process& row, const Activity& activity)
{
    const auto ticks = ::sysconf(_SC_CLK_TCK);
    if (ticks <= 0) {
        return 0;
    }
    const auto frequency = static_cast<double>(ticks);
    const auto age = activity.uptime - static_cast<double>(row.start_ticks) / frequency;
    return age <= 0 ? 0 : 100 * static_cast<double>(row.cpu_ticks) / frequency / age;
}

}  // namespace

std::string bytes(double count)
{
    constexpr std::array units{"B", "KiB", "MiB", "GiB", "TiB"};
    std::size_t unit = 0;
    while (count >= 1024 && unit + 1 < units.size()) {
        count /= 1024;
        ++unit;
    }
    return decimal(count, unit == 0 ? 0 : 1) + ' ' + units[unit];
}

std::string visible_text(std::string value)
{
    for (auto& character : value) {
        if (static_cast<unsigned char>(character) < 32 || character == 127) {
            character = '?';
        }
    }
    return value;
}

Dashboard::Dashboard(const std::filesystem::path& directory)
    : telemetry_{std::make_unique<system::TelemetryCollector>(directory, std::chrono::milliseconds{250})},
      worker_{[this](std::stop_token stop) {
          while (!stop.stop_requested()) {
              auto stable = std::make_shared<Activity>();
              stable->processes = system::enumerate_processes();
              std::ifstream{"/proc/uptime"} >> stable->uptime;
              std::ifstream memory{"/proc/meminfo"};
              if (const auto capacity = system::read_memory(memory)) { stable->total_memory = capacity->ram.total; }
              for (const auto& row : stable->processes) {
                  if (!row.uid || stable->users.contains(*row.uid)) { continue; }
                  std::array<char, 4096> buffer{};
                  passwd account{}, *found{};
                  ::getpwuid_r(*row.uid, &account, buffer.data(), buffer.size(), &found);
                  stable->users.emplace(*row.uid, found ? visible_text(found->pw_name) : std::to_string(*row.uid));
              }
              stable->connections_available = add_connections(*stable, "tcp", "TCP", false);
              stable->connections_available |= add_connections(*stable, "tcp6", "TCP", true);
              stable->connections_available |= add_connections(*stable, "udp", "UDP", false);
              stable->connections_available |= add_connections(*stable, "udp6", "UDP", true);
              std::ranges::stable_sort(stable->processes, std::ranges::greater{},
                                      [&](const auto& item) { return usage(item, *stable); });
              activity_.store(std::move(stable));
              std::unique_lock lock{mutex_};
              refresh_.wait_for(lock, stop, std::chrono::seconds{2}, [this] { return refresh_requested_; });
              refresh_requested_ = false;
          }
      }}
{
}

void Dashboard::refresh()
{
    std::lock_guard lock{mutex_};
    refresh_requested_ = true;
    refresh_.notify_all();
}

void Dashboard::set_filesystem(std::filesystem::path path)
{
    telemetry_ = std::make_unique<system::TelemetryCollector>(std::move(path), std::chrono::milliseconds{250});
}

void Dashboard::telemetry(Canvas& canvas, Rect area)
{
    canvas.panel(area, rgb(0x061014));
    canvas.heading(area, "SYSTEM TELEMETRY");
    const auto samples = telemetry_->history();
    const system::Snapshot* latest = samples.empty() ? nullptr : &samples.back();
    std::vector<double> cpu, net;
    const auto start = samples.size() > 48 ? samples.size() - 48 : 1;
    for (auto i = start; i < samples.size(); ++i) {
        if (auto value = overall_cpu(samples[i - 1], samples[i])) { cpu.push_back(*value); }
        if (auto value = overall_network(samples[i - 1], samples[i])) { net.push_back(*value); }
    }

    const float width = (area.w - 32) / 2;
    const float height = (area.h - 58) / 2;
    const float left = area.x + 11, right = left + width + 10;
    const float top = area.y + 47, bottom = top + height + 8;
    const Rect cpu_box{left, top, width, height}, ram{right, top, width, height};
    const Rect disk{left, bottom, width, height}, network{right, bottom, width, height};
    for (const auto box : {cpu_box, ram, disk, network}) {
        canvas.panel(box, rgb(0x050e13), rgb(0x234753));
    }
    canvas.text(left + 16, top + 9, "CPU  |  " + (cpu.empty() ? std::string{"N/A"} : decimal(cpu.back()) + '%'),
                cyan, 17, width - 25, true);
    canvas.text(right + 16, bottom + 9, "NET  |  " + (net.empty() ? std::string{"N/A"} : bytes(net.back()) + "/s"),
                cyan, 17, width - 25, true);
    graph(canvas, {left + 16, top + 42, width - 32, height - 52}, cpu, 100);
    graph(canvas, {right + 16, bottom + 42, width - 32, height - 52}, net,
          net.empty() ? 1 : std::max(1.0, *std::ranges::max_element(net)));
    const auto capacity = [&](Rect box, std::string_view title, std::optional<system::Capacity> value, Color tint) {
        const auto usage_percent = value ? percent(*value) : std::nullopt;
        canvas.text(box.x + 16, box.y + 9, std::string{title} + "  |  "
                    + (usage_percent ? decimal(*usage_percent) + '%' : "N/A"), tint, 17, box.w - 27, true);
        if (value) {
            const auto used = value->total - std::min(value->total, value->available);
            canvas.text(box.x + 16, box.y + 35, bytes(static_cast<double>(used)) + " / "
                        + bytes(static_cast<double>(value->total)), foreground, 14, box.w - 27);
        }
        meter(canvas, {box.x + 16, box.y + box.h - 19, box.w - 32, 9}, usage_percent, tint);
    };
    capacity(ram, "RAM", latest && latest->memory ? std::optional{latest->memory->ram} : std::nullopt, cyan);
    capacity(disk, "DISK", latest ? latest->filesystem : std::nullopt, amber);
}

void Dashboard::processes(Canvas& canvas, Rect area, std::string_view filter, std::size_t selected,
                          std::size_t offset, bool filtering)
{
    canvas.panel(area);
    canvas.heading(area, "PROCESSES (TOP)", filtering ? "[ESC] Done" : "[F] Filter");
    const auto sample = activity();
    const float x = area.x + 18;
    const auto column = [&](float fraction) { return x + area.w * fraction; };
    canvas.text(x, area.y + 42, "PID", foreground, 14);
    canvas.text(column(.14F), area.y + 42, "USER", foreground, 14);
    canvas.text(column(.33F), area.y + 42, "CPU%", foreground, 14);
    canvas.text(column(.47F), area.y + 42, "MEM%", foreground, 14);
    canvas.text(column(.65F), area.y + 42, "CMD", foreground, 14);
    canvas.line(area.x + 10, area.y + 61, area.x + area.w - 10, area.y + 61, border);
    if (filtering || !filter.empty()) {
        canvas.text(x, area.y + area.h - 23, "Filter: " + std::string{filter}, cyan, 13, area.w - 35);
    }
    if (!sample || sample->processes.empty()) {
        canvas.text(x, area.y + 69, sample ? "No visible processes" : "Sampling...", muted, 14);
        return;
    }
    std::size_t matched = 0, shown = 0;
    const auto maximum = static_cast<std::size_t>(std::max(1.0F, (area.h - 67 - (filtering || !filter.empty() ? 23 : 0)) / 23));
    for (const auto& process : sample->processes) {
        if (!process.name.contains(filter) && !std::to_string(process.pid).contains(filter)) {
            continue;
        }
        const auto index = matched++;
        if (index < offset) { continue; }
        if (shown >= maximum) { break; }
        const float y = area.y + 68 + static_cast<float>(shown++) * 23;
        if (index == selected) {
            canvas.fill({area.x + 11, y - 1, area.w - 34, 22}, rgb(0x073440));
            canvas.line(area.x + 11, y - 1, area.x + area.w - 23, y - 1, accent);
            canvas.line(area.x + 11, y + 21, area.x + area.w - 23, y + 21, accent);
        }
        canvas.text(x, y, std::to_string(process.pid), index == selected ? cyan : foreground, 14);
        const auto user = process.uid ? sample->users.find(*process.uid) : sample->users.end();
        canvas.text(column(.14F), y, user == sample->users.end() ? "N/A" : user->second,
                    foreground, 14, area.w * .17F);
        canvas.text(column(.33F), y, decimal(usage(process, *sample), 1), foreground, 14);
        const auto memory = sample->total_memory
            ? decimal(100 * static_cast<double>(process.resident_bytes) / static_cast<double>(sample->total_memory), 1)
            : "N/A";
        canvas.text(column(.47F), y, memory, foreground, 14, area.w * .17F);
        canvas.text(column(.65F), y, visible_text(process.name), foreground, 14, area.w * .29F);
    }
    if (shown == 0) {
        canvas.text(x, area.y + 70, "No matching processes", muted, 14);
    }
    canvas.fill({area.x + area.w - 16, area.y + 65, 5, std::max(6.0F, area.h - 77)}, rgb(0x15313c));
    const float thumb = std::max(13.0F, (area.h - 77) * static_cast<float>(shown)
                                 / static_cast<float>(std::max(sample->processes.size(), shown)));
    canvas.fill({area.x + area.w - 16, area.y + 65, 5, thumb}, rgb(0x427080));
}

void Dashboard::connections(Canvas& canvas, Rect area, std::size_t offset)
{
    canvas.panel(area);
    canvas.heading(area, "NETWORK CONNECTIONS", "[N] Refresh");
    const auto sample = activity();
    const float x = area.x + 17;
    const auto column = [&](float fraction) { return x + area.w * fraction; };
    const float cw = area.w * .30F;
    canvas.text(x, area.y + 42, "PROTO", foreground, 13);
    canvas.text(column(.14F), area.y + 42, "LOCAL ADDRESS", foreground, 13);
    canvas.text(column(.45F), area.y + 42, "REMOTE ADDRESS", foreground, 13);
    canvas.text(column(.75F), area.y + 42, "STATE", foreground, 13);
    canvas.line(area.x + 10, area.y + 62, area.x + area.w - 10, area.y + 62, border);
    if (!sample || !sample->connections_available || sample->connections.empty()) {
        const char* message = !sample ? "Sampling..." : !sample->connections_available ? "Socket tables unavailable"
                                                                                      : "No visible sockets";
        canvas.text(x, area.y + 70, message, muted, 14);
        return;
    }
    const auto maximum = static_cast<std::size_t>(std::max(1.0F, (area.h - 68) / 21));
    for (std::size_t i = offset; i < sample->connections.size() && i - offset < maximum; ++i) {
        const auto& row = sample->connections[i];
        const float y = area.y + 68 + static_cast<float>(i - offset) * 21;
        canvas.text(x, y, row.protocol, foreground, 13);
        canvas.text(column(.14F), y, row.local, foreground, 13, cw);
        canvas.text(column(.45F), y, row.peer, foreground, 13, cw);
        canvas.text(column(.75F), y, row.state, row.state == "ESTABLISHED" ? rgb(0x2bff86) : cyan,
                    13, area.w * .21F);
    }
}

}  // namespace blacksite::ui::workstation
