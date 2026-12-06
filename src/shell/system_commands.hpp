#pragma once

#include "execution.hpp"

namespace blacksite::shell {

std::optional<BuiltinResult> run_system_command(const Command& command, std::ostream& output, std::ostream& errors);

}  // namespace blacksite::shell
