#include "session.hpp"

#include <cerrno>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <system_error>
#include <unistd.h>

namespace blacksite::extension {
namespace {
constexpr std::string_view header = "BLACKSITE-OUTPUT-1\n";
}

Recording::Recording(const char* path)
    : file_{::open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600)}
{
    if (!file_ || !append(header)) {
        throw std::system_error(errno, std::generic_category(), "session record");
    }
}

bool Recording::append(std::string_view bytes) const
{
    while (!bytes.empty()) {
        const auto size = ::write(file_.get(), bytes.data(), bytes.size());
        if (size < 0 && errno == EINTR) { continue; }
        if (size <= 0) { return false; }
        bytes.remove_prefix(static_cast<std::size_t>(size));
    }
    return true;
}

int replay(const char* path)
{
    std::ifstream file{path, std::ios::binary};
    std::string prefix(header.size(), '\0');
    if (!file.read(prefix.data(), static_cast<std::streamsize>(prefix.size())) || prefix != header) {
        std::cerr << "blacksite: invalid session recording\n";
        return 1;
    }
    // Replay as text, escaping control sequences and arbitrary non-ASCII bytes.
    constexpr std::string_view hex = "0123456789abcdef";
    char byte{};
    while (file.get(byte)) {
        const auto value = static_cast<unsigned char>(byte);
        if (value == '\n' || value == '\t' || (value >= 32 && value <= 126)) {
            std::cout.put(byte);
        } else {
            std::cout << "\\x" << hex[value >> 4] << hex[value & 15];
        }
    }
    std::cout.flush();
    return file.eof() && !file.bad() && std::cout ? 0 : 1;
}

}  // namespace blacksite::extension
