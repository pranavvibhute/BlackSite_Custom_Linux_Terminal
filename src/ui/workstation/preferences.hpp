#pragma once

#include <SDL3/SDL.h>
#include <array>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace blacksite::ui::workstation {

struct Shortcut {
    const char* setting;
    std::string label;
    SDL_Keycode key;
    bool matches(SDL_Keycode candidate, SDL_Keymod modifiers) const;
};

struct Preferences {
    std::vector<std::pair<std::string, std::filesystem::path>> workspaces;
    std::array<Shortcut, 7> shortcuts{{
        {"focus", "F1", SDLK_F1}, {"terminal", "F2", SDLK_F2},
        {"investigation", "F3", SDLK_F3}, {"debug", "F4", SDLK_F4},
        {"recon", "F5", SDLK_F5}, {"next_workspace", "F8", SDLK_F8},
        {"fullscreen", "F11", SDLK_F11},
    }};
    std::size_t active{};
    int font_size{16};
    int refresh_ms{250};
    std::string theme{"cyan"};
};

Preferences load_preferences(const std::filesystem::path& file, const std::filesystem::path& root);

}  // namespace blacksite::ui::workstation
