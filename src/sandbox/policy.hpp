#pragma once

#include "blacksite/sandbox/sandbox.hpp"

#include <expected>
#include <string_view>

namespace blacksite::sandbox {

std::string system_error(std::string_view operation, int error);
std::expected<void, std::string> create_namespaces(bool mount_proc);
std::expected<void, std::string> mount_private_proc();
std::expected<void, std::string> enforce(const Policy& policy);
int landlock_version();
bool seccomp_available();

}  // namespace blacksite::sandbox
