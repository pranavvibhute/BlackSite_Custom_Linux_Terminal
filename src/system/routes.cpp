#include "blacksite/system/network.hpp"
#include "blacksite/core/unique_fd.hpp"

#include <algorithm>
#include <array>
#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <iomanip>
#include <linux/neighbour.h>
#include <linux/rtnetlink.h>
#include <net/if.h>
#include <span>
#include <sstream>
#include <unistd.h>

namespace blacksite::system {
namespace {

using Bytes = std::span<const std::byte>;

std::unexpected<std::error_code> failure(int value)
{
    return std::unexpected(std::error_code{value, std::generic_category()});
}

template<class T>
T decode(Bytes bytes)
{
    T value{};
    if (bytes.size() >= sizeof(T)) { std::memcpy(&value, bytes.data(), sizeof(T)); }
    return value;
}

template<class T, class Consumer>
std::error_code dump(unsigned short request, unsigned short reply, T header, Consumer consume)
{
    const core::UniqueFd socket{::socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE)};
    if (!socket) { return {errno, std::generic_category()}; }
    sockaddr_nl kernel{};
    kernel.nl_family = AF_NETLINK;
    if (::connect(socket.get(), reinterpret_cast<const sockaddr*>(&kernel), sizeof(kernel)) < 0) {
        return {errno, std::generic_category()};
    }
    const timeval timeout{3, 0};
    if (::setsockopt(socket.get(), SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) < 0) {
        return {errno, std::generic_category()};
    }
    struct Request { nlmsghdr message; T body; };
    const Request packet{{static_cast<unsigned>(NLMSG_LENGTH(sizeof(T))), request,
        NLM_F_REQUEST | NLM_F_DUMP, 1, 0}, header};
    if (::send(socket.get(), &packet, packet.message.nlmsg_len, 0) < 0) {
        return {errno, std::generic_category()};
    }
    std::array<std::byte, 65536> buffer{};
    for (;;) {
        const auto received = ::recv(socket.get(), buffer.data(), buffer.size(), MSG_TRUNC);
        if (received < 0 && errno == EINTR) { continue; }
        if (received < 0) { return {errno, std::generic_category()}; }
        if (received == 0 || static_cast<std::size_t>(received) > buffer.size()) {
            return std::make_error_code(std::errc::message_size);
        }
        auto remaining = Bytes{buffer}.first(static_cast<std::size_t>(received));
        while (remaining.size() >= sizeof(nlmsghdr)) {
            const auto msg = decode<nlmsghdr>(remaining);
            if (msg.nlmsg_len < NLMSG_HDRLEN || msg.nlmsg_len > remaining.size()) {
                return std::make_error_code(std::errc::protocol_error);
            }
            const auto payload = remaining.subspan(NLMSG_HDRLEN, msg.nlmsg_len - NLMSG_HDRLEN);
            if ((msg.nlmsg_flags & NLM_F_DUMP_INTR) != 0) {
                return std::make_error_code(std::errc::resource_unavailable_try_again);
            }
            if (msg.nlmsg_type == NLMSG_DONE) {
                const auto status = decode<int>(payload);
                return status < 0 ? std::error_code{-status, std::generic_category()} : std::error_code{};
            }
            if (msg.nlmsg_type == NLMSG_ERROR) {
                if (payload.size() < sizeof(nlmsgerr)) {
                    return std::make_error_code(std::errc::protocol_error);
                }
                const auto error = decode<nlmsgerr>(payload).error;
                if (error != 0) { return {-error, std::generic_category()}; }
            } else if (msg.nlmsg_type == reply && payload.size() >= NLMSG_ALIGN(sizeof(T))) {
                consume(decode<T>(payload), payload.subspan(NLMSG_ALIGN(sizeof(T))));
            }
            remaining = remaining.subspan(std::min<std::size_t>(remaining.size(), NLMSG_ALIGN(msg.nlmsg_len)));
        }
    }
}

template<class Consumer>
void attributes(Bytes rest, Consumer consume)
{
    while (rest.size() >= sizeof(rtattr)) {
        const auto attribute = decode<rtattr>(rest);
        if (attribute.rta_len < sizeof(rtattr) || attribute.rta_len > rest.size()) { break; }
        consume(attribute.rta_type, rest.subspan(sizeof(rtattr), attribute.rta_len - sizeof(rtattr)));
        rest = rest.subspan(std::min<std::size_t>(rest.size(), RTA_ALIGN(attribute.rta_len)));
    }
}

std::string ip(int family, Bytes bytes)
{
    const auto length = family == AF_INET ? 4U : family == AF_INET6 ? 16U : 0U;
    std::array<char, INET6_ADDRSTRLEN> address{};
    return length != 0 && bytes.size() == length && ::inet_ntop(family, bytes.data(), address.data(), address.size())
        ? address.data() : std::string{};
}

std::string device_name(unsigned index)
{
    std::array<char, IF_NAMESIZE> name{};
    if (index == 0) { return {}; }
    return ::if_indextoname(index, name.data()) ? name.data() : std::to_string(index);
}

std::string mac(Bytes bytes)
{
    if (bytes.size() > 32) { return {}; }
    std::ostringstream output;
    output << std::hex << std::setfill('0');
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        if (i != 0) { output << ':'; }
        output << std::setw(2) << std::to_integer<unsigned>(bytes[i]);
    }
    return output.str();
}

