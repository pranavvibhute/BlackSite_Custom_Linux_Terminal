#include "workstation.hpp"

#include "canvas.hpp"
#include "dashboard.hpp"
#include "pane.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <ctime>
#include <deque>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace blacksite::ui {
namespace workstation {
namespace {

constexpr int width = 1672, height = 941;
constexpr Rect workspace_box{5, 76, 270, 225}, filesystem_box{5, 314, 270, 406};
constexpr Rect terminal_box{287, 76, 857, 644}, telemetry_box{1156, 76, 511, 229};
constexpr Rect process_box{1156, 317, 511, 188}, connection_box{1156, 518, 511, 202};
constexpr Rect event_box{6, 735, 830, 159}, key_box{849, 735, 818, 159};
constexpr Rect focus_box{6, 76, 1660, 814};
constexpr float first_tab_width = 175;
constexpr float other_tab_width = 118;
float tab_offset(std::size_t index)
{
    return index == 0 ? 0 : first_tab_width + static_cast<float>(index - 1) * other_tab_width;
}
float tab_width(std::size_t index) { return index == 0 ? first_tab_width : other_tab_width; }

constexpr std::array navigation{"TERMINAL", "RECON", "FORENSICS", "DEBUG", "SANDBOX"};

namespace fs = std::filesystem;
using namespace std::chrono_literals;

enum class View { terminal, focus, recon, investigation, debug, sandbox };

struct FileRow {
    fs::path path;
    std::size_t depth;
    bool directory;
    bool expanded;
};

struct Tab {
    std::vector<std::unique_ptr<Pane>> panes;
    std::size_t active{};
};

struct Workspace {
    std::string name;
    fs::path root;
    fs::path directory;
    fs::path selected_path;
    std::set<fs::path> expanded;
    std::vector<FileRow> files;
    std::vector<Tab> tabs;
    std::size_t active{};
    std::size_t file_offset{};
};

std::string timestamp()
{
    const auto now = std::time(nullptr);
    std::tm local{};
    ::localtime_r(&now, &local);
    std::ostringstream formatted;
    formatted << std::put_time(&local, "%H:%M:%S");
    return formatted.str();
}

void filesystem_rows(Workspace& workspace, const fs::path& directory, std::size_t depth)
{
    std::error_code error;
    std::vector<FileRow> entries;
    for (fs::directory_iterator item{directory, fs::directory_options::skip_permission_denied, error}, end;
         !error && item != end && entries.size() < 500; item.increment(error)) {
        const auto path = item->path();
        if (path.filename().string().starts_with('.')) {
            continue;
        }
        std::error_code type_error;
        const bool is_directory = fs::is_directory(item->symlink_status(type_error));
        entries.push_back({path, depth, is_directory, is_directory && workspace.expanded.contains(path)});
    }
    std::ranges::sort(entries, [](const FileRow& lhs, const FileRow& rhs) {
        if (lhs.directory != rhs.directory) { return lhs.directory; }
        return lhs.path.filename() < rhs.path.filename();
    });
    for (auto& item : entries) {
        if (workspace.files.size() >= 500) { break; }
        workspace.files.push_back(item);
        if (item.expanded && depth < 8) {
            filesystem_rows(workspace, item.path, depth + 1);
        }
    }
}

void rebuild(Workspace& workspace)
{
    workspace.files.clear();
    const bool expanded = workspace.expanded.contains(workspace.root);
    workspace.files.push_back({workspace.root, 0, true, expanded});
    if (expanded) { filesystem_rows(workspace, workspace.root, 1); }
    workspace.file_offset = std::min(workspace.file_offset, workspace.files.size() - 1);
}

std::string label(const fs::path& path)
{
    const auto filename = path.filename();
    return visible_text(filename.empty() ? path.string() : filename.string());
}

class Application {
public:
    Application(SDL_Window* window, SDL_Renderer* renderer, fs::path root)
        : window_{window}, canvas_{renderer}, dashboard_{root}
    {
        for (const std::string name : {"default", "ctf", "malware", "analysis", "sandbox"}) {
            Workspace workspace{};
            workspace.name = name;
            workspace.root = root;
            workspace.directory = root;
            workspace.selected_path = root / "src";
            workspace.expanded = {root, root / "src"};
            rebuild(workspace);
            workspaces_.push_back(std::move(workspace));
        }
        log("BLACKSITE " BLACKSITE_VERSION " initialized");
        open_tab(true);
        log("Loaded workspace: default");
        log("Linux telemetry collector started");
    }

