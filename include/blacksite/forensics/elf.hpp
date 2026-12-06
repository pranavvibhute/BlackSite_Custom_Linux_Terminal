#pragma once

#include "blacksite/forensics/file.hpp"

#include <optional>

namespace blacksite::forensics {

struct ElfSegment {
    unsigned type, flags;
    std::uint64_t offset, address, file_size, memory_size, alignment;
};

struct ElfSection {
    std::string name;
    unsigned type;
    std::uint64_t flags, offset, address, size, entry_size;
    unsigned link;
};

struct ElfSymbol {
    std::string name;
    std::uint64_t value, size;
    unsigned section, bind, type, visibility;
    bool dynamic;
};

struct ElfInfo {
    bool is64{}, little_endian{};
    unsigned type{}, machine{};
    std::uint64_t entry{};
    std::vector<ElfSegment> segments;
    std::vector<ElfSection> sections;
    std::vector<ElfSymbol> symbols;
    std::vector<std::string> dependencies;
    std::optional<std::string> interpreter;
    std::optional<bool> nx;
    bool dynamic{}, pie{}, relro{}, bind_now{}, canary{}, symbol_table{}, symbols_truncated{};
};

std::expected<ElfInfo, std::string> parse_elf(const File& file);
std::string_view elf_machine(unsigned machine);
std::string_view elf_type(unsigned type);
std::string_view segment_type(unsigned type);
std::string_view section_type(unsigned type);

}  // namespace blacksite::forensics
