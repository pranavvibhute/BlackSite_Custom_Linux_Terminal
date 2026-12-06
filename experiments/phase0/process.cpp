#include "blacksite/core/unique_fd.hpp"

#include <array>
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

int main()
{
    int ends[2]{};
    if (::pipe2(ends, O_CLOEXEC) < 0) {
        std::perror("pipe2");
        return 1;
    }
    blacksite::core::UniqueFd reader{ends[0]};
    blacksite::core::UniqueFd writer{ends[1]};
    const pid_t child = ::fork();
    if (child < 0) {
        std::perror("fork");
        return 1;
    }
    if (child == 0) {
        reader.reset();
        constexpr char message[] = "hello from fork\n";
        ssize_t written;
        do {
            written = ::write(writer.get(), message, sizeof(message) - 1);
        } while (written < 0 && errno == EINTR);
        // This blocking write is smaller than PIPE_BUF.
        ::_exit(written == static_cast<ssize_t>(sizeof(message) - 1) ? 0 : 1);
    }

    writer.reset();  // The parent's write end must close before the reader can see EOF.
    std::array<char, 128> buffer{};
    bool output_failed = false;
    for (;;) {
        const ssize_t count = ::read(reader.get(), buffer.data(), buffer.size());
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            if (count < 0) {
                std::perror("read");
                output_failed = true;
            }
            break;
        }
        const auto size = static_cast<std::size_t>(count);
        if (std::fwrite(buffer.data(), 1, size, stdout) != size) {
            output_failed = true;
            break;
        }
    }
    reader.reset();
    int status{};
    while (::waitpid(child, &status, 0) < 0) {
        if (errno != EINTR) {
            std::perror("waitpid");
            return 1;
        }
    }
    return !output_failed && std::fflush(stdout) == 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : 1;
}
