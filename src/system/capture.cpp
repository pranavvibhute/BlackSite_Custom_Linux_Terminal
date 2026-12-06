#include "blacksite/system/capture.hpp"

#include <algorithm>
#include <array>
#include <arpa/inet.h>
#include <chrono>
#include <cerrno>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <memory>
#include <net/if.h>
#include <ostream>
#include <pcap/pcap.h>
#include <poll.h>
#include <span>
#include <thread>

namespace blacksite::system {
namespace {

using Bytes = std::span<const std::uint8_t>;

struct Packet {
    std::string protocol{"UNKNOWN"};
    std::string source{"-"};
    std::string destination{"-"};
    std::string detail;
};

unsigned number(Bytes bytes, std::size_t offset)
{
    return (static_cast<unsigned>(bytes[offset]) << 8) | bytes[offset + 1];
}

std::string ip(int family, const std::uint8_t* bytes)
{
    std::array<char, INET6_ADDRSTRLEN> text{};
    return ::inet_ntop(family, bytes, text.data(), text.size()) ? text.data() : "?";
}

std::string endpoint(const std::string& address, unsigned port)
{
    return (address.contains(':') ? '[' + address + ']' : address) + ':' + std::to_string(port);
}

std::string dns(Bytes bytes)
{
    if (bytes.size() < 12) { return "DNS truncated"; }
    const auto flags = number(bytes, 2);
    const auto questions = number(bytes, 4);
    std::string result = (flags & 0x8000U) != 0 ? "DNS response" : "DNS query";
    result += " id=" + std::to_string(number(bytes, 0));
    if ((flags & 0x8000U) != 0) {
        result += " rcode=" + std::to_string(flags & 15U)
            + " answers=" + std::to_string(number(bytes, 6));
    }
    if (questions == 0) { return result; }

    // Follow question-name compression pointers with a fixed hop and output bound.
    std::size_t cursor = 12;
    std::size_t question_type = 0;
    std::string name;
    for (unsigned steps = 0; cursor < bytes.size() && steps < 128; ++steps) {
        const auto length = bytes[cursor++];
        if (length == 0) {
            if (question_type == 0) { question_type = cursor; }
            if (question_type <= bytes.size() && bytes.size() - question_type >= 4) {
                result += " name=" + (name.empty() ? "." : name)
                    + " type=" + std::to_string(number(bytes, question_type));
            }
            break;
        }
        if ((length & 0xc0U) == 0xc0U) {
            if (cursor >= bytes.size()) { break; }
            if (question_type == 0) { question_type = cursor + 1; }
            cursor = (static_cast<std::size_t>(length & 0x3fU) << 8) | bytes[cursor];
            continue;
        }
        if (length > 63 || length > bytes.size() - cursor || name.size() + length + 1 > 254) { break; }
        if (!name.empty()) { name += '.'; }
        for (const auto character : bytes.subspan(cursor, length)) {
            name += character >= 33 && character <= 126 ? static_cast<char>(character) : '?';
        }
        cursor += length;
    }
    return result;
}

void transport(Packet& packet, unsigned protocol, Bytes bytes)
{
    if (protocol == 6 || protocol == 17) {
        const bool tcp = protocol == 6;
        packet.protocol += tcp ? "/TCP" : "/UDP";
        if (bytes.size() < (tcp ? 20U : 8U)) { packet.detail = "truncated transport header"; return; }
        const auto source = number(bytes, 0), destination = number(bytes, 2);
        packet.source = endpoint(packet.source, source);
        packet.destination = endpoint(packet.destination, destination);
        const auto header = tcp ? static_cast<unsigned>(bytes[12] >> 4) * 4 : 8U;
        if (header > bytes.size() || (tcp && header < 20)) { packet.detail = "invalid transport header"; return; }
        if (tcp) {
            constexpr std::array labels{"FIN", "SYN", "RST", "PSH", "ACK", "URG", "ECE", "CWR"};
            for (std::size_t i = 0; i < labels.size(); ++i) {
                if ((bytes[13] & (1U << i)) != 0) {
                    if (!packet.detail.empty()) { packet.detail += ','; }
                    packet.detail += labels[i];
                }
            }
        } else {
            const auto length = number(bytes, 4);
            if (length < 8) { packet.detail = "invalid UDP length"; return; }
            bytes = bytes.first(std::min<std::size_t>(bytes.size(), length));
        }
        if (source == 53 || destination == 53) {
            auto payload = bytes.subspan(header);
            if (tcp) {
                if (payload.size() < 2 || number(payload, 0) > payload.size() - 2) { return; }
                payload = payload.subspan(2, number(payload, 0));
            }
            if (!packet.detail.empty()) { packet.detail += ' '; }
            packet.detail += dns(payload);
        }
    } else if (protocol == 1 || protocol == 58) {
        packet.protocol += protocol == 1 ? "/ICMP" : "/ICMPv6";
        packet.detail = bytes.size() >= 2 ? "type=" + std::to_string(bytes[0]) + " code=" + std::to_string(bytes[1])
                                         : "truncated ICMP header";
    } else {
        packet.detail = "IP protocol=" + std::to_string(protocol);
    }
}

Packet decode(int link, Bytes bytes)
{
    Packet packet;
    unsigned type{};
    std::size_t offset{};
    if (link == DLT_EN10MB) {
        if (bytes.size() < 14) { packet.detail = "truncated Ethernet header"; return packet; }
        type = number(bytes, 12);
        offset = 14;
        for (unsigned tags = 0; tags < 4 && (type == 0x8100 || type == 0x88a8); ++tags) {
            if (bytes.size() - offset < 4) { packet.detail = "truncated VLAN header"; return packet; }
            type = number(bytes, offset + 2);
            offset += 4;
        }
    } else if (link == DLT_LINUX_SLL || link == DLT_LINUX_SLL2) {
        offset = link == DLT_LINUX_SLL ? 16 : 20;
        if (bytes.size() < offset) { packet.detail = "truncated cooked header"; return packet; }
        type = number(bytes, link == DLT_LINUX_SLL ? 14 : 0);
    } else if (link == DLT_RAW || link == DLT_NULL || link == DLT_LOOP || link == DLT_IPV4 || link == DLT_IPV6) {
        offset = link == DLT_NULL || link == DLT_LOOP ? 4 : 0;
        if (bytes.size() <= offset) { packet.detail = "truncated IP header"; return packet; }
        const auto version = bytes[offset] >> 4;
        type = version == 4 ? 0x0800U : version == 6 ? 0x86ddU : 0U;
    } else {
        packet.detail = "unsupported link type " + std::to_string(link);
        return packet;
    }
    bytes = bytes.subspan(offset);
    if (type == 0x0800) {
        packet.protocol = "IPv4";
        if (bytes.size() < 20 || bytes[0] >> 4 != 4) { packet.detail = "invalid IPv4 header"; return packet; }
        const auto header = static_cast<unsigned>(bytes[0] & 0x0fU) * 4;
        const auto length = number(bytes, 2);
        if (header < 20 || header > bytes.size() || length < header) {
            packet.detail = "invalid IPv4 length";
            return packet;
        }
        packet.source = ip(AF_INET, bytes.data() + 12);
        packet.destination = ip(AF_INET, bytes.data() + 16);
        if ((number(bytes, 6) & 0x1fffU) != 0) { packet.detail = "non-initial fragment"; return packet; }
        transport(packet, bytes[9], bytes.first(std::min<std::size_t>(bytes.size(), length)).subspan(header));
    } else if (type == 0x86dd) {
        packet.protocol = "IPv6";
        if (bytes.size() < 40 || bytes[0] >> 4 != 6) { packet.detail = "invalid IPv6 header"; return packet; }
        packet.source = ip(AF_INET6, bytes.data() + 8);
        packet.destination = ip(AF_INET6, bytes.data() + 24);
        unsigned protocol = bytes[6];
        const auto size = number(bytes, 4);
        bytes = bytes.subspan(40, std::min<std::size_t>(bytes.size() - 40, size));
        for (unsigned headers = 0; protocol == 0 || protocol == 43 || protocol == 44 || protocol == 51
                                  || protocol == 60; ++headers) {
            if (headers == 8 || bytes.size() < 2) { packet.detail = "invalid IPv6 extension chain"; return packet; }
            const auto length = protocol == 44 ? 8U : protocol == 51 ? (bytes[1] + 2U) * 4
                                                                    : (bytes[1] + 1U) * 8;
            if (length > bytes.size()) { packet.detail = "truncated IPv6 extension"; return packet; }
            if (protocol == 44 && (number(bytes, 2) & 0xfff8U) != 0) {
                packet.detail = "non-initial fragment";
                return packet;
            }
            protocol = bytes[0];
            bytes = bytes.subspan(length);
        }
        transport(packet, protocol, bytes);
    } else if (type == 0x0806) {
        packet.protocol = "ARP";
        if (bytes.size() >= 28 && number(bytes, 2) == 0x0800 && bytes[4] == 6 && bytes[5] == 4) {
            packet.source = ip(AF_INET, bytes.data() + 14);
            packet.destination = ip(AF_INET, bytes.data() + 24);
            packet.detail = "operation=" + std::to_string(number(bytes, 6));
        }
    } else {
        packet.detail = "EtherType=" + std::to_string(type);
    }
    return packet;
}

using Pcap = std::unique_ptr<pcap_t, decltype(&pcap_close)>;
using Clock = std::chrono::steady_clock;

std::expected<Pcap, std::string> open(const CaptureRequest& request)
{
    std::array<char, PCAP_ERRBUF_SIZE> error{};
    const std::string source{request.source};
    if (!request.live) {
        std::error_code file_error;
        if (!std::filesystem::is_regular_file(source, file_error)) {
            return std::unexpected("expected a regular capture file");
        }
        Pcap file{pcap_open_offline(source.c_str(), error.data()), &pcap_close};
        if (!file) { return std::unexpected(std::string{error.data()}); }
        return file;
    }
    if (::if_nametoindex(source.c_str()) == 0) {
        return std::unexpected("expected a local interface name");
    }
    Pcap device{pcap_create(source.c_str(), error.data()), &pcap_close};
    if (!device) { return std::unexpected(std::string{error.data()}); }
    if (pcap_set_snaplen(device.get(), 512) != 0 || pcap_set_promisc(device.get(), 0) != 0
        || pcap_set_timeout(device.get(), 100) != 0) {
        return std::unexpected(std::string{pcap_geterr(device.get())});
    }
    const auto status = pcap_activate(device.get());
    if (status < 0) {
        const std::string detail = pcap_geterr(device.get());
        return std::unexpected(detail.empty() ? pcap_statustostr(status) : detail);
    }
    if (pcap_setnonblock(device.get(), 1, error.data()) < 0) {
        return std::unexpected(std::string{error.data()});
    }
    return device;
}

}  // namespace

std::expected<std::size_t, std::string> inspect_packets(const CaptureRequest& request, std::ostream& output)
{
    if (request.source.empty() || request.source.contains('\0') || request.filter.contains('\0')
        || request.maximum == 0 || request.maximum > 10000) {
        return std::unexpected("invalid capture request");
    }
    auto input = open(request);
    if (!input) { return std::unexpected(input.error()); }
    const auto device = input->get();
    if (!request.filter.empty()) {
        bpf_program filter{};
        if (pcap_compile(device, &filter, std::string{request.filter}.c_str(), 1, PCAP_NETMASK_UNKNOWN) < 0) {
            return std::unexpected(std::string{pcap_geterr(device)});
        }
        const auto status = pcap_setfilter(device, &filter);
        pcap_freecode(&filter);
        if (status < 0) { return std::unexpected(std::string{pcap_geterr(device)}); }
    }

    const auto link = pcap_datalink(device);
    const auto deadline = Clock::now() + std::chrono::seconds{5};
    const int descriptor = request.live ? pcap_get_selectable_fd(device) : -1;
    std::size_t count = 0;
    output << "NO PROTOCOL SOURCE DESTINATION BYTES DETAILS\n" << std::flush;
    while (output && count < request.maximum && (!request.live || Clock::now() < deadline)) {
        pcap_pkthdr* header{};
        const u_char* bytes{};
        const auto status = pcap_next_ex(device, &header, &bytes);
        if (status == PCAP_ERROR_BREAK) { break; }
        if (status < 0) { return std::unexpected(std::string{pcap_geterr(device)}); }
        if (status == 0) {
            if (descriptor >= 0) {
                pollfd pending{descriptor, POLLIN, 0};
                if (::poll(&pending, 1, 20) < 0 && errno != EINTR) {
                    return std::unexpected("could not poll capture device");
                }
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds{20});
            }
            continue;
        }
        const auto packet = decode(link, {bytes, header->caplen});
        output << ++count << ' ' << packet.protocol << ' ' << packet.source << ' ' << packet.destination
               << ' ' << header->caplen << '/' << header->len;
        if (!packet.detail.empty()) { output << ' ' << packet.detail; }
        output << '\n' << std::flush;
    }
    if (!output) { return std::unexpected("could not write packet summary"); }
    return count;
}

}  // namespace blacksite::system
