#pragma once

#include "blacksite/core/unique_fd.hpp"
#include <string_view>

namespace blacksite::extension {

class Recording {
public:
    explicit Recording(const char* path);
    bool append(std::string_view bytes) const;
private:
    core::UniqueFd file_;
};

int replay(const char* path);

}  // namespace blacksite::extension
