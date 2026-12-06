#pragma once

#include <cstddef>
#include <expected>
#include <iosfwd>
#include <string>
#include <string_view>

namespace blacksite::system {

struct CaptureRequest {
    std::string_view source;
    std::size_t maximum;
    std::string_view filter;
    bool live;
};

std::expected<std::size_t, std::string> inspect_packets(const CaptureRequest& request, std::ostream& output);

}  // namespace blacksite::system