    bool update()
    {
        bool changed = false;
        for (auto& workspace : workspaces_) {
            for (auto& tab : workspace.tabs) {
                for (auto& pane : tab.panes) { changed = pane->pump() || changed; }
            }
        }
        return changed;
    }

    void draw()
    {
        canvas_.fill({0, 0, width, height}, background);
        header();
        if (view_ == View::focus) {
            terminals(focus_box);
        } else {
            sidebar();
            dashboard_.telemetry(canvas_, telemetry_box);
            dashboard_.processes(canvas_, process_box, filter_, selected_process_, process_offset_, filtering_);
            dashboard_.connections(canvas_, connection_box);
            switch (view_) {
            case View::terminal: terminals(terminal_box); break;
            case View::recon: dashboard_.connections(canvas_, terminal_box, connection_offset_); break;
            case View::investigation: investigation(); break;
            case View::debug: dashboard_.processes(canvas_, terminal_box, filter_, selected_process_, process_offset_, filtering_); break;
            case View::sandbox:
                canvas_.panel(terminal_box);
                canvas_.heading(terminal_box, "SANDBOX");
                canvas_.text(terminal_box.x + 20, terminal_box.y + 58, "Isolation controls are pending.", muted);
                break;
            case View::focus: break;
            }
            lower_panels();
        }
        canvas_.line(5, 911, 1666, 911, border);
        canvas_.line(708, 920, 964, 920, rgb(0x204554));
    }

    bool input(const SDL_Event& event)
    {
        if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
            return false;
        }
        switch (event.type) {
        case SDL_EVENT_TEXT_INPUT:
            if (filtering_) {
                if (filter_.size() < 128) { filter_ += event.text.text; process_offset_ = 0; selected_process_ = 0; }
            } else if (auto* pane = visible_pane()) {
                pane->text(event.text.text);
            }
            break;
        case SDL_EVENT_KEY_DOWN:
            return keyboard(event.key.key, event.key.mod);
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            click(event.button.x, event.button.y, event.button.button, event.button.clicks);
            break;
        case SDL_EVENT_MOUSE_BUTTON_UP:
            if (auto* pane = visible_pane()) {
                pane->pointer(event.button.x, event.button.y, event.button.button, false, false);
            }
            break;
        case SDL_EVENT_MOUSE_MOTION:
            if (auto* pane = visible_pane(); pane && contains(pane->area(), event.motion.x, event.motion.y)) {
                pane->pointer(event.motion.x, event.motion.y, 0, false, false);
            }
            break;
        case SDL_EVENT_MOUSE_WHEEL:
            wheel(event.wheel.mouse_x, event.wheel.mouse_y, static_cast<int>(event.wheel.y * 3));
            break;
        default: break;
        }
        return true;
    }

private:
    Workspace& workspace() { return workspaces_[active_workspace_]; }
    Tab* tab()
    {
        auto& state = workspace();
        return state.tabs.empty() ? nullptr : &state.tabs[state.active];
    }
    Pane* visible_pane()
    {
        const auto current = tab();
        return (view_ == View::terminal || view_ == View::focus) && current
            ? current->panes[current->active].get() : nullptr;
    }
    void log(std::string event)
    {
        if (events_.size() == 100) { events_.pop_front(); }
        events_.push_back('[' + timestamp() + "]  " + std::move(event));
    }
    void open_tab(bool identity = false)
    {
        auto& state = workspace();
        if (state.tabs.size() >= 6) { return; }
        Tab item;
        item.panes.push_back(std::make_unique<Pane>(state.directory, identity));
        state.tabs.push_back(std::move(item));
        state.active = state.tabs.size() - 1;
        log("Opened terminal in " + state.name);
    }
    void close_tab(std::size_t index)
    {
        auto& state = workspace();
        if (index >= state.tabs.size()) { return; }
        state.tabs.erase(state.tabs.begin() + static_cast<std::ptrdiff_t>(index));
        if (index < state.active || state.active >= state.tabs.size()) {
            state.active = state.active == 0 ? 0 : state.active - 1;
        }
        log("Closed terminal in " + state.name);
    }
    void split()
    {
        if (!tab()) { open_tab(); }
        auto& current = *tab();
        if (current.panes.size() == 1) {
            current.panes.push_back(std::make_unique<Pane>(workspace().directory));
            current.active = 1;
            log("Opened split pane");
        } else {
            current.panes.erase(current.panes.begin() + static_cast<std::ptrdiff_t>(current.active));
            current.active = 0;
            log("Closed split pane");
        }
    }
    void switch_workspace(std::size_t index)
    {
        active_workspace_ = index;
        if (workspace().tabs.empty()) { open_tab(); }
        dashboard_.set_filesystem(workspace().directory);
        log("Loaded workspace: " + workspace().name);
        if (view_ != View::focus) { view_ = View::terminal; }
    }
    void set_view(View view)
    {
        view_ = view;
        filtering_ = false;
    }

