#include "blacksite/terminal/screen.hpp"

#include <algorithm>
#include <array>
#include <deque>
#include <limits>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <vector>
#include <vterm.h>

namespace blacksite::terminal {
namespace {

constexpr std::size_t input_limit = 1024 * 1024;

void utf8_append(std::string& target, char32_t character)
{
    const auto byte = [&](unsigned part) { target.push_back(static_cast<char>(part)); };
    if (character <= 0x7f) {
        byte(character);
    } else if (character <= 0x7ff) {
        byte(0xc0U | (character >> 6));
        byte(0x80U | (character & 0x3f));
    } else if (character <= 0xffff) {
        byte(0xe0U | (character >> 12));
        byte(0x80U | ((character >> 6) & 0x3f));
        byte(0x80U | (character & 0x3f));
    } else if (character <= 0x10ffff) {
        byte(0xf0U | (character >> 18));
        byte(0x80U | ((character >> 12) & 0x3f));
        byte(0x80U | ((character >> 6) & 0x3f));
        byte(0x80U | (character & 0x3f));
    }
}

bool valid_scalar(char32_t codepoint)
{
    return codepoint <= 0x10ffff && !(codepoint >= 0xd800 && codepoint <= 0xdfff);
}

}  // namespace

struct Screen::Impl {
    std::unique_ptr<VTerm, decltype(&vterm_free)> terminal{nullptr, &vterm_free};
    VTermScreen* screen{};
    Size dimensions;
    std::size_t limit;
    bool visible{true};
    bool alternate{false};
    std::deque<std::vector<VTermScreenCell>> history;
    std::string input;

    Impl(Size size, std::size_t scrollback_limit) : dimensions{size}, limit{std::min<std::size_t>(scrollback_limit, 10000)}
    {
        if (!size.valid()) {
            throw std::invalid_argument("Invalid terminal size");
        }
        terminal.reset(vterm_new(size.rows, size.columns));
        if (!terminal) {
            throw std::bad_alloc{};
        }
        vterm_set_utf8(terminal.get(), 1);
        screen = vterm_obtain_screen(terminal.get());
        static const VTermScreenCallbacks callbacks{
            .damage = nullptr, .moverect = nullptr, .movecursor = on_cursor, .settermprop = on_property,
            .bell = nullptr, .resize = nullptr, .sb_pushline = push_line, .sb_popline = pop_line,
            .sb_clear = clear_history,
        };
        vterm_screen_set_callbacks(screen, &callbacks, this);
        vterm_screen_enable_altscreen(screen, 1);
        vterm_screen_enable_reflow(screen, true);
        vterm_output_set_callback(terminal.get(), on_output, this);
        vterm_screen_reset(screen, 1);
    }

    static void on_output(const char* data, std::size_t size, void* user) noexcept
    {
        auto& self = *static_cast<Impl*>(user);
        if (size <= input_limit - self.input.size()) {
            try {
                self.input.append(data, size);
            } catch (const std::bad_alloc&) {
                // Allocation errors cannot propagate across the C-facing callbacks.
            }
        }
    }

    static int on_cursor(VTermPos, VTermPos, int visible, void* user) noexcept
    {
        static_cast<Impl*>(user)->visible = visible != 0;
        return 1;
    }

    static int on_property(VTermProp property, VTermValue* value, void* user) noexcept
    {
        auto& self = *static_cast<Impl*>(user);
        if (property == VTERM_PROP_ALTSCREEN) {
            self.alternate = value->boolean != 0;
        } else if (property == VTERM_PROP_CURSORVISIBLE) {
            self.visible = value->boolean != 0;
        }
        return 1;
    }

    static int push_line(int columns, const VTermScreenCell* cells, void* user) noexcept
    {
        auto& self = *static_cast<Impl*>(user);
        if (self.limit == 0 || self.alternate || columns <= 0) {
            return 0;
        }
        try {
            self.history.emplace_back(cells, cells + columns);
            if (self.history.size() > self.limit) {
                self.history.pop_front();
            }
        } catch (const std::bad_alloc&) {
            return 0;
        }
        return 1;
    }

    static int pop_line(int columns, VTermScreenCell* cells, void* user) noexcept
    {
        auto& self = *static_cast<Impl*>(user);
        if (self.history.empty() || self.alternate || columns <= 0) {
            return 0;
        }
        const auto& row = self.history.back();
        VTermScreenCell blank{};
        blank.width = 1;
        blank.fg.type = VTERM_COLOR_DEFAULT_FG;
        blank.bg.type = VTERM_COLOR_DEFAULT_BG;
        std::fill_n(cells, columns, blank);
        std::copy_n(row.begin(), std::min(row.size(), static_cast<std::size_t>(columns)), cells);
        if (cells[columns - 1].width > 1) {
            cells[columns - 1] = blank;
        }
        self.history.pop_back();
        return 1;
    }

    static int clear_history(void* user) noexcept
    {
        static_cast<Impl*>(user)->history.clear();
        return 1;
    }

    Color color(VTermColor source) const
    {
        const bool is_default = (source.type & VTERM_COLOR_DEFAULT_MASK) != 0;
        vterm_screen_convert_color_to_rgb(screen, &source);
        return {source.rgb.red, source.rgb.green, source.rgb.blue, is_default};
    }

