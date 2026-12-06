#include "network_commands.hpp"

#include "blacksite/system/network.hpp"
#include "blacksite/system/telemetry.hpp"
#ifdef BLACKSITE_HAS_PCAP
#include "blacksite/system/capture.hpp"
#endif

#include <algorithm>
#include <charconv>
#include <chrono>
#include <iomanip>
#include <optional>
#include <sstream>

#include <net/if.h>
#include <ostream>

namespace blacksite::shell {
namespace {

std::optional<unsigned> positive(std::string_view value, unsigned maximum)
{
    unsigned result{};
    const auto end = value.data() + value.size();
    const auto parsed = std::from_chars(value.data(), end, result);
    return parsed.ec == std::errc{} && parsed.ptr == end && result > 0 && result <= maximum
        ? std::optional{result} : std::nullopt;
}

int usage(std::ostream& errors)
{
    errors << "blacksite: usage: net interfaces | connections [--listen] [--owners] | dns HOST | connect HOST PORT\n"
           << "                      routes | discover [INTERFACE] | watch [COUNT [INTERVAL-MS]]\n"
           << "                      capture INTERFACE [COUNT [FILTER]] | read FILE [COUNT [FILTER]]\n";
    return 2;
}

int watch(std::span<const std::string> args, std::ostream& output, std::ostream& errors)
{
    const auto count = args.size() > 2 ? positive(args[2], 10000) : std::optional{1U};
    const auto interval = args.size() > 3 ? positive(args[3], 60000) : std::optional{1000U};
    if (args.size() > 4 || !count || !interval) { return usage(errors); }
    const auto delay = std::chrono::milliseconds{*interval};
    system::TelemetryCollector sampler{".", delay, 2};
    const auto timeout = delay + std::chrono::seconds{5};
    auto before = sampler.wait_next(std::nullopt, timeout);
    output << "SAMPLE INTERFACE RECEIVE_B/s SEND_B/s\n";
    for (unsigned index = 1; before && index <= *count; ++index) {
        auto after = sampler.wait_next(before->captured, timeout);
        if (!after) { before.reset(); break; }
        const auto elapsed = std::chrono::duration<double>(after->captured - before->captured).count();
        if (after->network.empty()) {
            output << index << " N/A N/A N/A\n";
        }
        for (const auto& [interface, counters] : after->network) {
            const auto previous = before->network.find(interface);
            const auto rate = previous == before->network.end() ? std::nullopt
                : system::transfer_rate(previous->second, counters, elapsed);
            output << index << ' ' << interface << ' ';
            if (rate) { output << std::fixed << std::setprecision(1) << rate->read << ' ' << rate->written; }
            else { output << "N/A N/A"; }
            output << '\n';
        }
        output.flush();
        if (!output) { return 1; }
        before = std::move(after);
    }
    if (!before) { errors << "blacksite: net watch: sample timed out\n"; return 1; }
    return 0;
}

}  // namespace

int run_network_command(std::span<const std::string> args, std::ostream& output, std::ostream& errors)
{
    if (args.size() == 2 && args[1] == "interfaces") {
        const auto devices = system::network_interfaces();
        if (!devices) {
            errors << "blacksite: net interfaces: " << devices.error().message() << '\n';
            return 1;
        }
        for (const auto& device : *devices) {
            output << device.index << ": " << device.name << ' ' << ((device.flags & IFF_UP) ? "UP" : "DOWN");
            if (device.flags & IFF_LOOPBACK) { output << " LOOPBACK"; }
            if (device.flags & IFF_RUNNING) { output << " RUNNING"; }
            output << '\n';
            if (!device.hardware_address.empty()) { output << "  MAC " << device.hardware_address << '\n'; }
            for (const auto& address : device.addresses) { output << "  " << address << '\n'; }
        }
        return output ? 0 : 1;
    }
    if (args.size() >= 2 && args[1] == "connections") {
        bool owners = false, listening = false;
        for (const auto& option : args.subspan(2)) {
            if (option == "--owners") { owners = true; }
            else if (option == "--listen") { listening = true; }
            else { return usage(errors); }
        }
        auto table = system::network_connections();
        if (listening) {
            std::erase_if(table.rows, [](const auto& row) {
                return row.state != "LISTEN" && !(row.protocol == "UDP" && row.state == "UNCONNECTED");
            });
        }
        if (table.readable_tables == 0) {
            errors << "blacksite: net connections: kernel socket tables unavailable\n";
            return 1;
        }
        const auto processes = owners ? system::socket_owners(table) : decltype(system::socket_owners(table)){};
        output << "PROTO LOCAL REMOTE STATE UID INODE" << (owners ? " PIDS\n" : "\n");
        for (const auto& row : table.rows) {
            output << row.protocol << ' ' << row.local << ' ' << row.peer << ' ' << row.state << ' '
                   << row.uid << ' ' << row.inode;
            if (owners) {
                const auto found = processes.find(row.inode);
                if (found == processes.end() || found->second.empty()) {
                    output << " -";
                } else {
                    char delimiter = ' ';
                    for (const auto pid : found->second) { output << delimiter << pid; delimiter = ','; }
                }
            }
            output << '\n';
        }
        if (table.truncated) { errors << "blacksite: socket output limited to " << table.rows.size() << " rows\n"; }
        return output ? 0 : 1;
    }
    if (args.size() == 3 && args[1] == "dns") {
        const auto addresses = system::resolve_hostname(args[2]);
        if (!addresses) {
            errors << "blacksite: net dns: " << addresses.error() << '\n';
            return 1;
        }
        for (const auto& address : *addresses) { output << address << '\n'; }
        return output ? 0 : 1;
    }
    if (args.size() == 4 && args[1] == "connect") {
        const auto port = positive(args[3], 65535);
        if (!port) { return usage(errors); }
        const auto result = system::connect_tcp(args[2], *port);
        if (!result) { errors << "blacksite: net connect: " << result.error() << '\n'; return 1; }
        output << "Connected to " << *result << " port " << *port << " (TCP)\n";
        return output ? 0 : 1;
    }
    if (args.size() == 2 && args[1] == "routes") {
        const auto routes = system::network_routes();
        if (!routes) { errors << "blacksite: net routes: " << routes.error().message() << '\n'; return 1; }
        output << "DESTINATION GATEWAY INTERFACE TABLE METRIC\n";
        for (const auto& route : *routes) {
            output << route.destination << ' ' << (route.gateway.empty() ? "-" : route.gateway) << ' '
                   << (route.device.empty() ? "-" : route.device) << ' ' << route.table << ' ' << route.metric << '\n';
        }
        return output ? 0 : 1;
    }
    if (args.size() >= 2 && args.size() <= 3 && args[1] == "discover") {
        if (args.size() == 3 && ::if_nametoindex(args[2].c_str()) == 0) {
            errors << "blacksite: net discover: unknown local interface\n";
            return 1;
        }
        const auto neighbors = system::network_neighbors();
        if (!neighbors) { errors << "blacksite: net discover: " << neighbors.error().message() << '\n'; return 1; }
        output << "INTERFACE ADDRESS MAC STATE\n";
        for (const auto& item : *neighbors) {
            if (args.size() == 3 && item.device != args[2]) { continue; }
            output << item.device << ' ' << item.address << ' '
                   << (item.hardware_address.empty() ? "-" : item.hardware_address) << ' ' << item.state << '\n';
        }
        return output ? 0 : 1;
    }
    if (args.size() >= 2 && args[1] == "watch") {
        return watch(args, output, errors);
    }
    if (args.size() >= 3 && args.size() <= 5 && (args[1] == "capture" || args[1] == "read")) {
#ifdef BLACKSITE_HAS_PCAP
        const auto maximum = args.size() > 3 ? positive(args[3], 10000) : std::optional{20U};
        if (!maximum) { return usage(errors); }
        const bool live = args[1] == "capture";
        const system::CaptureRequest request{args[2], *maximum, args.size() == 5 ? std::string_view{args[4]} : "", live};
        const auto result = system::inspect_packets(request, output);
        if (!result) { errors << "blacksite: net " << args[1] << ": " << result.error() << '\n'; return 1; }
        if (*result == 0) { output << "No matching packets\n"; }
        return output ? 0 : 1;
#else
        errors << "blacksite: packet capture is unavailable in this build (libpcap)\n";
        return 1;
#endif
    }
    return usage(errors);
}

}  // namespace blacksite::shell
