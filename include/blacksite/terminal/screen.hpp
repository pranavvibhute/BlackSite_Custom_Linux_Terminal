#pragma once

#include "blacksite/terminal/pty.hpp"

#include <cstdint>
#include <memory>

namespace blacksite::terminal {

struct Position {
    int row{};
    int column{};
};

struct Color {
    std::uint8_t red{};
    std::uint8_t green{};
    std::uint8_t blue{};
    bool terminal_default{};
};

struct Cell {
    std::u32string text;
    int width{1};
    Color foreground;
    Color background;
    bool bold{};
    bool italic{};
    unsigned underline{};
    bool reverse{};
    bool strike{};
    bool blink{};
    bool conceal{};
};

enum class Key {
    enter, tab, backspace, escape, up, down, left, right, insert, erase, home, end, page_up, page_down
};
enum class Modifier : unsigned { none = 0, shift = 1, alt = 2, control = 4 };

class Screen {
public:
    explicit Screen(Size size, std::size_t scrollback_limit = 2000);
    ~Screen();

    Screen(const Screen&) = delete;
    Screen& operator=(const Screen&) = delete;

    void feed(std::string_view bytes);
    bool resize(Size size);
    [[nodiscard]] Size size() const noexcept;
    [[nodiscard]] Position cursor() const noexcept;
    [[nodiscard]] bool cursor_visible() const noexcept;
    [[nodiscard]] bool alternate_screen() const noexcept;
    [[nodiscard]] std::size_t history_size() const noexcept;
    [[nodiscard]] std::optional<Cell> cell(Position position) const;
    [[nodiscard]] std::optional<Cell> history_cell(std::size_t row, int column) const;
    // Selection positions address history followed by the visible screen. End is exclusive.
    [[nodiscard]] std::string selected_text(Position begin, Position end) const;

    void key(Key key, Modifier modifier = Modifier::none);
    void character(char32_t character, Modifier modifier = Modifier::none);
    void paste(std::string_view utf8);
    void mouse(Position position, int button, bool pressed, Modifier modifier = Modifier::none);
    std::string take_input();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace blacksite::terminal
