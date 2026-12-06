#pragma once

#include <iosfwd>
#include <span>
#include <string>
#include <string_view>

namespace blacksite::shell {

bool is_forensics_command(std::string_view command);
int run_forensics_command(std::span<const std::string> args, std::ostream& output, std::ostream& errors);

}  // namespace blacksite::shell