std::string neighbor_state(unsigned state)
{
    switch (state) {
    case NUD_INCOMPLETE: return "INCOMPLETE";
    case NUD_REACHABLE: return "REACHABLE";
    case NUD_STALE: return "STALE";
    case NUD_DELAY: return "DELAY";
    case NUD_PROBE: return "PROBE";
    case NUD_FAILED: return "FAILED";
    case NUD_NOARP: return "NOARP";
    case NUD_PERMANENT: return "PERMANENT";
    default: return "UNKNOWN";
    }
}

}  // namespace

std::expected<std::vector<Neighbor>, std::error_code> network_neighbors()
{
    std::vector<Neighbor> result;
    ndmsg header{};
    header.ndm_family = AF_UNSPEC;
    const auto error = dump(RTM_GETNEIGH, RTM_NEWNEIGH, header, [&](ndmsg info, Bytes fields) {
        if ((info.ndm_family != AF_INET && info.ndm_family != AF_INET6) || info.ndm_ifindex <= 0) { return; }
        Neighbor row{device_name(static_cast<unsigned>(info.ndm_ifindex)), {}, {}, neighbor_state(info.ndm_state)};
        attributes(fields, [&](unsigned type, Bytes bytes) {
            if (type == NDA_DST) { row.address = ip(info.ndm_family, bytes); }
            if (type == NDA_LLADDR) { row.hardware_address = mac(bytes); }
        });
        if (!row.address.empty()) { result.push_back(std::move(row)); }
    });
    if (error) { return failure(error.value()); }
    return result;
}

std::expected<std::vector<Route>, std::error_code> network_routes()
{
    std::vector<Route> result;
    rtmsg header{};
    header.rtm_family = AF_UNSPEC;
    const auto error = dump(RTM_GETROUTE, RTM_NEWROUTE, header, [&](rtmsg info, Bytes fields) {
        if (info.rtm_family != AF_INET && info.rtm_family != AF_INET6) { return; }
        Route route{};
        route.table = info.rtm_table;
        route.destination = info.rtm_family == AF_INET ? "0.0.0.0" : "::";
        attributes(fields, [&](unsigned type, Bytes bytes) {
            switch (type) {
            case RTA_DST: route.destination = ip(info.rtm_family, bytes); break;
            case RTA_GATEWAY: route.gateway = ip(info.rtm_family, bytes); break;
            case RTA_OIF: route.device = device_name(decode<unsigned>(bytes)); break;
            case RTA_PRIORITY: route.metric = decode<unsigned>(bytes); break;
            case RTA_TABLE: route.table = decode<unsigned>(bytes); break;
            default: break;
            }
        });
        if (!route.destination.empty()) {
            route.destination += '/' + std::to_string(info.rtm_dst_len);
            result.push_back(std::move(route));
        }
    });
    if (error) { return failure(error.value()); }
    return result;
}

}  // namespace blacksite::system
