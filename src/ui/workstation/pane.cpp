#include "pane.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <tuple>
#include <vector>

namespace blacksite::ui::workstation {
namespace {
constexpr float padding = 10;
constexpr std::size_t maximum_queue = 1024 * 1024;

terminal::Modifier modifiers(SDL_Keymod flags)
{
    unsigned result = 0;
    if ((flags & SDL_KMOD_SHIFT) != 0) { result |= 1; }
    if ((flags & SDL_KMOD_ALT) != 0) { result |= 2; }
    if ((flags & SDL_KMOD_CTRL) != 0) { result |= 4; }
    return static_cast<terminal::Modifier>(result);
}

auto ordering(terminal::Position point) { return std::pair{point.row, point.column}; }

Color color(terminal::Color value, Color fallback)
{
    return value.terminal_default ? fallback : Color{value.red, value.green, value.blue, 255};
}

}  // namespace

Pane::Pane(const std::filesystem::path& directory, bool show_identity)
    : Pane{[&] {
        std::vector<std::string> arguments{"/proc/self/exe", "--workstation-shell", directory.string()};
        if (show_identity) { arguments.emplace_back("--sysinfo"); }
        return arguments;
    }()}
{
}

Pane::Pane(std::vector<std::string> arguments)
{
    auto spawned = terminal::PtySession::launch(arguments, screen_.size());
    if (spawned) {
        pty_.emplace(std::move(*spawned));
    } else {
        status_ = "Could not start process: " + spawned.error().message();
    }
}

void Pane::enqueue(std::string_view bytes)
{
    if (pty_ && bytes.size() <= maximum_queue - queued_.size()) {
        queued_ += bytes;
    }
}

bool Pane::pump()
{
    if (!pty_) {
        return false;
    }
    if (!queued_.empty()) {
        const auto sent = pty_->write(queued_);
        if (sent) {
            queued_.erase(0, *sent);
        } else if (sent.error() != std::errc::resource_unavailable_try_again && sent.error() != std::errc::io_error) {
            status_ = sent.error().message();
            pty_.reset();
            return true;
        }
    }

    std::array<char, 8192> bytes{};
    bool changed = false;
    for (int chunk = 0; chunk < 16; ++chunk) {
        const auto received = pty_->read(bytes);
        if (!received) {
            if (received.error() != std::errc::resource_unavailable_try_again) {
                status_ = received.error().message();
                pty_.reset();
                return true;
            }
            break;
        }
        if (*received == 0) {
            const auto result = pty_->status();
            if (result && *result) {
                status_ = "Process exited (" + std::to_string(**result) + ')';
                pty_.reset();
                return true;
            }
            break;
        }
        changed = true;
        const auto before = screen_.history_size();
        screen_.feed({bytes.data(), *received});
        enqueue(screen_.take_input());
        if (scrollback_ > 0 && screen_.history_size() > before) {
            scrollback_ = std::min<int>(static_cast<int>(screen_.history_size()),
                scrollback_ + static_cast<int>(screen_.history_size() - before));
        }
    }
    return changed;
}

int Pane::history_start() const
{
    const auto history = screen_.alternate_screen() ? 0 : static_cast<int>(screen_.history_size());
    return std::max(0, history - scrollback_);
}

void Pane::draw(Canvas& canvas, Rect area, int font_size, bool active)
{
    area_ = area;
    cell_width_ = std::round(static_cast<float>(font_size) * 0.62F);
    cell_height_ = static_cast<float>(font_size + 4);
    const terminal::Size size{
        std::clamp(static_cast<int>((area.h - 2 * padding) / cell_height_), 2, 1024),
        std::clamp(static_cast<int>((area.w - 2 * padding) / cell_width_), 2, 1024)};
    if (size.rows != screen_.size().rows || size.columns != screen_.size().columns) {
        if (!pty_ || !pty_->resize(size)) {
            screen_.resize(size);
            anchor_.reset();
            selection_.reset();
        }
    }
    canvas.fill(area, rgb(0x050a0e));
    canvas.clip(area);
    const int history = screen_.alternate_screen() ? 0 : static_cast<int>(screen_.history_size());
    const int first = history_start();
    const auto dimensions = screen_.size();
    const auto caret = screen_.cursor();
    for (int row = 0; row < dimensions.rows; ++row) {
        const auto y = area.y + padding + static_cast<float>(row) * cell_height_;
        for (int column = 0; column < dimensions.columns; ++column) {
            const auto x = area.x + padding + static_cast<float>(column) * cell_width_;
            const terminal::Position point{row + first, column};
            const auto cell = point.row < history ? screen_.history_cell(static_cast<std::size_t>(point.row), column)
                                                   : screen_.cell({point.row - history, column});
            if (!cell || cell->width == 0) {
                continue;
            }
            const auto key = ordering(point);
            const bool selected = anchor_ && selection_
                && key >= std::min(ordering(*anchor_), ordering(*selection_))
                && key < std::max(ordering(*anchor_), ordering(*selection_));
            const bool cursor = active && pty_ && screen_.cursor_visible() && !selecting_ && scrollback_ == 0
                && caret.row == row && caret.column == column;
            Color fg = color(cell->foreground, foreground);
            Color bg = color(cell->background, rgb(0x050a0e));
            if (cell->reverse) {
                std::swap(fg, bg);
            }
            if (selected || cursor || !cell->background.terminal_default || cell->reverse) {
                if (cursor) {
                    bg = foreground;
                    fg = background;
                } else if (selected) {
                    bg = rgb(0x16586a);
                }
                canvas.fill({x, y + 1, cell_width_ * static_cast<float>(std::max(1, cell->width)), cell_height_}, bg);
            }
            if (!cell->text.empty() && !cell->conceal) {
                canvas.glyphs(x, y, cell->text, fg, font_size,
                              cell_width_ * static_cast<float>(std::max(1, cell->width)) + 2, cell->bold);
                if (cell->underline) {
                    canvas.line(x, y + cell_height_ - 2, x + cell_width_, y + cell_height_ - 2, fg);
                }
                if (cell->strike) {
                    canvas.line(x, y + cell_height_ / 2, x + cell_width_, y + cell_height_ / 2, fg);
                }
            }
        }
    }
    if (!status_.empty()) {
        canvas.text(area.x + 12, area.y + area.h - 24, status_, amber, 14, area.w - 24);
    } else if (scrollback_ != 0 && !screen_.alternate_screen()) {
        canvas.text(area.x + area.w - 150, area.y + 2, "SCROLLBACK " + std::to_string(scrollback_), cyan, 12);
    }
    canvas.clip({}, false);
    if (active) {
        canvas.line(area.x + 1, area.y + 1, area.x + area.w - 1, area.y + 1, border);
    }
}

void Pane::text(std::string_view utf8)
{
    scrollback_ = 0;
    anchor_.reset();
    selection_.reset();
    enqueue(utf8);
}

void Pane::key(SDL_Keycode symbol, SDL_Keymod modifier)
{
    constexpr std::array mappings{
        std::pair{SDLK_RETURN, terminal::Key::enter}, std::pair{SDLK_KP_ENTER, terminal::Key::enter},
        std::pair{SDLK_TAB, terminal::Key::tab}, std::pair{SDLK_BACKSPACE, terminal::Key::backspace},
        std::pair{SDLK_ESCAPE, terminal::Key::escape}, std::pair{SDLK_UP, terminal::Key::up},
        std::pair{SDLK_DOWN, terminal::Key::down}, std::pair{SDLK_LEFT, terminal::Key::left},
        std::pair{SDLK_RIGHT, terminal::Key::right}, std::pair{SDLK_INSERT, terminal::Key::insert},
        std::pair{SDLK_DELETE, terminal::Key::erase}, std::pair{SDLK_HOME, terminal::Key::home},
        std::pair{SDLK_END, terminal::Key::end}, std::pair{SDLK_PAGEUP, terminal::Key::page_up},
        std::pair{SDLK_PAGEDOWN, terminal::Key::page_down}};
    if (const auto key = std::ranges::find(mappings, symbol, &decltype(mappings)::value_type::first);
        key != mappings.end()) {
        screen_.key(key->second, modifiers(modifier));
    } else if ((modifier & (SDL_KMOD_ALT | SDL_KMOD_CTRL)) != 0 && symbol >= 32 && symbol <= 126) {
        screen_.character(symbol, modifiers(modifier));
    }
    text(screen_.take_input());
}

void Pane::scroll(int lines)
{
    if (!screen_.alternate_screen()) {
        scrollback_ = std::clamp(scrollback_ + lines, 0, static_cast<int>(screen_.history_size()));
    } else if (lines != 0) {
        const auto cell = screen_.cursor();
        screen_.mouse(cell, lines > 0 ? 4 : 5, true);
        enqueue(screen_.take_input());
    }
}

terminal::Position Pane::position_at(float x, float y) const
{
    const auto row = static_cast<int>((y - area_.y - padding) / cell_height_);
    const auto column = static_cast<int>((x - area_.x - padding) / cell_width_);
    const auto size = screen_.size();
    return {std::clamp(row, 0, size.rows - 1) + history_start(), std::clamp(column, 0, size.columns - 1)};
}

void Pane::pointer(float x, float y, int button, bool pressed, bool force_selection)
{
    const auto point = position_at(x, y);
    if (!selecting_ && !force_selection && scrollback_ == 0) {
        const auto history = screen_.alternate_screen() ? 0 : static_cast<int>(screen_.history_size());
        screen_.mouse({point.row - history, point.column}, button, pressed);
        auto input = screen_.take_input();
        if (!input.empty()) {
            enqueue(input);
            return;
        }
    }
    if (button == 1 && pressed) {
        anchor_ = point;
        selection_ = point;
        selecting_ = true;
    } else if (selecting_) {
        selection_ = point;
        if (button == 1) {
            selecting_ = false;
        }
    }
}

void Pane::copy() const
{
    if (anchor_ && selection_) {
        const auto text = screen_.selected_text(*anchor_, *selection_);
        if (!text.empty()) {
            SDL_SetClipboardText(text.c_str());
        }
    }
}

void Pane::paste()
{
    const std::unique_ptr<char, decltype(&SDL_free)> clipboard{SDL_GetClipboardText(), &SDL_free};
    if (clipboard) {
        screen_.paste(clipboard.get());
        text(screen_.take_input());
    }
}

}  // namespace blacksite::ui::workstation