    void header()
    {
        canvas_.line(16, 57, 198, 57, border);
        canvas_.line(198, 58, 463, 58, accent);
        canvas_.line(464, 57, 506, 57, border);
        canvas_.line(506, 57, 540, 14, border);
        canvas_.line(1216, 58, 1655, 58, border);
        const Color mark = amber;
        for (int n = 0; n < 3; ++n) {
            const auto delta = static_cast<float>(n);
            canvas_.line(20 + delta, 42, 40 + delta, 10, mark);
            canvas_.line(43 + delta, 10, 60 + delta, 42, mark);
            canvas_.line(23, 44 + delta, 57, 44 + delta, mark);
        }
        canvas_.line(35, 32, 42, 25, mark);
        canvas_.line(42, 25, 49, 32, mark);
        canvas_.line(49, 32, 42, 39, mark);
        canvas_.line(42, 39, 35, 32, mark);
        canvas_.brand(78, 4, "BLACKSITE");
        canvas_.text(307, 11, "// ADVANCED LINUX SHELL", foreground, 14);
        canvas_.text(307, 29, "/ v" BLACKSITE_VERSION " (C++23)", muted, 14);
        canvas_.panel({522, 14, 679, 42}, rgb(0x060e13));
        const auto active = view_ == View::focus || view_ == View::terminal ? 0U : static_cast<unsigned>(view_) - 1U;
        for (std::size_t i = 0; i < navigation.size(); ++i) {
            const auto x = 543 + static_cast<float>(i) * 129;
            const bool selected = i == active;
            if (selected) { canvas_.panel({x, 21, 126, 27}, accent, accent); }
            else { canvas_.line(x - 7, 23, x - 7, 45, rgb(0x153741)); }
            canvas_.text(x + 11, 25, '[' + std::to_string(i + 1) + "] " + navigation[i],
                         selected ? background : foreground, 14, 123, selected);
        }
        canvas_.line(1233, 40, 1257, 17, accent);
        canvas_.line(1241, 27, 1246, 22, accent);
        const auto& identity = dashboard_.identity();
        canvas_.text(1277, 11, "HOST: " + visible_text(identity.hostname), foreground, 14, 218);
        canvas_.text(1277, 28, "OS: Linux " + identity.architecture, muted, 14, 218);
        canvas_.line(1504, 13, 1504, 46, border);
        const bool loaded = dashboard_.activity() != nullptr;
        canvas_.fill({1528, 25, 9, 9}, loaded ? rgb(0x19e879) : amber);
        canvas_.text(1546, 19, loaded ? "OPERATIONAL" : "STARTING", loaded ? rgb(0x19e879) : amber, 15);
    }

