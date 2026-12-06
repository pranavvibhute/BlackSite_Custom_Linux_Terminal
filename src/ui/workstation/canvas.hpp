#pragma once

#include <SDL3/SDL.h>
#include <ft2build.h>
#include FT_FREETYPE_H

#include <array>
#include <memory>
#include <string_view>
#include <unordered_map>

namespace blacksite::ui::workstation {

using Color = SDL_Color;
using Rect = SDL_FRect;

constexpr Color rgb(unsigned color, unsigned char alpha = 255)
{
    return {static_cast<Uint8>(color >> 16), static_cast<Uint8>(color >> 8), static_cast<Uint8>(color), alpha};
}

inline constexpr Color background = rgb(0x04090d);
inline constexpr Color panel_fill = rgb(0x071116);
inline constexpr Color border = rgb(0x315768);
inline constexpr Color cyan = rgb(0x48f5ff);
inline constexpr Color accent = rgb(0x00d9e8);
inline constexpr Color muted = rgb(0x8babbb);
inline constexpr Color foreground = rgb(0xdce7ed);
inline constexpr Color amber = rgb(0xffaa00);

bool contains(Rect rect, float x, float y);
std::u32string decode(std::string_view text);

class Canvas {
public:
    explicit Canvas(SDL_Renderer* renderer);
    ~Canvas();
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;

    void fill(Rect rect, Color color) const;
    void line(float x1, float y1, float x2, float y2, Color color) const;
    void panel(Rect rect, Color color = panel_fill, Color edge = border) const;
    void heading(Rect rect, std::string_view title, std::string_view detail = {});
    void text(float x, float top, std::string_view value, Color color = foreground, int size = 16,
              float width = 1600, bool bold = false);
    void glyphs(float x, float top, std::u32string_view value, Color color, int size,
                float width = 1600, bool bold = false);
    void brand(float x, float top, std::string_view value);
    void clip(Rect area, bool enabled = true) const;

private:
    struct Glyph {
        std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)> bitmap{nullptr, &SDL_DestroyTexture};
        float left{};
        float top{};
        float width{};
        float height{};
        float advance{};
    };

    Glyph& glyph(char32_t code, int size, unsigned style);
    void draw_text(float x, float top, std::u32string_view value, Color color, int size, float width,
                   unsigned style);
    SDL_Renderer* renderer_;
    FT_Library library_{};
    std::array<FT_Face, 3> fonts_{};
    std::unordered_map<std::uint64_t, Glyph> glyphs_;
};

}  // namespace blacksite::ui::workstation
