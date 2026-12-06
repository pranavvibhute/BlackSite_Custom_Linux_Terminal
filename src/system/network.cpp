#include "blacksite/system/network.hpp"
#include "blacksite/core/unique_fd.hpp"

#include <algorithm>
#include <array>
#include <arpa/inet.h>
#include <bit>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <fstream>
#include <iomanip>
#include <ifaddrs.h>
#include <memory>
#include <net/if.h>
#include <netdb.h>
#include <netpacket/packet.h>
#include <sstream>
#include <poll.h>

namespace blacksite::system {
namespace {

std::string endpoint(std::string_view field, bool ipv6)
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
    if (parsed.ec != std::errc{} || parsed.ptr != end || port > 65535) {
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
    return parsed.ec == std::errc{} && parsed.ptr == code.data() + code.size() && value < names.size() ? names[value] : "?";
}

std::string numeric_address(const sockaddr* address)
{
    if (!address) {
        return {};
    }
    const auto length = address->sa_family == AF_INET ? sizeof(sockaddr_in)
        : address->sa_family == AF_INET6 ? sizeof(sockaddr_in6) : 0;
    std::array<char, NI_MAXHOST> result{};
    return length != 0 && ::getnameinfo(address, static_cast<socklen_t>(length), result.data(), result.size(),
                                         nullptr, 0, NI_NUMERICHOST) == 0
        ? result.data() : std::string{};
}

std::string hardware_address(const sockaddr_ll& packet)
{
    const auto count = std::min<std::size_t>(packet.sll_halen, sizeof(packet.sll_addr));
    if (count == 0 || std::all_of(packet.sll_addr, packet.sll_addr + count, [](auto byte) { return byte == 0; })) {
        return {};
    }
    std::ostringstream output;
    output << std::hex << std::setfill('0');
    for (std::size_t index = 0; index < count; ++index) {
        if (index > 0) { output << ':'; }
        output << std::setw(2) << static_cast<unsigned>(packet.sll_addr[index]);
    }
    return output.str();
}

unsigned prefix_length(const sockaddr& mask)
{
    if (mask.sa_family == AF_INET) {
        return static_cast<unsigned>(std::popcount(reinterpret_cast<const sockaddr_in&>(mask).sin_addr.s_addr));
    }
    unsigned bits = 0;
    for (const auto byte : reinterpret_cast<const sockaddr_in6&>(mask).sin6_addr.s6_addr) {
        bits += static_cast<unsigned>(std::popcount(byte));
    }
    return bits;
}

}  // namespace

std::expected<std::vector<Interface>, std::error_code> network_interfaces()
{
    ifaddrs* raw{};
    if (::getifaddrs(&raw) < 0) {
        return std::unexpected(std::error_code{errno, std::generic_category()});
    }
    const std::unique_ptr<ifaddrs, decltype(&freeifaddrs)> entries{raw, &freeifaddrs};
    std::map<std::string, Interface> known;
    for (auto entry = entries.get(); entry; entry = entry->ifa_next) {
        if (!entry->ifa_name) { continue; }
        auto& device = known[entry->ifa_name];
        if (device.name.empty()) {
            device.name = entry->ifa_name;
            device.index = ::if_nametoindex(entry->ifa_name);
        }
        device.flags |= entry->ifa_flags;
        if (!entry->ifa_addr) { continue; }
        if (entry->ifa_addr->sa_family == AF_PACKET) {
            device.hardware_address = hardware_address(reinterpret_cast<const sockaddr_ll&>(*entry->ifa_addr));
        } else if (auto address = numeric_address(entry->ifa_addr); !address.empty()) {
            if (entry->ifa_netmask && entry->ifa_netmask->sa_family == entry->ifa_addr->sa_family) {
                address += '/' + std::to_string(prefix_length(*entry->ifa_netmask));
            }
            device.addresses.push_back(std::move(address));
        }
    }
    std::vector<Interface> result;
    result.reserve(known.size());
    for (auto& [name, device] : known) {
        result.push_back(std::move(device));
    }
    return result;
}

std::expected<std::vector<std::string>, std::string> resolve_hostname(std::string_view hostname)
{
    if (hostname.empty() || hostname.contains('\0')) {
        return std::unexpected("expected a hostname");
    }
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* raw{};
    const auto status = ::getaddrinfo(std::string{hostname}.c_str(), nullptr, &hints, &raw);
    if (status != 0) {
        return std::unexpected(std::string{::gai_strerror(status)});
    }
    const std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> entries{raw, &freeaddrinfo};
    std::vector<std::string> addresses;
    for (auto entry = entries.get(); entry; entry = entry->ai_next) {
        auto address = numeric_address(entry->ai_addr);
        if (!address.empty() && std::ranges::find(addresses, address) == addresses.end()) {
            addresses.push_back(std::move(address));
        }
    }
    if (addresses.empty()) {
        return std::unexpected("no IPv4 or IPv6 address returned");
    }
    return addresses;
}

void parse_connections(std::istream& input, std::string_view protocol, bool ipv6,
                       ConnectionTable& table, std::size_t limit)
{
    std::string line;
    std::getline(input, line);
    while (std::getline(input, line)) {
        std::istringstream row{line};
        std::string slot, local, peer, status, queues, timers, retries, timeout;
        unsigned uid{};
        std::uint64_t inode{};
        if (!(row >> slot >> local >> peer >> status >> queues >> timers >> retries >> uid >> timeout >> inode)) {
            continue;
        }
        auto local_address = endpoint(local, ipv6), remote_address = endpoint(peer, ipv6);
        if (local_address == "?" || remote_address == "?") { continue; }
        if (table.rows.size() >= limit) {
            table.truncated = true;
            break;
        }
        table.rows.push_back({std::string{protocol}, std::move(local_address), std::move(remote_address),
                              state(status, protocol == "UDP"), uid, inode});
    }
}

ConnectionTable network_connections(std::size_t limit)
{
    ConnectionTable result;
    for (const std::string_view table : {"tcp", "tcp6", "udp", "udp6"}) {
        std::ifstream input{"/proc/net/" + std::string{table}};
        if (!input) { continue; }
        ++result.readable_tables;
        parse_connections(input, table.starts_with("tcp") ? "TCP" : "UDP", table.ends_with('6'), result, limit);
    }
    return result;
}

std::map<std::uint64_t, std::vector<int>> socket_owners(const ConnectionTable& table)
{
    std::map<std::uint64_t, std::vector<int>> owners;
    for (const auto& row : table.rows) {
        if (row.inode != 0) { owners.try_emplace(row.inode); }
    }
    if (owners.empty()) { return owners; }
    std::error_code error;
    for (std::filesystem::directory_iterator proc{"/proc", error}, end; !error && proc != end; proc.increment(error)) {
        const auto name = proc->path().filename().string();
        int pid{};
        const auto parsed = std::from_chars(name.data(), name.data() + name.size(), pid);
        if (parsed.ec != std::errc{} || parsed.ptr != name.data() + name.size() || pid <= 0) { continue; }
        std::error_code unavailable;
        for (std::filesystem::directory_iterator fd{proc->path() / "fd", unavailable};
             !unavailable && fd != end; fd.increment(unavailable)) {
            std::error_code unreadable;
            const auto link = std::filesystem::read_symlink(fd->path(), unreadable).string();
            if (unreadable || !link.starts_with("socket:[") || !link.ends_with(']')) { continue; }
            std::uint64_t inode{};
            const auto last = link.data() + link.size() - 1;
            const auto number = std::from_chars(link.data() + 8, last, inode);
            if (number.ec != std::errc{} || number.ptr != last) { continue; }
            const auto owner = owners.find(inode);
            if (owner != owners.end() && (owner->second.empty() || owner->second.back() != pid)) {
                owner->second.push_back(pid);
            }
        }
    }
    return owners;
}

std::expected<std::string, std::string> connect_tcp(std::string_view host, unsigned port)
{
    if (host.empty() || host.contains('\0') || port == 0 || port > 65535) {
        return std::unexpected("expected a host and port 1-65535");
    }
    addrinfo hints{};
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_NUMERICSERV;
    addrinfo* raw{};
    const auto result = ::getaddrinfo(std::string{host}.c_str(), std::to_string(port).c_str(), &hints, &raw);
    if (result != 0) { return std::unexpected(std::string{::gai_strerror(result)}); }
    const std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> entries{raw, &freeaddrinfo};
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds{2};
    int error = EADDRNOTAVAIL;
    for (auto target = entries.get(); target; target = target->ai_next) {
        const core::UniqueFd socket{::socket(target->ai_family, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK,
                                             target->ai_protocol)};
        if (!socket) { error = errno; continue; }
        if (::connect(socket.get(), target->ai_addr, target->ai_addrlen) == 0) {
            return numeric_address(target->ai_addr);
        }
        error = errno;
        if (error != EINPROGRESS && error != EINTR) { continue; }
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(end - std::chrono::steady_clock::now());
        if (remaining.count() <= 0) { error = ETIMEDOUT; break; }
        pollfd pending{socket.get(), POLLOUT, 0};
        const int ready = ::poll(&pending, 1, static_cast<int>(remaining.count()));
        if (ready <= 0) { error = ready == 0 ? ETIMEDOUT : errno; continue; }
        socklen_t length = sizeof(error);
        if (::getsockopt(socket.get(), SOL_SOCKET, SO_ERROR, &error, &length) < 0) { error = errno; }
        if (error == 0) { return numeric_address(target->ai_addr); }
    }
    return std::unexpected(std::generic_category().message(error));
}

}  // namespace blacksite::system