    void folder(float x, float y, bool directory)
    {
        if (directory) {
            canvas_.line(x, y + 3, x + 6, y + 3, cyan);
            canvas_.line(x + 6, y + 3, x + 8, y + 6, cyan);
            canvas_.line(x + 8, y + 6, x + 15, y + 6, cyan);
            canvas_.line(x + 15, y + 6, x + 15, y + 15, cyan);
            canvas_.line(x + 15, y + 15, x, y + 15, cyan);
            canvas_.line(x, y + 15, x, y + 3, cyan);
        } else {
            canvas_.line(x + 2, y + 3, x + 11, y + 3, muted);
            canvas_.line(x + 2, y + 3, x + 2, y + 17, muted);
            canvas_.line(x + 11, y + 3, x + 14, y + 7, muted);
            canvas_.line(x + 14, y + 7, x + 14, y + 17, muted);
            canvas_.line(x + 14, y + 17, x + 2, y + 17, muted);
            canvas_.line(x + 5, y + 10, x + 11, y + 10, muted);
        }
    }

    void sidebar()
    {
        canvas_.panel(workspace_box);
        canvas_.heading(workspace_box, "WORKSPACE");
        for (std::size_t index = 0; index < workspaces_.size(); ++index) {
            const float y = 122 + static_cast<float>(index) * 34;
            if (index == active_workspace_) {
                canvas_.panel({15, y, 250, 31}, rgb(0x09242c), accent);
                canvas_.text(191, y + 5, "[active]", cyan, 14);
            }
            folder(34, y + 7, true);
            canvas_.text(64, y + 4, workspaces_[index].name, index == active_workspace_ ? cyan : foreground, 16);
        }
        canvas_.panel(filesystem_box);
        canvas_.heading(filesystem_box, "FILESYSTEM");
        canvas_.fill({15, 352, 250, 31}, rgb(0x0a1d26));
        canvas_.text(25, 357, visible_text(workspace().directory.string()), foreground, 15, 230);
        canvas_.line(16, 382, 264, 382, border);
        canvas_.clip({14, 386, 251, 323});
        const auto& state = workspace();
        for (std::size_t i = state.file_offset; i < state.files.size() && i - state.file_offset < 13; ++i) {
            const auto& row = state.files[i];
            const float y = 388 + static_cast<float>(i - state.file_offset) * 25;
            const float x = 25 + static_cast<float>(std::min<std::size_t>(row.depth, 7)) * 17;
            if (row.path == state.selected_path) { canvas_.fill({16, y - 1, 248, 24}, rgb(0x07303c)); }
            for (std::size_t n = 0; n < std::min<std::size_t>(row.depth, 7); ++n) {
                const auto rail = 33 + static_cast<float>(n) * 17;
                canvas_.line(rail, y - 1, rail, y + 24, rgb(0x245360));
            }
            if (row.directory) {
                if (row.expanded) {
                    canvas_.line(x - 6, y + 10, x - 2, y + 14, cyan);
                    canvas_.line(x - 2, y + 14, x + 2, y + 10, cyan);
                } else {
                    canvas_.line(x - 5, y + 8, x - 1, y + 12, muted);
                    canvas_.line(x - 1, y + 12, x - 5, y + 16, muted);
                }
            }
            folder(x + 11, y + 4, row.directory);
            canvas_.text(x + 36, y + 2, label(row.path) + (row.directory ? "/" : ""), foreground, 15, 228 - (x - 25));
        }
        canvas_.clip({}, false);
    }

