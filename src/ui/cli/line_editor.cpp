#include "line_editor.hpp"
#include "blacksite/core/unique_fd.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdlib>
#include <clocale>
#include <cwchar>
#include <filesystem>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <iostream>
#include <poll.h>
#include <set>
#include <string_view>
#include <termios.h>
#include <unistd.h>

namespace blacksite::ui {
namespace {

int terminal_columns()
{
    winsize dimensions{};
    return ::ioctl(STDIN_FILENO, TIOCGWINSZ, &dimensions) == 0 && dimensions.ws_col > 0 ? dimensions.ws_col : 80;
}

int display_width(std::string_view value)
{
    int columns = 0;
    std::mbstate_t state{};
    for (std::size_t index = 0; index < value.size();) {
        if (value[index] == '\x1b' && index + 1 < value.size() && value[index + 1] == '[') {
            index += 2;
            while (index < value.size() && !(value[index] >= '@' && value[index] <= '~')) { ++index; }
            if (index < value.size()) { ++index; }
            continue;
        }
        wchar_t character{};
        const auto count = std::mbrtowc(&character, value.data() + index, value.size() - index, &state);
        if (count == static_cast<std::size_t>(-1) || count == static_cast<std::size_t>(-2) || count == 0) {
            state = {};
            columns += static_cast<unsigned char>(value[index]) >= 32 ? 1 : 0;
            ++index;
        } else {
            columns += std::max(0, ::wcwidth(character));
            index += count;
        }
    }
    return columns;
}


constexpr std::size_t history_limit = 500;
constexpr std::size_t history_read_limit = 256 * 1024;
}  // namespace

std::string terminal_prompt()
{
    if (!std::getenv("BLACKSITE_COLOR_PROMPT")) {
        return "blacksite$ ";
    }
    std::array<char, 256> hostname{};
    ::gethostname(hostname.data(), hostname.size() - 1);
    const char* user = std::getenv("USER");
    std::error_code error;
    auto directory = std::filesystem::current_path(error).string();
    if (const char* home = std::getenv("HOME"); home && *home) {
        const std::string_view prefix{home};
        if (directory == prefix || (directory.starts_with(prefix) && directory[prefix.size()] == '/')) {
            directory.replace(0, prefix.size(), "~");
        }
    }
    const auto printable = [](std::string text) {
        std::ranges::replace_if(text, [](unsigned char byte) { return byte < 32 || byte == 127; }, '?');
        return text;
    };
    const auto limit = static_cast<std::size_t>(std::clamp(terminal_columns() - 32, 8, 47));
    if (directory.size() > limit) {
        const auto begin = directory.find('/', directory.size() - limit + 3);
        if (begin != directory.npos && begin + 1 < directory.size()) {
            directory = "..." + directory.substr(begin);
        } else {
            auto boundary = directory.size() - limit + 3;
            while (boundary < directory.size() && (static_cast<unsigned char>(directory[boundary]) & 0xc0U) == 0x80U) {
                ++boundary;
            }
            directory = "..." + directory.substr(boundary);
        }
    }
    return "\x1b[38;2;128;255;107m" + printable(user ? user : "user") + '@' + printable(hostname.data())
        + "\x1b[0m:\x1b[38;2;50;174;255m" + printable(directory) + "\x1b[0m$ ";
}

namespace {

class TerminalMode {
public:
    TerminalMode()
    {
        if (::tcgetattr(STDIN_FILENO, &saved_) != 0) {
            return;
        }
        auto mode = saved_;
        mode.c_lflag &= ~(static_cast<tcflag_t>(ICANON | ECHO));
        mode.c_cc[VMIN] = 1;
        mode.c_cc[VTIME] = 0;
        active = ::tcsetattr(STDIN_FILENO, TCSANOW, &mode) == 0;
    }

    ~TerminalMode()
    {
        if (active) {
            ::tcsetattr(STDIN_FILENO, TCSANOW, &saved_);
        }
    }

