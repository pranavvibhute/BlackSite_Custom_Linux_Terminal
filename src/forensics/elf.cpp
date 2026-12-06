#include "blacksite/forensics/elf.hpp"

#include <algorithm>
#include <elf.h>
#include <stdexcept>

namespace blacksite::forensics {
namespace {

using Bytes = std::span<const std::uint8_t>;
constexpr std::uint64_t table_limit = 65536;
constexpr std::uint64_t string_limit = 64 * 1024 * 1024;
constexpr std::uint64_t symbol_limit = 250000;

struct FormatError : std::runtime_error { using std::runtime_error::runtime_error; };

struct Reader {
    const File& file;
    bool little{true};
    bool wide{true};

    std::vector<std::uint8_t> bytes(std::uint64_t offset, std::uint64_t length) const
    {
        if (!range(offset, length) || length > string_limit) { throw FormatError("invalid ELF file range"); }
        std::vector<std::uint8_t> result(static_cast<std::size_t>(length));
        if (auto read = file.read(offset, result); !read) { throw FormatError(read.error()); }
        return result;
    }

    bool range(std::uint64_t offset, std::uint64_t size) const
    {
        return offset <= file.metadata().size && size <= file.metadata().size - offset;
    }

    std::uint64_t u(Bytes data, std::size_t pos, std::size_t count) const
    {
        if (pos > data.size() || count > data.size() - pos) { throw FormatError("truncated ELF record"); }
        std::uint64_t value = 0;
        for (std::size_t i = 0; i < count; ++i) {
            value = (value << 8) | data[pos + (little ? count - i - 1 : i)];
        }
        return value;
    }

    unsigned word(Bytes data, std::size_t pos, std::size_t count = 4) const
    {
        return static_cast<unsigned>(u(data, pos, count));
    }

    std::uint64_t address(Bytes data, std::size_t pos) const { return u(data, pos, wide ? 8 : 4); }