    void terminals(Rect area)
    {
        canvas_.panel(area, rgb(0x050a0d));
        canvas_.line(area.x + 2, area.y + 42, area.x + area.w - 2, area.y + 42, border);
        const auto count = workspace().tabs.size();
        for (std::size_t index = 0; index < count; ++index) {
            const auto x = area.x + 2 + tab_offset(index);
            const bool selected = index == workspace().active;
            canvas_.panel({x, area.y + 1, tab_width(index) - 1, 40}, selected ? rgb(0x0b232c) : panel_fill, selected ? accent : border);
            canvas_.text(x + 12, area.y + 11, index == 0 ? "TERMINAL" : "TERM " + std::to_string(index + 1),
                         selected ? cyan : muted, 16, 88, true);
            canvas_.text(x + tab_width(index) - 33, area.y + 9, "x", muted, 17);
        }
        if (count < 6) {
            const auto x = area.x + 2 + tab_offset(count);
            canvas_.panel({x + 2, area.y + 5, 39, 36}, background, border);
            canvas_.text(x + 15, area.y + 9, "+", foreground, 21);
        }
        if (auto current = tab()) {
            const Rect body{area.x + 4, area.y + 44, area.w - 8, area.h - 50};
            for (std::size_t index = 0; index < current->panes.size(); ++index) {
                const auto pane_width = body.w / static_cast<float>(current->panes.size());
                current->panes[index]->draw(canvas_, {body.x + static_cast<float>(index) * pane_width,
                    body.y, pane_width - 2, body.h}, font_size_, index == current->active);
            }
        } else {
            canvas_.text(area.x + 22, area.y + 68, "Ctrl+T  New terminal", muted, 16);
        }
    }

    void investigation()
    {
        canvas_.panel(terminal_box, panel_fill);
        canvas_.heading(terminal_box, "FILE INVESTIGATION");
        const auto selected = workspace().selected_path;
        const auto x = terminal_box.x + 23, y = terminal_box.y + 53;
        canvas_.text(x, y, visible_text(selected.string()), cyan, 16, terminal_box.w - 46);
        std::error_code error;
        const auto status = fs::symlink_status(selected, error);
        if (error || !fs::is_regular_file(status)) {
            canvas_.text(x, y + 31, "Select a regular file in the filesystem tree.", muted, 16);
            return;
        }
        const auto length = fs::file_size(selected, error);
        if (!error) { canvas_.text(x, y + 28, "Size: " + std::to_string(length) + " bytes", foreground, 15); }
        std::ifstream file{selected, std::ios::binary};
        if (!file) { canvas_.text(x, y + 58, "File could not be read.", amber, 15); return; }
        std::array<unsigned char, 16> buffer{};
        for (unsigned row = 0; row < 24; ++row) {
            file.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
            const auto count = static_cast<std::size_t>(file.gcount());
            if (count == 0) { break; }
            std::ostringstream hex;
            hex << std::hex << std::setfill('0') << std::setw(8) << row * 16 << "  ";
            std::string ascii;
            for (std::size_t i = 0; i < buffer.size(); ++i) {
                if (i < count) {
                    hex << std::setw(2) << static_cast<unsigned>(buffer[i]) << ' ';
                    ascii += buffer[i] >= 32 && buffer[i] < 127 ? static_cast<char>(buffer[i]) : '.';
                } else { hex << "   "; }
            }
            canvas_.text(x, y + 57 + static_cast<float>(row) * 20, hex.str() + "   | " + ascii, foreground, 15);
        }
    }