    TerminalMode(const TerminalMode&) = delete;
    TerminalMode& operator=(const TerminalMode&) = delete;
    bool active{false};

private:
    termios saved_{};
};

void collect(std::set<std::string>& matches, const std::filesystem::path& directory,
             std::string_view prefix, bool executable_only)
{
    std::error_code error;
    std::filesystem::directory_iterator files{directory, error};
    for (const auto end = std::filesystem::directory_iterator{}; !error && files != end; files.increment(error)) {
        const auto name = files->path().filename().string();
        if (!name.starts_with(prefix) || (name.starts_with('.') && !prefix.starts_with('.'))) {
            continue;
        }
        std::error_code type_error;
        const bool directory_entry = files->is_directory(type_error);
        if (executable_only && (directory_entry || ::access(files->path().c_str(), X_OK) != 0)) {
            continue;
        }
        matches.insert(directory_entry ? name + '/' : name);
    }
}

void complete(std::string& line)
{
    const auto delimiter = line.find_last_of(" \t|;&<>");
    const auto start = delimiter == line.npos ? 0 : delimiter + 1;
    const std::string_view word{line.data() + start, line.size() - start};
    if (word.find_first_of("\\\"'") != word.npos) {
        return;
    }
    const auto slash = word.rfind('/');
    const auto prefix = slash == word.npos ? word : word.substr(slash + 1);
    std::set<std::string> matches;
    if (start == 0 && slash == word.npos) {
        for (const std::string_view builtin : {"cd", "pwd", "exit", "help", "export", "unset", "jobs", "fg", "bg",
                                               "sysinfo", "telemetry", "proc", "profile", "net"}) {
            if (builtin.starts_with(prefix)) {
                matches.emplace(builtin);
            }
        }
#ifdef BLACKSITE_HAS_FORENSICS
        for (const std::string_view builtin : {"inspect", "hex", "strings", "hash", "entropy", "elf", "checksec", "report"}) {
            if (builtin.starts_with(prefix)) { matches.emplace(builtin); }
        }
#endif
#ifdef BLACKSITE_HAS_DEBUGGER
        for (const std::string_view builtin : {"debug", "trace"}) {
            if (builtin.starts_with(prefix)) { matches.emplace(builtin); }
        }
#endif
#ifdef BLACKSITE_HAS_SANDBOX
        if (std::string_view{"sandbox"}.starts_with(prefix)) { matches.emplace("sandbox"); }
#endif
        if (const char* path = std::getenv("PATH")) {
            std::string_view remaining{path};
            for (;;) {
                const auto colon = remaining.find(':');
                const auto directory = remaining.substr(0, colon);
                collect(matches, directory.empty() ? std::filesystem::path{"."} : std::filesystem::path{directory},
                        prefix, true);
                if (colon == remaining.npos) {
                    break;
                }
                remaining.remove_prefix(colon + 1);
            }
        }
    } else {
        collect(matches, slash == word.npos ? std::filesystem::path{"."}
                                          : std::filesystem::path{word.substr(0, slash + 1)}, prefix, false);
    }
    if (matches.empty()) {
        return;
    }
    const auto& first = *matches.begin();
    const auto& last = *matches.rbegin();
    const auto common = static_cast<std::size_t>(std::mismatch(first.begin(), first.end(), last.begin(), last.end()).first
                                                - first.begin());
    std::string suffix;
    for (const auto character : std::string_view{first}.substr(prefix.size(), common - prefix.size())) {
        if (std::string_view{" \t\\\"'|;&<>()*?$#~"}.contains(character)) {
            suffix += '\\';
        }
        suffix += character;
    }
    if (matches.size() == 1 && !first.ends_with('/')) {
        suffix += ' ';
    } else if (suffix.empty()) {
        std::cerr << '\n';
        for (const auto& match : matches) {
            std::cerr << match << "  ";
        }
        std::cerr << '\n';
    }
    line += suffix;
}

core::UniqueFd open_history(const std::string& path, int flags)
{
    if (path.empty()) {
        return {};
    }
    core::UniqueFd fd{::open(path.c_str(), flags | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK, 0600)};
    struct stat metadata {};
    if (!fd || ::fstat(fd.get(), &metadata) < 0 || !S_ISREG(metadata.st_mode)
        || metadata.st_uid != ::geteuid() || (metadata.st_mode & (S_IRWXG | S_IRWXO)) != 0) {
        return {};
    }
    return fd;
}

}  // namespace

LineEditor::LineEditor()
{
    std::setlocale(LC_CTYPE, "");
    if (const char* configured = std::getenv("BLACKSITE_HISTORY")) {
        history_path_ = configured;
    } else if (const char* home = std::getenv("HOME"); home && *home) {
        history_path_ = std::string{home} + "/.blacksite_history";
    }
    const auto file = open_history(history_path_, O_RDONLY);
    if (!file) {
        return;
    }
    const auto size = ::lseek(file.get(), 0, SEEK_END);
    if (size < 0) {
        return;
    }
    const auto start = std::max(off_t{0}, size - static_cast<off_t>(history_read_limit));
    if (::lseek(file.get(), start, SEEK_SET) < 0) {
        return;
    }
    std::string data(static_cast<std::size_t>(size - start), '\0');
    std::size_t received = 0;
    while (received < data.size()) {
        const auto count = ::read(file.get(), data.data() + received, data.size() - received);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            break;
        }
        received += static_cast<std::size_t>(count);
    }
    data.resize(received);
    auto offset = start == 0 ? 0 : data.find('\n');
    if (start > 0 && offset != data.npos) {
        ++offset;
    }
    while (offset != data.npos) {
        const auto end = data.find('\n', offset);
        if (end == data.npos) {
            break;
        }
        if (end > offset) {
            if (history_.size() == history_limit) {
                history_.erase(history_.begin());
            }
            history_.push_back(data.substr(offset, end - offset));
        }
        offset = end + 1;
    }
}

