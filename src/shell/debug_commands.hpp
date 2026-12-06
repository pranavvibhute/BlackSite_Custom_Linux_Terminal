#pragma once

#include <iosfwd>
#include <span>
#include <string>

namespace blacksite::shell {

int run_debug_command(std::span<const std::string> args, std::ostream& output, std::ostream& errors);

}  // namespace blacksite::shell
