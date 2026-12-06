#pragma once

#include "blacksite/core/unique_fd.hpp"

#include <array>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace blacksite::forensics {

struct FileMetadata {
    std::uint64_t size;
    unsigned mode;
    unsigned uid;
    unsigned gid;
    std::int64_t modified;
};

class File {
public:
    static std::expected<File, std::string> open(const std::filesystem::path& path);
    [[nodiscard]] const FileMetadata& metadata() const noexcept { return metadata_; }

    // Read exactly the requested range. Every offset is relative to the opened descriptor.
    [[nodiscard]] std::expected<void, std::string> read(std::uint64_t offset,
                                                       std::span<std::uint8_t> bytes) const;
private:
    File(core::UniqueFd fd, FileMetadata metadata) : fd_{std::move(fd)}, metadata_{metadata} {}
    core::UniqueFd fd_;
    FileMetadata metadata_;
};

std::string_view signature(std::span<const std::uint8_t> bytes);
std::expected<std::string, std::string> calculate_hash(const File& file, std::string_view algorithm);

struct Entropy {
    double total{};
    std::vector<double> blocks;
    bool truncated{};
};

std::expected<Entropy, std::string> calculate_entropy(const File& file, std::uint64_t block_size = 0);

struct StringMatch {
    std::uint64_t offset;
    std::uint64_t length;
    std::string text;
};

std::expected<std::vector<StringMatch>, std::string> find_strings(const File& file, std::size_t minimum,
                                                              std::size_t limit);

}  // namespace blacksite::forensics