    void lower_panels()
    {
        canvas_.panel(event_box);
        canvas_.heading(event_box, "EVENT LOG");
        const auto count = std::min<std::size_t>(5, events_.size());
        for (std::size_t i = 0; i < count; ++i) {
            const auto& row = events_[events_.size() - count + i];
            const auto y = event_box.y + 43 + static_cast<float>(i) * 20;
            canvas_.text(event_box.x + 21, y, row.substr(0, 10), muted, 15);
            canvas_.text(event_box.x + 131, y, "INFO", cyan, 15);
            canvas_.text(event_box.x + 194, y, row.substr(12), foreground, 15, event_box.w - 218);
        }

        canvas_.panel(key_box);
        canvas_.heading(key_box, "KEYBINDS");
        constexpr std::array keys{"F1", "F2", "F3", "F4", "F5", "F8", "Ctrl + T", "Ctrl + W",
                                  "Ctrl + \\", "Ctrl + +/-", "Ctrl + Q", "F11"};
        constexpr std::array actions{"Focus", "Command Center", "Investigation", "Process Monitor",
             "Network Monitor", "Next Workspace", "New Tab", "Close Tab", "Split Pane", "Terminal Type",
             "Quit", "Fullscreen"};
        const std::array starts{key_box.x + 25, key_box.x + 273, key_box.x + 520};
        for (int i = 1; i < 3; ++i) {
            canvas_.line(starts[static_cast<std::size_t>(i)] - 17, key_box.y + 45,
                         starts[static_cast<std::size_t>(i)] - 17, key_box.y + 149, border);
        }
        for (std::size_t i = 0; i < keys.size(); ++i) {
            const auto col = i / 4;
            const float x = starts[col], y = key_box.y + 45 + static_cast<float>(i % 4) * 25;
            const float gap = col == 0 ? 53.0F : col == 1 ? 96.0F : 110.0F;
            canvas_.fill({x - 4, y - 1, static_cast<float>(std::string_view{keys[i]}.size()) * 8.5F + 8, 21},
                         rgb(0x09242d));
            canvas_.text(x, y, keys[i], cyan, 14, 105, true);
            canvas_.text(x + gap, y, actions[i], foreground, 14, 155);
        }
    }

    bool keyboard(SDL_Keycode key, SDL_Keymod modifier)
    {
        const bool control = (modifier & SDL_KMOD_CTRL) != 0;
        const bool shift = (modifier & SDL_KMOD_SHIFT) != 0;
        if ((modifier & SDL_KMOD_ALT) != 0 && key >= SDLK_1 && key <= SDLK_5) {
            constexpr std::array views{View::terminal, View::recon, View::investigation, View::debug, View::sandbox};
            set_view(views[static_cast<std::size_t>(key - SDLK_1)]);
            return true;
        }
        if (control && key == SDLK_Q) { return false; }
        if (control && key == SDLK_T) { open_tab(); set_view(View::terminal); return true; }
        if (control && key == SDLK_W) { close_tab(workspace().active); return true; }
        if (control && key == SDLK_BACKSLASH) { split(); return true; }
        if (control && (key == SDLK_EQUALS || key == SDLK_PLUS || key == SDLK_MINUS)) {
            font_size_ = std::clamp(font_size_ + (key == SDLK_MINUS ? -1 : 1), 11, 27);
            return true;
        }
        if (control && shift && (key == SDLK_C || key == SDLK_V)) {
            if (auto* pane = visible_pane()) {
                if (key == SDLK_C) { pane->copy(); } else { pane->paste(); }
            }
            return true;
        }
        if (shift && (key == SDLK_PAGEUP || key == SDLK_PAGEDOWN)) {
            if (auto* pane = visible_pane()) { pane->scroll(key == SDLK_PAGEUP ? 15 : -15); }
            return true;
        }
        switch (key) {
        case SDLK_F1: set_view(View::focus); return true;
        case SDLK_F2: set_view(View::terminal); return true;
        case SDLK_F3: set_view(View::investigation); return true;
        case SDLK_F4: set_view(View::debug); return true;
        case SDLK_F5: set_view(View::recon); return true;
        case SDLK_F8: switch_workspace((active_workspace_ + 1) % workspaces_.size()); return true;
        case SDLK_F11:
            fullscreen_ = !fullscreen_;
            SDL_SetWindowFullscreen(window_, fullscreen_);
            return true;
        default: break;
        }
        if (filtering_) {
            if (key == SDLK_ESCAPE || key == SDLK_RETURN) { filtering_ = false; }
            if (key == SDLK_BACKSPACE && !filter_.empty()) {
                unsigned char character{};
                do {
                    character = static_cast<unsigned char>(filter_.back());
                    filter_.pop_back();
                } while (!filter_.empty() && (character & 0xc0U) == 0x80U);
            }
            return true;
        }
        if (view_ == View::debug && key == SDLK_F) { filtering_ = true; return true; }
        if (view_ == View::recon && key == SDLK_N) { dashboard_.refresh(); log("Requested socket refresh"); return true; }
        if (auto pane = visible_pane(); pane && ((control || (modifier & SDL_KMOD_ALT) != 0)
                 || key < 32 || key == SDLK_DELETE || (key & SDLK_SCANCODE_MASK) != 0)) {
            pane->key(key, modifier);
        }
        return true;
    }