void LineEditor::remember(const std::string& line)
{
    if (line.empty() || (!history_.empty() && history_.back() == line)) {
        return;
    }
    if (history_.size() == history_limit) {
        history_.erase(history_.begin());
    }
    history_.push_back(line);
    const auto file = open_history(history_path_, O_WRONLY | O_CREAT | O_APPEND);
    if (file) {
        const std::string record = line + '\n';
        ssize_t written{};
        do {
            written = ::write(file.get(), record.data(), record.size());
        } while (written < 0 && errno == EINTR);
    }
}

std::optional<std::string> LineEditor::read_line()
{
    const auto prompt = terminal_prompt();
    TerminalMode mode;
    std::cerr << prompt << std::flush;
    if (!mode.active) {
        std::string line;
        return std::getline(std::cin, line) ? std::optional{std::move(line)} : std::nullopt;
    }
    std::string line;
    std::string draft;
    int displayed_width = display_width(prompt);
    auto position = history_.size();
    for (;;) {
        char key{};
        const auto count = ::read(STDIN_FILENO, &key, 1);
        if (count < 0 && errno == EINTR) {
            std::cerr << '\n';
            return std::string{};
        }
        if (count != 1 || (key == 4 && line.empty())) {
            std::cerr << '\n';
            return std::nullopt;
        }
        if (key == '\n' || key == '\r') {
            std::cerr << '\n';
            remember(line);
            return line;
        }
        if (key == '\t') {
            complete(line);
        } else if (key == 127 || key == 8) {
            if (!line.empty()) {
                do {
                    key = line.back();
                    line.pop_back();
                } while (!line.empty() && (static_cast<unsigned char>(key) & 0xc0U) == 0x80U);
            }
        } else if (key == 18) {
            const auto match = std::find_if(history_.rbegin(), history_.rend(), [&](const auto& entry) {
                return entry != line && entry.find(line) != entry.npos;
            });
            if (match != history_.rend()) {
                line = *match;
            }
        } else if (key == 21) {
            line.clear();
        } else if (key == 27) {
            char sequence[2]{};
            pollfd input{STDIN_FILENO, POLLIN, 0};
            if (::poll(&input, 1, 40) == 1 && ::read(STDIN_FILENO, &sequence[0], 1) == 1 && sequence[0] == '['
                && ::poll(&input, 1, 40) == 1 && ::read(STDIN_FILENO, &sequence[1], 1) == 1) {
                if (sequence[1] == 'A' && position > 0) {
                    if (position == history_.size()) {
                        draft = line;
                    }
                    line = history_[--position];
                } else if (sequence[1] == 'B' && position < history_.size()) {
                    ++position;
                    line = position == history_.size() ? draft : history_[position];
                }
            }
        } else if (static_cast<unsigned char>(key) >= 32) {
            line += key;
        }
        const auto rows_up = std::max(0, displayed_width - 1) / terminal_columns();
        std::string redraw = "\r";
        if (rows_up != 0) { redraw += "\x1b[" + std::to_string(rows_up) + 'A'; }
        redraw += "\x1b[J";
        redraw += prompt;
        redraw += line;
        std::cerr << redraw << std::flush;
        displayed_width = display_width(prompt) + display_width(line);
    }
}

}  // namespace blacksite::ui
