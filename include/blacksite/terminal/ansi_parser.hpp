#pragma once

#include <string_view>
#include <vector>

namespace blacksite::terminal {

// Small teaching parser for ASCII and a subset of CSI. Production uses libvterm.
class AnsiParser {
public:
    enum class Event { text, carriage_return, line_feed, cursor_position, erase_display, rendition };
    struct Token {
        Event event;
        char character{};
        std::vector<int> parameters{};
    };

    std::vector<Token> push(std::string_view bytes);

private:
    enum class State { text, escape, csi, discard_csi };
    State state_{State::text};
    std::vector<int> parameters_;
    int current_{};
};

}  // namespace blacksite::terminal
