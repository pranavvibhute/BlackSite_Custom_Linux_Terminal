#include "canvas.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <stdexcept>
#include <vector>

namespace blacksite::ui::workstation {

bool contains(Rect rect, float x, float y)
{
    return x >= rect.x && y >= rect.y && x < rect.x + rect.w && y < rect.y + rect.h;
}

std::u32string decode(std::string_view text)
{
    std::u32string result;
    for (std::size_t index = 0; index < text.size();) {
        const auto start = static_cast<unsigned char>(text[index++]);
        if (start < 0x80) {
            result += start;
            continue;
        }
        const unsigned length = start >= 0xc2 && start <= 0xdf ? 1U : start >= 0xe0 && start <= 0xef ? 2U
            : start >= 0xf0 && start <= 0xf4 ? 3U : 0U;
        char32_t code = start & (0x7fU >> (length + 1));
        unsigned count = 0;
        while (count < length && index < text.size()) {
            const auto byte = static_cast<unsigned char>(text[index]);
            if ((byte & 0xc0U) != 0x80U) {
                break;
            }
            code = (code << 6) | (byte & 0x3fU);
            ++count;
            ++index;
        }
        constexpr std::array minimum{0U, 0x80U, 0x800U, 0x10000U};
        result += length != 0 && count == length && code >= minimum[length] && code <= 0x10ffff
               && !(code >= 0xd800 && code <= 0xdfff) ? code : U'\ufffd';
    }
    return result;
}

Canvas::Canvas(SDL_Renderer* renderer) : renderer_{renderer}
{
    if (FT_Init_FreeType(&library_) != 0) {
        throw std::runtime_error("could not initialize FreeType");
    }
    const char* configured = std::getenv("BLACKSITE_FONT");
    const char* regular = configured && *configured ? configured
        : "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf";
    const std::array paths{regular, "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf",
                          "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"};
    for (std::size_t i = 0; i < fonts_.size(); ++i) {
        if (FT_New_Face(library_, paths[i], 0, &fonts_[i]) != 0 && i == 0) {
            FT_Done_FreeType(library_);
            throw std::runtime_error("cannot open terminal font. Install fonts-dejavu-core or set BLACKSITE_FONT");
        }
    }
}

Canvas::~Canvas()
{
    for (auto face : fonts_) {
        if (face) {
            FT_Done_Face(face);
        }
    }
    FT_Done_FreeType(library_);
}

void Canvas::fill(Rect rect, Color color) const
{
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    SDL_RenderFillRect(renderer_, &rect);
}

void Canvas::line(float x1, float y1, float x2, float y2, Color color) const
{
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    SDL_RenderLine(renderer_, x1, y1, x2, y2);
}

void Canvas::panel(Rect box, Color color, Color edge) const
{
    const float cut = std::min(13.0F, std::min(box.w, box.h) / 4);
    const float right = box.x + box.w, bottom = box.y + box.h;
    const std::array<SDL_FPoint, 8> corners{{{box.x + cut, box.y}, {right - cut, box.y},
        {right, box.y + cut}, {right, bottom - cut}, {right - cut, bottom}, {box.x + cut, bottom},
        {box.x, bottom - cut}, {box.x, box.y + cut}}};
    const SDL_FColor tint{color.r / 255.0F, color.g / 255.0F, color.b / 255.0F, color.a / 255.0F};
    std::array<SDL_Vertex, 8> vertices{};
    for (std::size_t index = 0; index < corners.size(); ++index) {
        vertices[index] = {corners[index], tint, {}};
    }
    constexpr std::array indices{0, 1, 2, 0, 2, 3, 0, 3, 4, 0, 4, 5, 0, 5, 6, 0, 6, 7};
    SDL_RenderGeometry(renderer_, nullptr, vertices.data(), static_cast<int>(vertices.size()),
                       indices.data(), static_cast<int>(indices.size()));
    for (std::size_t index = 0; index < corners.size(); ++index) {
        const auto a = corners[index], b = corners[(index + 1) % corners.size()];
        line(a.x, a.y, b.x, b.y, edge);
    }
}

void Canvas::heading(Rect rect, std::string_view title, std::string_view detail)
{
    const float x = rect.x + 16, y = rect.y + 9;
    fill({rect.x + 10, rect.y + 4, rect.w - 20, 31}, rgb(0x081a21));
    line(x, y + 11, x + 4, y + 15, accent);
    line(x + 4, y + 15, x + 9, y + 9, accent);
    text(x + 16, y, title, cyan, 17, rect.w - 45, true);
    if (!detail.empty()) {
        text(rect.x + rect.w - 15 - static_cast<float>(detail.size()) * 8.4F, y + 2, detail, muted, 14);
    }
    line(rect.x + 10, rect.y + 37, rect.x + rect.w - 10, rect.y + 37, border);
    line(rect.x + rect.w - 48, rect.y + 1, rect.x + rect.w - 26, rect.y + 20, border);
    line(rect.x + rect.w - 26, rect.y + 20, rect.x + rect.w - 8, rect.y + 20, border);
}

Canvas::Glyph& Canvas::glyph(char32_t code, int size, unsigned style)
{
    const auto key = (static_cast<std::uint64_t>(style) << 40) | (static_cast<std::uint64_t>(size) << 32) | code;
    if (const auto hit = glyphs_.find(key); hit != glyphs_.end()) {
        return hit->second;
    }
    if (glyphs_.size() >= 4096) {
        glyphs_.clear();
    }
    auto& result = glyphs_[key];
    const auto face = fonts_[style] ? fonts_[style] : fonts_.front();
    FT_Set_Pixel_Sizes(face, 0, static_cast<FT_UInt>(size));
    if (FT_Load_Char(face, code, FT_LOAD_RENDER) != 0) {
        result.advance = static_cast<float>(size) * 0.6F;
        return result;
    }
    const auto slot = face->glyph;
    const auto& bitmap = slot->bitmap;
    result.advance = static_cast<float>(slot->advance.x) / 64;
    result.left = static_cast<float>(slot->bitmap_left);
    result.top = static_cast<float>(slot->bitmap_top);
    result.width = static_cast<float>(bitmap.width);
    result.height = static_cast<float>(bitmap.rows);
    if (bitmap.width == 0 || bitmap.rows == 0 || bitmap.pixel_mode != FT_PIXEL_MODE_GRAY) {
        return result;
    }
    std::vector<Uint8> pixels(static_cast<std::size_t>(bitmap.width) * bitmap.rows * 4, 255);
    const auto pitch = static_cast<std::size_t>(bitmap.pitch < 0 ? -bitmap.pitch : bitmap.pitch);
    for (unsigned y = 0; y < bitmap.rows; ++y) {
        const auto source_y = bitmap.pitch < 0 ? bitmap.rows - y - 1 : y;
        for (unsigned x = 0; x < bitmap.width; ++x) {
            pixels[(static_cast<std::size_t>(y) * bitmap.width + x) * 4 + 3] =
                bitmap.buffer[static_cast<std::size_t>(source_y) * pitch + x];
        }
    }
    result.bitmap.reset(SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC,
                                          static_cast<int>(bitmap.width), static_cast<int>(bitmap.rows)));
    if (result.bitmap) {
        SDL_UpdateTexture(result.bitmap.get(), nullptr, pixels.data(), static_cast<int>(bitmap.width * 4));
        SDL_SetTextureBlendMode(result.bitmap.get(), SDL_BLENDMODE_BLEND);
    }
    return result;
}

