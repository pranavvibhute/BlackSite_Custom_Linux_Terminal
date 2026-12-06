#include "blacksite/core/unique_fd.hpp"

#include <cerrno>
#include <unistd.h>
#include <utility>

namespace blacksite::core {

UniqueFd::~UniqueFd() noexcept { reset(); }

UniqueFd::UniqueFd(UniqueFd&& other) noexcept : fd_{other.release()} {}

UniqueFd& UniqueFd::operator=(UniqueFd&& other) noexcept
{
    if (this != &other) {
        reset(other.release());
    }
    return *this;
}

int UniqueFd::release() noexcept
{
    return std::exchange(fd_, -1);
}

void UniqueFd::reset(int fd) noexcept
{
    if (fd == fd_) {
        return;
    }
    const int previous = std::exchange(fd_, fd);
    if (previous >= 0) {
        const int saved = errno;
        // Linux may release the descriptor number even when close reports an error.
        ::close(previous);
        errno = saved;
    }
}

}  // namespace blacksite::core
