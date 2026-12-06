#pragma once

#include "canvas.hpp"
#include "blacksite/terminal/screen.hpp"

#include <filesystem>
#include <optional>
#include <vector>

namespace blacksite::ui::workstation {

class Pane {
public:
    explicit Pane(const std::filesystem::path& directory, bool show_identity = false);
    explicit Pane(std::vector<std::string> arguments);
    bool pump();
    void draw(Canvas& canvas, Rect area, int font_size, bool active);
    void text(std::string_view utf8);
    void key(SDL_Keycode symbol, SDL_Keymod modifier);
    void scroll(int lines);
    void pointer(float x, float y, int button, bool pressed, bool force_selection);
    void copy() const;
    void paste();
    [[nodiscard]] Rect area() const noexcept { return area_; }

private:
    void enqueue(std::string_view bytes);
    [[nodiscard]] terminal::Position position_at(float x, float y) const;
    [[nodiscard]] int history_start() const;

    terminal::Screen screen_{{24, 80}};
    std::optional<terminal::PtySession> pty_;
    std::string queued_;
    std::string status_;
    Rect area_{};
    float cell_width_{10};
    float cell_height_{20};
    int scrollback_{};
    std::optional<terminal::Position> anchor_, selection_;
    bool selecting_{false};
};

}  // namespace blacksite::ui::workstation
