#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <expected>
#include <istream>
#include <map>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace blacksite::system {

struct Interface {
    std::string name;
    unsigned index{};
    unsigned flags{};
    std::string hardware_address;
    std::vector<std::string> addresses;
};

struct Connection {
    std::string protocol, local, peer, state;
    unsigned uid{};
    std::uint64_t inode{};
};

struct ConnectionTable {
    std::vector<Connection> rows;
    unsigned readable_tables{};
    bool truncated{};
};

struct Neighbor {
    std::string device, address, hardware_address, state;
};

struct Route {
    std::string destination, gateway, device;
    unsigned table{}, metric{};
};

std::expected<std::vector<Neighbor>, std::error_code> network_neighbors();
std::expected<std::vector<Route>, std::error_code> network_routes();
std::map<std::uint64_t, std::vector<int>> socket_owners(const ConnectionTable& table);
std::expected<std::string, std::string> connect_tcp(std::string_view host, unsigned port);

std::expected<std::vector<Interface>, std::error_code> network_interfaces();
std::expected<std::vector<std::string>, std::string> resolve_hostname(std::string_view hostname);
void parse_connections(std::istream& input, std::string_view protocol, bool ipv6,
                       ConnectionTable& table, std::size_t limit);
ConnectionTable network_connections(std::size_t limit = 2000);

}  // namespace blacksite::system