void Canvas::draw_text(float x, float top, std::u32string_view value, Color color, int size, float width,
                       unsigned style)
{
    const float end = x + width;
    for (const auto code : value) {
        if (code < 32 || code == 127) {
            continue;
        }
        const auto& item = glyph(code, size, style);
        if (x + item.advance > end + 0.01F) {
            break;
        }
        if (item.bitmap) {
            SDL_SetTextureColorMod(item.bitmap.get(), color.r, color.g, color.b);
            SDL_SetTextureAlphaMod(item.bitmap.get(), color.a);
            const Rect box{x + item.left, top + static_cast<float>(size) - item.top, item.width, item.height};
            SDL_RenderTexture(renderer_, item.bitmap.get(), nullptr, &box);
        }
        x += item.advance;
    }
}

void Canvas::text(float x, float top, std::string_view value, Color color, int size, float width, bool bold)
{
    glyphs(x, top, decode(value), color, size, width, bold);
}

void Canvas::glyphs(float x, float top, std::u32string_view value, Color color, int size, float width, bool bold)
{
    draw_text(x, top, value, color, size, width, bold ? 1U : 0U);
}

void Canvas::brand(float x, float top, std::string_view value)
{
    draw_text(x, top, decode(value), foreground, 32, 300, 2);
}

void Canvas::clip(Rect area, bool enabled) const
{
    const SDL_Rect bounds{static_cast<int>(area.x), static_cast<int>(area.y), static_cast<int>(area.w),
                          static_cast<int>(area.h)};
    SDL_SetRenderClipRect(renderer_, enabled ? &bounds : nullptr);
}

}  // namespace blacksite::ui::workstation