    void table(std::uint64_t offset, std::uint64_t count, std::uint64_t step, std::uint64_t minimum) const
    {
        if (count != 0 && (offset == 0 || count > table_limit || step < minimum
                           || !range(offset, count * step))) {
            throw FormatError("invalid or unsupported ELF header table");
        }
    }
};

std::string name_at(Bytes bytes, std::uint64_t offset)
{
    if (offset >= bytes.size()) { return {}; }
    const auto field = bytes.subspan(static_cast<std::size_t>(offset));
    const auto terminator = std::ranges::find(field.first(std::min<std::size_t>(field.size(), 4096)), std::uint8_t{0});
    const auto size = static_cast<std::size_t>(terminator - field.begin());
    if (size == 4096 || size == field.size()) { return {}; }
    return {reinterpret_cast<const char*>(field.data()), size};
}

ElfSection section(const Reader& reader, Bytes row)
{
    return {{}, reader.word(row, 4), reader.address(row, 8),
        reader.address(row, reader.wide ? 24 : 16), reader.address(row, reader.wide ? 16 : 12),
        reader.address(row, reader.wide ? 32 : 20), reader.address(row, reader.wide ? 56 : 36),
        reader.word(row, reader.wide ? 40 : 24)};
}

ElfSegment segment(const Reader& reader, Bytes row)
{
    return {reader.word(row, 0), reader.word(row, reader.wide ? 4 : 24),
        reader.address(row, reader.wide ? 8 : 4), reader.address(row, reader.wide ? 16 : 8),
        reader.address(row, reader.wide ? 32 : 16), reader.address(row, reader.wide ? 40 : 20),
        reader.address(row, reader.wide ? 48 : 28)};
}

std::optional<std::uint64_t> virtual_offset(const ElfInfo& info, std::uint64_t address, std::uint64_t length)
{
    for (const auto& row : info.segments) {
        if (row.type != PT_LOAD || address < row.address) { continue; }
        const auto delta = address - row.address;
        if (delta <= row.file_size && length <= row.file_size - delta) { return row.offset + delta; }
    }
    return std::nullopt;
}

void dynamic(const Reader& reader, const ElfSegment& segment, ElfInfo& info)
{
    info.dynamic = true;
    const std::uint64_t width = reader.wide ? 8 : 4;
    if (segment.file_size % (width * 2) != 0 || segment.file_size / (width * 2) > table_limit) {
        throw FormatError("invalid ELF dynamic table size");
    }
    std::vector<std::uint64_t> needed;
    std::optional<std::uint64_t> address;
    std::uint64_t size = 0;
    const auto table = reader.bytes(segment.offset, segment.file_size);
    for (std::size_t index = 0; index < table.size(); index += static_cast<std::size_t>(width * 2)) {
        const auto tag = reader.u(table, index, static_cast<std::size_t>(width));
        const auto value = reader.u(table, index + static_cast<std::size_t>(width), static_cast<std::size_t>(width));
        if (tag == DT_NULL) { break; }
        switch (tag) {
        case DT_NEEDED: needed.push_back(value); break;
        case DT_STRTAB: address = value; break;
        case DT_STRSZ: size = value; break;
        case DT_BIND_NOW: info.bind_now = true; break;
        case DT_FLAGS: info.bind_now |= (value & DF_BIND_NOW) != 0; break;
        case DT_FLAGS_1:
            info.bind_now |= (value & DF_1_NOW) != 0;
            info.pie |= info.type == ET_DYN && (value & DF_1_PIE) != 0;
            break;
        default: break;
        }
    }
    if (needed.empty()) { return; }
    const auto offset = address ? virtual_offset(info, *address, size) : std::nullopt;
    if (!offset || size == 0) { throw FormatError("ELF dependency string table is not file-backed"); }
    const auto strings = reader.bytes(*offset, size);
    for (const auto index : needed) {
        auto name = name_at(strings, index);
        if (name.empty()) { throw FormatError("invalid ELF dependency name"); }
        info.dependencies.push_back(std::move(name));
    }
}

void symbols(const Reader& reader, ElfInfo& info)
{
    const std::uint64_t minimum = reader.wide ? 24 : 16;
    std::uint64_t visited = 0;
    std::size_t names_used = 0;
    constexpr std::size_t names_budget = 16 * 1024 * 1024;
    // Inspect dynamic symbols first so a large regular table cannot hide import evidence.
    for (const auto wanted : {SHT_DYNSYM, SHT_SYMTAB}) {
        for (const auto& row : info.sections) {
            if (row.type != static_cast<unsigned>(wanted)) { continue; }
            info.symbol_table |= row.type == SHT_SYMTAB;
            if (row.entry_size < minimum || row.size % row.entry_size != 0 || row.link >= info.sections.size()
                || info.sections[row.link].type != SHT_STRTAB) {
                throw FormatError("invalid ELF symbol table");
            }
            if (visited >= symbol_limit) { info.symbols_truncated = true; continue; }
            const auto& string_table = info.sections[row.link];
            const auto strings = reader.bytes(string_table.offset, string_table.size);
            const auto count = std::min(row.size / row.entry_size, symbol_limit - visited);
            info.symbols_truncated |= count < row.size / row.entry_size;
            for (std::uint64_t first = 0; first < count;) {
                // Bound each read even if a malformed entry declares a large stride.
                const auto batch = std::min(count - first, std::max<std::uint64_t>(1, 65536 / row.entry_size));
                const auto bytes = reader.bytes(row.offset + first * row.entry_size,
                                                (batch - 1) * row.entry_size + minimum);
                for (std::uint64_t index = 0; index < batch; ++index) {
                    const auto data = Bytes{bytes}.subspan(static_cast<std::size_t>(index * row.entry_size),
                                                           static_cast<std::size_t>(minimum));
                    const auto name_offset = reader.word(data, 0);
                    if (name_offset == 0) { continue; }
                    auto name = name_at(strings, name_offset);
                    if (name.empty()) { continue; }
                    if (name.size() > names_budget - names_used) {
                        info.symbols_truncated = true;
                        continue;
                    }
                    names_used += name.size();
                    const auto flags = data[reader.wide ? 4 : 12];
                    info.canary |= name == "__stack_chk_fail" || name == "__stack_chk_fail_local"
                        || name == "__stack_chk_guard";
                    info.symbols.push_back({std::move(name), reader.address(data, reader.wide ? 8 : 4),
                        reader.address(data, reader.wide ? 16 : 8), reader.word(data, reader.wide ? 6 : 14, 2),
                        static_cast<unsigned>(flags >> 4), flags & 15U, data[reader.wide ? 5 : 13] & 3U,
                        row.type == SHT_DYNSYM});
                }
                first += batch;
            }
            visited += count;
        }
    }
}

}  // namespace

std::expected<ElfInfo, std::string> parse_elf(const File& file)
{
    try {
        Reader reader{file};
        const auto identity = reader.bytes(0, EI_NIDENT);
        if (signature(identity) != "ELF" || identity[EI_VERSION] != EV_CURRENT
            || (identity[EI_CLASS] != ELFCLASS32 && identity[EI_CLASS] != ELFCLASS64)
            || (identity[EI_DATA] != ELFDATA2LSB && identity[EI_DATA] != ELFDATA2MSB)) {
            throw FormatError("invalid ELF identification");
        }
        reader.wide = identity[EI_CLASS] == ELFCLASS64;
        reader.little = identity[EI_DATA] == ELFDATA2LSB;
        const std::uint64_t section_size = reader.wide ? 64 : 40;
        const std::uint64_t segment_size = reader.wide ? 56 : 32;
        const auto header = reader.bytes(0, reader.wide ? 64 : 52);
        const auto tail = reader.wide ? 52U : 40U;
        if (reader.word(header, 20) != EV_CURRENT || reader.word(header, tail, 2) != header.size()) {
            throw FormatError("invalid ELF header version or size");
        }
        ElfInfo info{};
        info.is64 = reader.wide;
        info.little_endian = reader.little;
        info.type = reader.word(header, 16, 2);
        info.machine = reader.word(header, 18, 2);
        info.entry = reader.address(header, 24);
        const auto phoff = reader.address(header, reader.wide ? 32 : 28);
        const auto shoff = reader.address(header, reader.wide ? 40 : 32);
        const auto phstep = reader.word(header, tail + 2, 2);
        const auto shstep = reader.word(header, tail + 6, 2);
        std::uint64_t phcount = reader.word(header, tail + 4, 2);
        std::uint64_t shcount = reader.word(header, tail + 8, 2);
        unsigned shnames = reader.word(header, tail + 10, 2);
        if ((shoff != 0 && shcount == 0) || phcount == PN_XNUM || shnames == SHN_XINDEX) {
            reader.table(shoff, 1, shstep, section_size);
            const auto zero = reader.bytes(shoff, section_size);
            if (shcount == 0) { shcount = section(reader, zero).size; }
            if (phcount == PN_XNUM) { phcount = reader.word(zero, reader.wide ? 44 : 28); }
            if (shnames == SHN_XINDEX) { shnames = section(reader, zero).link; }
        }
        reader.table(phoff, phcount, phstep, segment_size);
        reader.table(shoff, shcount, shstep, section_size);
        for (std::uint64_t index = 0; index < phcount; ++index) {
            auto row = segment(reader, reader.bytes(phoff + index * phstep, segment_size));
            if (row.file_size != 0 && !reader.range(row.offset, row.file_size)) {
                throw FormatError("ELF segment exceeds file size");
            }
            if (row.type == PT_GNU_STACK) { info.nx = (row.flags & PF_X) == 0; }
            if (row.type == PT_GNU_RELRO) { info.relro = true; }
            if (row.type == PT_INTERP) {
                auto value = name_at(reader.bytes(row.offset, row.file_size), 0);
                if (value.empty()) { throw FormatError("invalid ELF interpreter"); }
                info.interpreter = std::move(value);
                info.pie |= info.type == ET_DYN;
            }
            info.segments.push_back(row);
        }
        for (const auto& row : info.segments) {
            if (row.type == PT_DYNAMIC) { dynamic(reader, row, info); }
        }
        std::vector<unsigned> offsets;
        for (std::uint64_t index = 0; index < shcount; ++index) {
            const auto raw = reader.bytes(shoff + index * shstep, section_size);
            auto row = section(reader, raw);
            if (row.type != SHT_NULL && row.type != SHT_NOBITS && row.size != 0 && !reader.range(row.offset, row.size)) {
                throw FormatError("ELF section exceeds file size");
            }
            offsets.push_back(reader.word(raw, 0));
            info.sections.push_back(std::move(row));
        }
        if (shnames != SHN_UNDEF) {
            if (shnames >= info.sections.size() || info.sections[shnames].type != SHT_STRTAB) {
                throw FormatError("invalid ELF section name table");
            }
            const auto& section = info.sections[shnames];
            const auto names = reader.bytes(section.offset, section.size);
            std::size_t used = 0;
            for (std::size_t index = 0; index < offsets.size(); ++index) {
                auto name = name_at(names, offsets[index]);
                used += name.size();
                if (used > 16 * 1024 * 1024) { throw FormatError("ELF section names exceed inspection limit"); }
                info.sections[index].name = std::move(name);
            }
        }
        symbols(reader, info);
        return info;
    } catch (const FormatError& error) {
        return std::unexpected(error.what());
    }
}

std::string_view elf_machine(unsigned machine)
{
    switch (machine) {
    case EM_386: return "x86";
    case EM_X86_64: return "x86-64";
    case EM_ARM: return "ARM";
    case EM_AARCH64: return "AArch64";
    case EM_RISCV: return "RISC-V";
    case EM_MIPS: return "MIPS";
    case EM_PPC: return "PowerPC";
    case EM_PPC64: return "PowerPC64";
    case EM_S390: return "S390";
    default: return "Unknown";
    }
}

std::string_view elf_type(unsigned type)
{
    switch (type) {
    case ET_REL: return "Relocatable";
    case ET_EXEC: return "Executable";
    case ET_DYN: return "Shared object or position-independent executable";
    case ET_CORE: return "Core dump";
    default: return "Unknown";
    }
}

std::string_view segment_type(unsigned type)
{
    switch (type) {
    case PT_NULL: return "NULL";
    case PT_LOAD: return "LOAD";
    case PT_DYNAMIC: return "DYNAMIC";
    case PT_INTERP: return "INTERP";
    case PT_NOTE: return "NOTE";
    case PT_PHDR: return "PHDR";
    case PT_TLS: return "TLS";
    case PT_GNU_STACK: return "GNU_STACK";
    case PT_GNU_RELRO: return "GNU_RELRO";
    case PT_GNU_EH_FRAME: return "GNU_EH_FRAME";
    default: return "OTHER";
    }
}

std::string_view section_type(unsigned type)
{
    switch (type) {
    case SHT_NULL: return "NULL";
    case SHT_PROGBITS: return "PROGBITS";
    case SHT_SYMTAB: return "SYMTAB";
    case SHT_STRTAB: return "STRTAB";
    case SHT_RELA: return "RELA";
    case SHT_REL: return "REL";
    case SHT_NOBITS: return "NOBITS";
    case SHT_DYNAMIC: return "DYNAMIC";
    case SHT_DYNSYM: return "DYNSYM";
    case SHT_NOTE: return "NOTE";
    default: return "OTHER";
    }
}

}  // namespace blacksite::forensics
