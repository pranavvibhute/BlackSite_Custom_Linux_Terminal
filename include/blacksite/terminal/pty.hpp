#pragma once

#include "blacksite/core/unique_fd.hpp"

#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <sys/types.h>

namespace blacksite::terminal {

struct Size {
    int rows{24};
    int columns{80};

    [[nodiscard]] bool valid() const noexcept
    {
        return rows > 0 && rows <= 1024 && columns > 0 && columns <= 1024;
    }
};

class PtySession {
public:
    static std::expected<PtySession, std::error_code> launch(
        std::span<const std::string> arguments, Size size, std::string_view term = "xterm-256color");

    PtySession(PtySession&& other) noexcept;
    PtySession& operator=(PtySession&&) = delete;
    ~PtySession();

    [[nodiscard]] int descriptor() const noexcept { return master_.get(); }
    std::error_code resize(Size size) const;
    std::expected<std::size_t, std::error_code> read(std::span<char> buffer) const;
    std::expected<std::size_t, std::error_code> write(std::string_view bytes) const;
    std::expected<std::optional<int>, std::error_code> status(bool wait = false);

private:
    PtySession(core::UniqueFd master, pid_t process) noexcept;
    core::UniqueFd master_;
    pid_t process_;
    std::optional<int> status_;
};

}  // namespace blacksite::terminal
