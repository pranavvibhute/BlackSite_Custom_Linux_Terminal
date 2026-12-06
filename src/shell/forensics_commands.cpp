#include "forensics_commands.hpp"

#include "blacksite/forensics/elf.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cctype>
#include <elf.h>
#include <iomanip>
#include <optional>
#include <ostream>
#include <sstream>

namespace blacksite::shell {
namespace {

using namespace forensics;

std::string visible(std::string_view text)
{
    std::string result{text};
    for (auto& character : result) {
        if (static_cast<unsigned char>(character) < 32 || character == 127) { character = '?'; }
    }
    return result;
}

int failure(std::ostream& errors, std::string_view command, std::string_view detail)
{
    errors << "blacksite: " << command << ": " << visible(detail) << '\n';
    return 1;
}

int usage(std::ostream& errors, std::string_view name)
{
    constexpr std::array options{
        std::pair{"inspect", " FILE"}, std::pair{"hex", " FILE [OFFSET [COUNT]]"},
        std::pair{"hash", " FILE [sha256|sha1|md5|all [EXPECTED]]"},
        std::pair{"entropy", " FILE [BLOCK-SIZE]"}, std::pair{"strings", " FILE [MINIMUM [LIMIT]]"},
        std::pair{"elf", " FILE [summary|segments|sections|symbols|imports|exports|deps]"},
        std::pair{"checksec", " FILE"}, std::pair{"report", " FILE"},
    };
    for (const auto& [command, syntax] : options) {
        if (name == command) {
            errors << "blacksite: usage: " << name << syntax << '\n';
            break;
        }
    }
    return 2;
}

std::optional<std::uint64_t> number(std::string_view text)
{
    int base = 10;
    if (text.starts_with("0x") || text.starts_with("0X")) {
        text.remove_prefix(2);
        base = 16;
    }
    if (text.empty()) { return std::nullopt; }
    std::uint64_t value{};
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, value, base);
    return parsed.ec == std::errc{} && parsed.ptr == end ? std::optional{value} : std::nullopt;
}

std::string hexadecimal(std::uint64_t value)
{
    std::ostringstream text;
    text << "0x" << std::hex << value;
    return text.str();
}

std::string arch(const ElfInfo& info)
{
    return std::string{elf_machine(info.machine)} + " (" + std::to_string(info.machine) + ')';
}

void elf_summary(std::ostream& output, const ElfInfo& info)
{
    output << "Class: ELF" << (info.is64 ? 64 : 32) << '\n'
           << "Endian: " << (info.little_endian ? "Little" : "Big") << '\n'
           << "Architecture: " << arch(info) << '\n'
           << "Type: " << elf_type(info.type) << '\n'
           << "Entry: " << hexadecimal(info.entry) << '\n'
           << "Program headers: " << info.segments.size() << '\n'
           << "Section headers: " << info.sections.size() << '\n';
    if (info.interpreter) { output << "Interpreter: " << visible(*info.interpreter) << '\n'; }
}

void security(std::ostream& output, const ElfInfo& info)
{
    output << "Architecture: " << arch(info) << '\n'
           << "Endian: " << (info.little_endian ? "Little" : "Big") << '\n'
           << "NX stack: " << (!info.nx ? "Unknown" : *info.nx ? "Enabled" : "Disabled") << '\n'
           << "PIE: " << (info.pie ? "Enabled" : info.type == ET_EXEC ? "Disabled" : "Not indicated") << '\n'
           << "RELRO: " << (!info.relro ? "None" : !info.dynamic ? "Present (static)" : info.bind_now ? "Full" : "Partial")
           << '\n'
           << "Stack canary: " << (info.canary ? "Symbol evidence" : "No symbol evidence") << '\n'
           << "Symbols: " << (info.symbol_table ? "Regular symbol table present"
                                                : "No regular symbol table (possibly stripped)") << '\n'
           << "Linking: " << (info.dynamic ? "Dynamic metadata present" : info.type == ET_EXEC ? "Static"
                                                                                              : "Not applicable") << '\n';
    if (info.symbols_truncated) { output << "Symbol scan reached its inspection limit\n"; }
}

int elf_output(std::ostream& output, std::ostream& errors, const File& file, std::string_view view)
{
    constexpr std::array<std::string_view, 7> views{
        "summary", "segments", "sections", "symbols", "imports", "exports", "deps"};
    if (std::ranges::find(views, view) == views.end()) { return usage(errors, "elf"); }
    const auto elf = parse_elf(file);
    if (!elf) { return failure(errors, "elf", elf.error()); }
    if (view == "summary") {
        elf_summary(output, *elf);
    } else if (view == "segments") {
        output << "TYPE OFFSET VADDR FILE_SIZE MEMORY_SIZE FLAGS ALIGNMENT\n";
        for (const auto& item : elf->segments) {
            output << segment_type(item.type) << ' ' << hexadecimal(item.offset) << ' ' << hexadecimal(item.address)
                   << ' ' << item.file_size << ' ' << item.memory_size << ' '
                   << ((item.flags & PF_R) != 0 ? 'R' : '-') << ((item.flags & PF_W) != 0 ? 'W' : '-')
                   << ((item.flags & PF_X) != 0 ? 'X' : '-') << ' ' << item.alignment << '\n';
        }
    } else if (view == "sections") {
        output << "INDEX TYPE OFFSET VADDR SIZE FLAGS NAME\n";
        for (std::size_t index = 0; index < elf->sections.size(); ++index) {
            const auto& item = elf->sections[index];
            output << index << ' ' << section_type(item.type) << ' ' << hexadecimal(item.offset) << ' '
                   << hexadecimal(item.address) << ' ' << item.size << ' ' << hexadecimal(item.flags)
                   << ' ' << visible(item.name) << '\n';
        }
    } else if (view == "deps") {
        if (elf->dependencies.empty()) { output << "No DT_NEEDED entries\n"; }
        for (const auto& item : elf->dependencies) { output << visible(item) << '\n'; }
    } else {
        output << "TABLE VALUE SIZE SECTION BIND TYPE VISIBILITY NAME\n";
        for (const auto& item : elf->symbols) {
            const bool public_binding = item.bind == STB_GLOBAL || item.bind == STB_WEAK || item.bind == STB_GNU_UNIQUE;
            if (view != "symbols" && (!item.dynamic || !public_binding)) { continue; }
            if (view == "imports" && item.section != SHN_UNDEF) { continue; }
            if (view == "exports" && (item.section == SHN_UNDEF
                || (item.visibility != STV_DEFAULT && item.visibility != STV_PROTECTED))) { continue; }
            output << (item.dynamic ? "DYNSYM" : "SYMTAB") << ' ' << hexadecimal(item.value) << ' ' << item.size
                   << ' ' << (item.section == SHN_UNDEF ? "UND" : std::to_string(item.section)) << ' '
                   << item.bind << ' ' << item.type << ' ' << item.visibility << ' ' << visible(item.name) << '\n';
        }
        if (elf->symbols_truncated) { errors << "blacksite: ELF symbol inspection reached its limit\n"; }
    }
    return output ? 0 : 1;
}

int inspect(std::ostream& output, std::ostream& errors, const File& file, std::string_view path, bool report)
{
    std::array<std::uint8_t, 512> prefix{};
    const auto data = std::span{prefix}.first(static_cast<std::size_t>(
        std::min<std::uint64_t>(prefix.size(), file.metadata().size)));
    if (const auto read = file.read(0, data); !read) { return failure(errors, "inspect", read.error()); }
    const auto kind = signature(data);
    const auto& metadata = file.metadata();
    output << "File: " << visible(path) << '\n' << "Signature: " << kind << '\n'
           << "Size: " << metadata.size << " bytes\n"
           << "Mode: " << std::oct << (metadata.mode & 07777U) << std::dec
           << "  UID: " << metadata.uid << "  GID: " << metadata.gid << '\n'
           << "Modified (Unix seconds): " << metadata.modified << '\n';
    if (report) {
        const auto hash = calculate_hash(file, "SHA256");
        if (!hash) { return failure(errors, "report", hash.error()); }
        const auto entropy = calculate_entropy(file);
        if (!entropy) { return failure(errors, "report", entropy.error()); }
        output << "SHA256: " << *hash << "\nEntropy: " << std::fixed << std::setprecision(4)
               << entropy->total << " bits/byte\n";
    }
    if (kind == "ELF") {
        const auto elf = parse_elf(file);
        if (!elf) { return failure(errors, report ? "report" : "inspect", elf.error()); }
        elf_summary(output, *elf);
        if (report) {
            output << "\nMitigations\n";
            security(output, *elf);
            output << "\nShared dependencies\n";
            if (elf->dependencies.empty()) { output << "No DT_NEEDED entries\n"; }
            for (const auto& dependency : elf->dependencies) { output << visible(dependency) << '\n'; }
        }
    }
    return output ? 0 : 1;
}

int hex_output(std::span<const std::string> args, std::ostream& output, std::ostream& errors, const File& file)
{
    const auto offset = args.size() > 2 ? number(args[2]) : std::optional<std::uint64_t>{0};
    const auto count = args.size() > 3 ? number(args[3]) : std::optional<std::uint64_t>{256};
    if (!offset || !count || *count > 65536 || args.size() > 4) { return usage(errors, "hex"); }
    if (*offset > file.metadata().size) { return failure(errors, "hex", "offset exceeds file size"); }
    const auto limit = std::min(*count, file.metadata().size - *offset);
    for (std::uint64_t i = 0; i < limit; i += 16) {
        std::array<std::uint8_t, 16> row{};
        const auto bytes = std::span{row}.first(static_cast<std::size_t>(std::min<std::uint64_t>(16, limit - i)));
        if (const auto read = file.read(*offset + i, bytes); !read) { return failure(errors, "hex", read.error()); }
        std::ostringstream line;
        line << std::hex << std::setfill('0') << std::setw(8) << *offset + i << "  ";
        std::string text;
        for (const auto byte : bytes) {
            line << std::setw(2) << static_cast<unsigned>(byte) << ' ';
            text += byte >= 32 && byte <= 126 ? static_cast<char>(byte) : '.';
        }
        output << line.str() << std::string((16 - bytes.size()) * 3, ' ') << " |" << text << "|\n";
        if (!output) { return 1; }
    }
    return 0;
}

int hash_output(std::span<const std::string> args, std::ostream& output, std::ostream& errors, const File& file)
{
    std::string algorithm = args.size() > 2 ? args[2] : "sha256";
    std::ranges::transform(algorithm, algorithm.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const auto length = algorithm == "sha256" ? 64U : algorithm == "sha1" ? 40U : algorithm == "md5" ? 32U : 0U;
    if (args.size() > 4 || (length == 0 && (algorithm != "all" || args.size() == 4))) {
        return usage(errors, "hash");
    }
    std::string expected = args.size() == 4 ? args[3] : "";
    if (args.size() == 4 && (expected.size() != length
        || !std::ranges::all_of(expected, [](unsigned char c) { return std::isxdigit(c) != 0; }))) {
        return usage(errors, "hash");
    }
    std::ranges::transform(expected, expected.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    for (const std::string_view name : {"sha256", "sha1", "md5"}) {
        if (algorithm != "all" && algorithm != name) { continue; }
        const auto digest = calculate_hash(file, name);
        if (!digest) { return failure(errors, "hash", digest.error()); }
        output << name << ' ' << *digest << '\n';
        if (args.size() == 4) {
            output << (*digest == expected ? "MATCH\n" : "MISMATCH\n");
            return *digest == expected && output ? 0 : 1;
        }
    }
    return output ? 0 : 1;
}

}  // namespace

bool is_forensics_command(std::string_view command)
{
    constexpr std::array<std::string_view, 8> names{"inspect", "hex", "hash", "entropy", "strings", "elf", "checksec", "report"};
    return std::ranges::find(names, command) != names.end();
}

int run_forensics_command(std::span<const std::string> args, std::ostream& output, std::ostream& errors)
{
    const auto& command = args.front();
    if (args.size() < 2) { return usage(errors, command); }
    const auto file = File::open(args[1]);
    if (!file) { return failure(errors, command, file.error()); }
    if (command == "inspect" || command == "report") {
        return args.size() == 2 ? inspect(output, errors, *file, args[1], command == "report") : usage(errors, command);
    }
    if (command == "hex") { return hex_output(args, output, errors, *file); }
    if (command == "hash") { return hash_output(args, output, errors, *file); }
    if (command == "elf") {
        return args.size() <= 3 ? elf_output(output, errors, *file, args.size() == 3 ? args[2] : "summary")
                                : usage(errors, command);
    }
    if (command == "checksec") {
        if (args.size() != 2) { return usage(errors, command); }
        const auto elf = parse_elf(*file);
        if (!elf) { return failure(errors, command, elf.error()); }
        security(output, *elf);
        return output ? 0 : 1;
    }
    if (command == "entropy") {
        const auto size = args.size() > 2 ? number(args[2]) : std::optional<std::uint64_t>{0};
        if (args.size() > 3 || !size || (args.size() == 3 && (*size < 256 || *size > 67108864))) {
            return usage(errors, command);
        }
        const auto entropy = calculate_entropy(*file, *size);
        if (!entropy) { return failure(errors, command, entropy.error()); }
        output << std::fixed << std::setprecision(4) << "Entropy: " << entropy->total << " bits/byte\n";
        for (std::size_t i = 0; i < entropy->blocks.size(); ++i) {
            const auto value = entropy->blocks[i];
            output << hexadecimal(i * *size) << ' ' << value << " |"
                   << std::string(static_cast<std::size_t>(std::clamp(std::lround(value * 4), 0L, 32L)), '=') << '\n';
        }
        if (entropy->truncated) { output << "Block display limited to 256 rows\n"; }
        return output ? 0 : 1;
    }
    const auto minimum = args.size() > 2 ? number(args[2]) : std::optional<std::uint64_t>{4};
    const auto limit = args.size() > 3 ? number(args[3]) : std::optional<std::uint64_t>{200};
    if (args.size() > 4 || !minimum || !limit || *minimum == 0 || *minimum > 1048576 || *limit == 0 || *limit > 10000) {
        return usage(errors, command);
    }
    const auto matches = find_strings(*file, static_cast<std::size_t>(*minimum), static_cast<std::size_t>(*limit));
    if (!matches) { return failure(errors, command, matches.error()); }
    for (const auto& match : *matches) {
        output << hexadecimal(match.offset) << ' ' << match.text;
        if (match.length > match.text.size()) { output << "... (" << match.length << " bytes)"; }
        output << '\n';
    }
    return output ? 0 : 1;
}

}  // namespace blacksite::shell