    Cell convert(const VTermScreenCell& source) const
    {
        Cell result{};
        result.width = source.chars[0] == std::numeric_limits<std::uint32_t>::max() ? 0 : source.width;
        if (result.width != 0) {
            for (const auto character : source.chars) {
                if (character == 0) {
                    break;
                }
                result.text += valid_scalar(character) ? character : U'\ufffd';
            }
        }
        result.foreground = color(source.fg);
        result.background = color(source.bg);
        result.bold = source.attrs.bold;
        result.italic = source.attrs.italic;
        result.underline = source.attrs.underline;
        result.reverse = source.attrs.reverse;
        result.strike = source.attrs.strike;
        result.blink = source.attrs.blink;
        result.conceal = source.attrs.conceal;
        return result;
    }
};

Screen::Screen(Size size, std::size_t scrollback_limit)
    : impl_{std::make_unique<Impl>(size, scrollback_limit)} {}

Screen::~Screen() = default;

void Screen::feed(std::string_view bytes)
{
    vterm_input_write(impl_->terminal.get(), bytes.data(), bytes.size());
    vterm_screen_flush_damage(impl_->screen);
}

bool Screen::resize(Size size)
{
    if (!size.valid()) {
        return false;
    }
    vterm_set_size(impl_->terminal.get(), size.rows, size.columns);
    impl_->dimensions = size;
    return true;
}

Size Screen::size() const noexcept { return impl_->dimensions; }

Position Screen::cursor() const noexcept
{
    VTermPos cursor{};
    vterm_state_get_cursorpos(vterm_obtain_state(impl_->terminal.get()), &cursor);
    return {cursor.row, cursor.col};
}

bool Screen::cursor_visible() const noexcept { return impl_->visible; }
bool Screen::alternate_screen() const noexcept { return impl_->alternate; }
std::size_t Screen::history_size() const noexcept { return impl_->history.size(); }

std::optional<Cell> Screen::cell(Position position) const
{
    if (position.row < 0 || position.row >= size().rows || position.column < 0 || position.column >= size().columns) {
        return std::nullopt;
    }
    VTermScreenCell value{};
    if (!vterm_screen_get_cell(impl_->screen, {position.row, position.column}, &value)) {
        return std::nullopt;
    }
    return impl_->convert(value);
}

std::optional<Cell> Screen::history_cell(std::size_t row, int column) const
{
    if (row >= history_size() || column < 0 || static_cast<std::size_t>(column) >= impl_->history[row].size()) {
        return std::nullopt;
    }
    return impl_->convert(impl_->history[row][static_cast<std::size_t>(column)]);
}

std::string Screen::selected_text(Position begin, Position end) const
{
    if (std::tie(begin.row, begin.column) > std::tie(end.row, end.column)) {
        std::swap(begin, end);
    }
    const auto history_rows = alternate_screen() ? 0 : static_cast<int>(history_size());
    const auto total = history_rows + size().rows;
    std::string result;
    for (int row = std::max(0, begin.row); row <= std::min(total - 1, end.row); ++row) {
        const int width = row < history_rows ? static_cast<int>(impl_->history[static_cast<std::size_t>(row)].size())
                                             : size().columns;
        const int start = row == begin.row ? std::max(0, begin.column) : 0;
        const int stop = row == end.row ? std::min(width, end.column) : width;
        if (row == end.row && stop == 0) {
            break;
        }
        std::string line;
        for (int column = start; column < stop; ++column) {
            const auto value = row < history_rows ? history_cell(static_cast<std::size_t>(row), column)
                                                  : cell({row - history_rows, column});
            if (!value || value->width == 0) {
                continue;
            }
            if (value->text.empty()) {
                line += ' ';
            } else {
                for (const auto character : value->text) {
                    utf8_append(line, character);
                }
            }
        }
        if (row != end.row) {
            const auto last = line.find_last_not_of(' ');
            line.resize(last == line.npos ? 0 : last + 1);
            line += '\n';
        }
        result += line;
    }
    return result;
}

void Screen::key(Key key, Modifier modifier)
{
    constexpr std::array keys{VTERM_KEY_ENTER, VTERM_KEY_TAB, VTERM_KEY_BACKSPACE, VTERM_KEY_ESCAPE,
        VTERM_KEY_UP, VTERM_KEY_DOWN, VTERM_KEY_LEFT, VTERM_KEY_RIGHT, VTERM_KEY_INS, VTERM_KEY_DEL,
        VTERM_KEY_HOME, VTERM_KEY_END, VTERM_KEY_PAGEUP, VTERM_KEY_PAGEDOWN};
    const auto index = static_cast<std::size_t>(key);
    if (index < keys.size()) {
        vterm_keyboard_key(impl_->terminal.get(), keys[index], static_cast<VTermModifier>(modifier));
    }
}

void Screen::character(char32_t character, Modifier modifier)
{
    if (valid_scalar(character)) {
        vterm_keyboard_unichar(impl_->terminal.get(), character, static_cast<VTermModifier>(modifier));
    }
}

void Screen::paste(std::string_view utf8)
{
    if (utf8.size() > input_limit - impl_->input.size()
        || input_limit - impl_->input.size() - utf8.size() < 12) {
        return;
    }
    vterm_keyboard_start_paste(impl_->terminal.get());
    impl_->input.append(utf8);
    vterm_keyboard_end_paste(impl_->terminal.get());
}

void Screen::mouse(Position position, int button, bool pressed, Modifier modifier)
{
    if (position.row < 0 || position.row >= size().rows || position.column < 0 || position.column >= size().columns) {
        return;
    }
    const auto flags = static_cast<VTermModifier>(modifier);
    vterm_mouse_move(impl_->terminal.get(), position.row, position.column, flags);
    if (button >= 1 && button <= 5) {
        vterm_mouse_button(impl_->terminal.get(), button, pressed, flags);
    }
}

std::string Screen::take_input() { return std::exchange(impl_->input, {}); }

}  // namespace blacksite::terminal
