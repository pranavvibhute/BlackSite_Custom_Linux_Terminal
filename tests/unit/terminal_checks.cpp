#include "blacksite/terminal/ansi_parser.hpp"
#include "blacksite/terminal/screen.hpp"

#include <array>
#include <cstdlib>
#include <iostream>
#include <poll.h>
#include <vector>
#include <unistd.h>

using namespace blacksite::terminal;

namespace {

bool check(bool condition, const char* description)
{
    if (!condition) {
        std::cerr << description << '\n';
    }
    return condition;
}

bool parser_checks()
{
    AnsiParser parser;
    const auto first = parser.push("A\x1b[2;");
    const auto second = parser.push("5H\x1b[31m\r\n");
    return check(first.size() == 1 && first[0].character == 'A' && second.size() == 4
                 && second[0].event == AnsiParser::Event::cursor_position
                 && second[0].parameters == std::vector<int>{2, 5}
                 && second[1].event == AnsiParser::Event::rendition
                 && second[2].event == AnsiParser::Event::carriage_return
                 && second[3].event == AnsiParser::Event::line_feed, "Streaming ANSI parser failed");
}

bool screen_checks()
{
    Screen screen{{3, 16}, 2};
    screen.feed("\x1b[1;3;38;2;11;22;33mX\x1b[0m\xc3");
    screen.feed("\xa9\xe7\x95\x8c");
    const auto first = screen.cell({0, 0});
    const auto accent = screen.cell({0, 1});
    const auto wide = screen.cell({0, 2});
    const auto continuation = screen.cell({0, 3});
    if (!check(first && first->text == U"X" && first->bold && first->italic
              && first->foreground.red == 11 && first->foreground.green == 22 && first->foreground.blue == 33
              && accent && accent->text == U"\u00e9" && wide && wide->text == U"\u754c" && wide->width == 2
              && continuation && continuation->width == 0 && screen.cursor().column == 4,
              "Screen color, attributes, cursor or Unicode failed")) {
        return false;
    }
    if (!check(screen.selected_text({0, 0}, {0, 4}) == "X\xc3\xa9\xe7\x95\x8c",
               "Copy selection dropped Unicode")) {
        return false;
    }
    screen.feed("\x1b[48;5;196mZ\x1b[0m\x1b[?25l");
    const auto indexed = screen.cell({0, 4});
    if (!check(indexed && indexed->background.red == 255 && indexed->background.green == 0
               && !screen.cursor_visible(), "Indexed color or cursor visibility failed")) {
        return false;
    }
    screen.feed("\x1b[?1049hALT\x1b[?1049l");
    if (!check(!screen.alternate_screen() && screen.cell({0, 0})->text == U"X", "Alternate screen failed")) {
        return false;
    }

    Screen scroll{{2, 12}, 2};
    scroll.feed("old\r\nfirst\r\nsecond\r\nthird\r\nfourth");
    if (!check(scroll.history_size() == 2 && scroll.history_cell(0, 0)->text == U"f"
               && scroll.selected_text({0, 0}, {3, 6}) == "first\nsecond\nthird\nfourth",
               "Bounded history or selection failed")) {
        return false;
    }
    if (!check(scroll.resize({3, 12}) && scroll.history_size() == 1
               && scroll.cell({0, 0})->text == U"s" && !scroll.resize({0, 12}), "Resize/history restoration failed")) {
        return false;
    }
    scroll.feed("\x1b[?2004h\x1b[?1h");
    scroll.paste("text");
    scroll.key(Key::up);
    scroll.character(U'\u00e9');
    if (!check(scroll.take_input() == "\x1b[200~text\x1b[201~\x1bOA\xc3\xa9",
               "Paste, key and Unicode encoding failed")) {
        return false;
    }
    scroll.feed("\x1b[?1000h\x1b[?1006h");
    scroll.mouse({1, 2}, 1, true);
    return check(scroll.take_input() == "\x1b[<0;3;2M", "Mouse reporting failed");
}

bool pty_checks(const char* executable)
{
    const std::vector<std::string> command{executable, "--pty-child"};
    auto session = PtySession::launch(command, {8, 25});
    if (!check(session.has_value(), "Could not launch PTY child")) {
        if (!session) {
            std::cerr << session.error().message() << '\n';
        }
        return false;
    }
    std::string output;
    bool sent = false;
    for (;;) {
        pollfd descriptor{session->descriptor(), POLLIN, 0};
        if (!check(::poll(&descriptor, 1, 2000) > 0, "Timed out waiting for PTY output")) {
            return false;
        }
        std::array<char, 256> buffer{};
        const auto count = session->read(buffer);
        if (!check(count.has_value(), "Failed reading PTY")) {
            return false;
        }
        if (*count == 0) {
            break;
        }
        output.append(buffer.data(), *count);
        if (output.contains("8 25") && !sent) {
            if (!check(!session->resize({12, 42}) && session->write("hello\n") == 6, "PTY write or resize failed")) {
                return false;
            }
            sent = true;
        }
    }
    const auto status = session->status(true);
    return check(status && *status == 7 && output.contains("12 42:hello") && output.contains("xterm-256color"),
                 "PTY geometry, I/O, terminal environment or status failed");
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc == 2 && std::string_view{argv[1]} == "--pty-child") {
        if (::isatty(0) != 1 || ::isatty(1) != 1 || ::isatty(2) != 1 || ::tcgetpgrp(0) != ::getpgrp()) {
            return 1;
        }
        ::execl("/bin/sh", "sh", "-c",
                "stty -echo; printf '%s\\n' \"$TERM\"; stty size; IFS= read -r value; "
                "printf '%s:%s\\n' \"$(stty size)\" \"$value\"; exit 7", static_cast<char*>(nullptr));
        return 1;
    }
    return parser_checks() && screen_checks() && pty_checks(argv[0]) ? 0 : 1;
}
