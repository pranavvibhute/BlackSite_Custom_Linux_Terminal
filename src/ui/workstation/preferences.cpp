#include "preferences.hpp"

#include <algorithm>
#include <stdexcept>
#include <toml++/toml.hpp>

namespace blacksite::ui::workstation {
namespace fs = std::filesystem;
namespace {

template<class T>
T value(toml::node_view<const toml::node> node, T fallback)
{
    if (!node) { return fallback; }
    if (const auto parsed = node.value<T>()) { return *parsed; }
    throw std::runtime_error("incorrect workstation setting type");
}

}  // namespace

bool Shortcut::matches(SDL_Keycode candidate, SDL_Keymod modifiers) const
{
    return candidate == key &&
           (modifiers & (SDL_KMOD_CTRL | SDL_KMOD_SHIFT | SDL_KMOD_ALT | SDL_KMOD_GUI)) == 0;
}

Preferences load_preferences(const fs::path& file, const fs::path& root)
{
    Preferences prefs;
    const toml::table config = file.empty() ? toml::table{} : toml::parse_file(file.string());
    const auto ui = config["ui"];
    prefs.theme = value<std::string>(ui["theme"], "cyan");
    prefs.font_size = value<int>(ui["font_size"], 16);
    prefs.refresh_ms = value<int>(ui["refresh_ms"], 250);
    if ((prefs.theme != "cyan" && prefs.theme != "amber") || prefs.font_size < 11 ||
        prefs.font_size > 27 || prefs.refresh_ms < 100 || prefs.refresh_ms > 5000) {
        throw std::runtime_error("invalid theme, font size or refresh interval");
    }

    if (const auto entries = config["workspace"]; entries) {
        const auto* list = entries.as_array();
        if (!list || list->empty() || list->size() > 5) {
            throw std::runtime_error("configure one to five workspaces");
        }
        for (const auto& entry : *list) {
            const auto* item = entry.as_table();
            if (!item) { throw std::runtime_error("expected a workspace table"); }
            const auto name = value<std::string>((*item)["name"], "");
            const auto path = value<std::string>((*item)["root"], "");
            const auto directory = fs::absolute(file).parent_path() / path;
            if (name.empty() || name.size() > 20 || path.empty() || !fs::is_directory(directory) ||
                std::ranges::any_of(prefs.workspaces, [&](const auto& old) { return old.first == name; })) {
                throw std::runtime_error("invalid or duplicate workspace: " + name);
            }
            prefs.workspaces.emplace_back(name, directory.lexically_normal());
        }
    } else {
        for (const auto* name : {"default", "ctf", "malware", "analysis", "sandbox"}) {
            prefs.workspaces.emplace_back(name, root);
        }
    }

    const auto active = value<std::string>(ui["active_workspace"], prefs.workspaces.front().first);
    const auto selected = std::ranges::find(prefs.workspaces, active,
                                            &decltype(prefs.workspaces)::value_type::first);
    if (selected == prefs.workspaces.end()) { throw std::runtime_error("unknown active workspace: " + active); }
    prefs.active = static_cast<std::size_t>(selected - prefs.workspaces.begin());

    const auto keys = config["shortcuts"];
    for (auto& shortcut : prefs.shortcuts) {
        shortcut.label = value<std::string>(keys[shortcut.setting], shortcut.label);
        // Function keys avoid intercepting terminal input and the fixed Ctrl bindings.
        shortcut.key = SDL_GetKeyFromName(shortcut.label.c_str());
        if ((shortcut.key < SDLK_F1 || shortcut.key > SDLK_F12) &&
            (shortcut.key < SDLK_F13 || shortcut.key > SDLK_F24)) {
            throw std::runtime_error("shortcut must name a function key: " + shortcut.label);
        }
        shortcut.label = SDL_GetKeyName(shortcut.key);
    }
    for (const auto& shortcut : prefs.shortcuts) {
        if (std::ranges::count(prefs.shortcuts, shortcut.key, &Shortcut::key) != 1) {
            throw std::runtime_error("duplicate shortcut: " + shortcut.label);
        }
    }
    return prefs;
}

}  // namespace blacksite::ui::workstation