    void click(float x, float y, int button, unsigned clicks)
    {
        if (y >= 19 && y < 54 && x >= 541 && x < 1190 && button == SDL_BUTTON_LEFT) {
            constexpr std::array views{View::terminal, View::recon, View::investigation, View::debug, View::sandbox};
            set_view(views[std::min<std::size_t>(4, static_cast<std::size_t>((x - 541) / 129))]);
            return;
        }
        if (view_ != View::focus && contains(workspace_box, x, y) && y >= 122 && button == SDL_BUTTON_LEFT) {
            const auto index = static_cast<std::size_t>((y - 122) / 34);
            if (index < workspaces_.size()) { switch_workspace(index); }
            return;
        }
        if (view_ != View::focus && contains(filesystem_box, x, y) && y >= 388 && button == SDL_BUTTON_LEFT) {
            auto& current = workspace();
            const auto index = current.file_offset + static_cast<std::size_t>((y - 388) / 25);
            if (index >= current.files.size()) { return; }
            const auto row = current.files[index];
            current.selected_path = row.path;
            if (row.directory) {
                if (!current.expanded.erase(row.path)) { current.expanded.insert(row.path); }
                current.directory = row.path;
                dashboard_.set_filesystem(row.path);
                rebuild(current);
            } else if (clicks >= 2) { set_view(View::investigation); log("Opened file: " + label(row.path)); }
            return;
        }
        const Rect process_area = view_ == View::debug && contains(terminal_box, x, y) ? terminal_box : process_box;
        if (view_ != View::focus && contains(process_area, x, y) && button == SDL_BUTTON_LEFT) {
            if (x > process_area.x + process_area.w - 105 && y < process_area.y + 37) {
                filtering_ = !filtering_;
            } else if (y >= process_area.y + 68) {
                selected_process_ = process_offset_ + static_cast<std::size_t>((y - process_area.y - 68) / 23);
            }
            return;
        }
        if (view_ != View::focus && (contains(connection_box, x, y)
                || (view_ == View::recon && contains(terminal_box, x, y))) && button == SDL_BUTTON_LEFT) {
            dashboard_.refresh();
            return;
        }
        if (view_ != View::terminal && view_ != View::focus) { return; }
        const auto area = view_ == View::focus ? focus_box : terminal_box;
        if (!contains(area, x, y)) { return; }
        if (button == SDL_BUTTON_LEFT && y <= area.y + 42) {
            const auto relative = x - area.x - 2;
            const auto count = workspace().tabs.size();
            for (std::size_t index = 0; index < count; ++index) {
                if (relative >= tab_offset(index) && relative < tab_offset(index + 1)) {
                    if (relative - tab_offset(index) > tab_width(index) - 39) { close_tab(index); }
                    else { workspace().active = index; }
                    return;
                }
            }
            if (relative >= tab_offset(count) && relative < tab_offset(count) + 42) { open_tab(); }
            return;
        }
        if (auto current = tab()) {
            for (std::size_t index = 0; index < current->panes.size(); ++index) {
                auto& pane = current->panes[index];
                if (contains(pane->area(), x, y)) {
                    current->active = index;
                    if (button == SDL_BUTTON_RIGHT) { pane->paste(); }
                    else { pane->pointer(x, y, button, true, (SDL_GetModState() & SDL_KMOD_SHIFT) != 0); }
                    return;
                }
            }
        }
    }

