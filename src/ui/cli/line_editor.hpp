#pragma once

#include <optional>
#include <string>
#include <vector>

namespace blacksite::ui {

std::string terminal_prompt();

class LineEditor {
public:
    LineEditor();
    std::optional<std::string> read_line();

private:
    void remember(const std::string& line);
    std::vector<std::string> history_;
    std::string history_path_;
};

}  // namespace blacksite::ui
