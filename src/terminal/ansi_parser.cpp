#include "blacksite/terminal/ansi_parser.hpp"

namespace blacksite::terminal {

std::vector<AnsiParser::Token> AnsiParser::push(std::string_view bytes)
{
    std::vector<Token> tokens;
    for (const auto byte : bytes) {
        if (byte == '\x1b') {
            state_ = State::escape;
            continue;
        }
        switch (state_) {
        case State::text:
            if (byte == '\r') {
                tokens.push_back({Event::carriage_return});
            } else if (byte == '\n') {
                tokens.push_back({Event::line_feed});
            } else if (byte >= ' ' && byte <= '~') {
                tokens.push_back({Event::text, byte});
            }
            break;
        case State::escape:
            state_ = byte == '[' ? State::csi : State::text;
            parameters_.clear();
            current_ = 0;
            break;
        case State::csi:
            if (byte >= '0' && byte <= '9') {
                if (current_ > 999 || parameters_.size() >= 16) {
                    state_ = State::discard_csi;
                } else {
                    current_ = current_ * 10 + (byte - '0');
                }
            } else if (byte == ';' && parameters_.size() < 16) {
                parameters_.push_back(current_);
                current_ = 0;
            } else if (byte >= '@' && byte <= '~') {
                if (byte == 'H' || byte == 'f' || byte == 'J' || byte == 'm') {
                    parameters_.push_back(current_);
                    const auto event = byte == 'J' ? Event::erase_display
                        : byte == 'm' ? Event::rendition : Event::cursor_position;
                    tokens.push_back({event, 0, parameters_});
                }
                state_ = State::text;
            } else {
                state_ = State::discard_csi;
            }
            break;
        case State::discard_csi:
            if (byte >= '@' && byte <= '~') {
                state_ = State::text;
            }
            break;
        }
    }
    return tokens;
}

}  // namespace blacksite::terminal