    void wheel(float x, float y, int lines)
    {
        const auto next = [lines](std::size_t value, std::size_t maximum) {
            return static_cast<std::size_t>(std::clamp(static_cast<int>(value) - lines, 0, static_cast<int>(maximum)));
        };
        if (view_ != View::focus && contains(filesystem_box, x, y)) {
            auto& current = workspace();
            current.file_offset = next(current.file_offset, current.files.size() > 13 ? current.files.size() - 13 : 0);
        } else if (view_ != View::focus && (contains(process_box, x, y)
                   || (view_ == View::debug && contains(terminal_box, x, y)))) {
            const auto data = dashboard_.activity();
            process_offset_ = next(process_offset_, data && !data->processes.empty() ? data->processes.size() - 1 : 0);
        } else if (view_ == View::recon && contains(terminal_box, x, y)) {
            const auto data = dashboard_.activity();
            connection_offset_ = next(connection_offset_, data && !data->connections.empty() ? data->connections.size() - 1 : 0);
        } else if (auto* pane = visible_pane(); pane && contains(pane->area(), x, y)) {
            pane->scroll(lines);
        }
    }

    SDL_Window* window_;
    Canvas canvas_;
    Dashboard dashboard_;
    std::vector<Workspace> workspaces_;
    std::deque<std::string> events_;
    std::string filter_;
    std::size_t active_workspace_{};
    std::size_t selected_process_{};
    std::size_t process_offset_{};
    std::size_t connection_offset_{};
    View view_{View::terminal};
    int font_size_{16};
    bool filtering_{false};
    bool fullscreen_{false};
};

}  // namespace
}  // namespace workstation

int run_workstation(int argc, char** argv)
{
    using namespace workstation;
    const bool capture = argc == 2 && std::string_view{argv[0]} == "--snapshot";
    if (argc != 0 && !capture) {
        std::cerr << "blacksite: usage: blacksite --gui [--snapshot output.bmp]\n";
        return 2;
    }
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::cerr << "blacksite: SDL video: " << SDL_GetError() << '\n';
        return 1;
    }
    struct Video { ~Video() { SDL_Quit(); } } video;
    const std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window{
        SDL_CreateWindow("BLACKSITE", width, height, SDL_WINDOW_RESIZABLE), &SDL_DestroyWindow};
    if (!window) {
        std::cerr << "blacksite: window: " << SDL_GetError() << '\n';
        return 1;
    }
    const char* driver = SDL_GetHint(SDL_HINT_RENDER_DRIVER);
    const std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)> renderer{
        SDL_CreateRenderer(window.get(), driver && *driver ? driver : "opengl"), &SDL_DestroyRenderer};
    if (!renderer || !SDL_SetRenderLogicalPresentation(renderer.get(), width, height,
                                                       SDL_LOGICAL_PRESENTATION_LETTERBOX)) {
        std::cerr << "blacksite: OpenGL renderer: " << SDL_GetError() << '\n';
        return 1;
    }
    SDL_SetWindowMinimumSize(window.get(), 836, 470);
    SDL_StartTextInput(window.get());
    try {
        Application application{window.get(), renderer.get(), std::filesystem::current_path()};
        const auto start = std::chrono::steady_clock::now();
        bool running = true;
        auto next_refresh = start;
        while (running) {
            SDL_Event event{};
            bool dirty = false;
            while (SDL_PollEvent(&event)) {
                SDL_ConvertEventToRenderCoordinates(renderer.get(), &event);
                running = application.input(event) && running;
                dirty = true;
            }
            const auto now = std::chrono::steady_clock::now();
            dirty = application.update() || dirty || now >= next_refresh;
            const bool take_snapshot = capture && now - start >= 1600ms;
            if (dirty || take_snapshot) {
                application.draw();
                next_refresh = now + 250ms;
            }
            if (take_snapshot) {
                const std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> surface{
                    SDL_RenderReadPixels(renderer.get(), nullptr), &SDL_DestroySurface};
                if (!surface || !SDL_SaveBMP(surface.get(), argv[1])) {
                    std::cerr << "blacksite: screenshot: " << SDL_GetError() << '\n';
                    return 1;
                }
                break;
            }
            if (dirty) { SDL_RenderPresent(renderer.get()); }
            SDL_Delay(16);
        }
    } catch (const std::exception& error) {
        std::cerr << "blacksite: workstation: " << error.what() << '\n';
        return 1;
    }
    return 0;
}

}  // namespace blacksite::ui
