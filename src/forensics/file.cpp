#include "blacksite/forensics/file.hpp"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <fcntl.h>
#include <initializer_list>
#include <memory>
#include <openssl/evp.h>
#include <sys/stat.h>
#include <system_error>
#include <unistd.h>

namespace blacksite::forensics {
namespace {

using Counts = std::array<std::uint64_t, 256>;

std::string error_text(int value) { return std::generic_category().message(value); }

template<class Consumer>
std::expected<void, std::string> stream(const File& file, Consumer consume)
{
    std::array<std::uint8_t, 65536> buffer{};
    for (std::uint64_t offset = 0; offset < file.metadata().size;) {
        const auto count = static_cast<std::size_t>(std::min<std::uint64_t>(file.metadata().size - offset, buffer.size()));
        const auto chunk = std::span{buffer}.first(count);
        if (const auto result = file.read(offset, chunk); !result) {
            return std::unexpected(result.error());
        }
        const auto result = consume(offset, std::span<const std::uint8_t>{chunk});
        if (!result) { return std::unexpected(result.error()); }
        if (!*result) { break; }
        offset += count;
    }
    return {};
}

double shannon(const Counts& counts, std::uint64_t count)
{
    double result = 0;
    if (count == 0) { return result; }
    for (const auto frequency : counts) {
        if (frequency == 0) { continue; }
        const auto probability = static_cast<double>(frequency) / static_cast<double>(count);
        result -= probability * std::log2(probability);
    }
    return result;
}

}  // namespace

std::expected<File, std::string> File::open(const std::filesystem::path& path)
{
    core::UniqueFd fd{::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC)};
    if (!fd) { return std::unexpected(error_text(errno)); }
    struct stat information {};
    if (::fstat(fd.get(), &information) < 0) { return std::unexpected(error_text(errno)); }
    if (!S_ISREG(information.st_mode) || information.st_size < 0) {
        return std::unexpected("expected a regular file");
    }
    return File{std::move(fd), {static_cast<std::uint64_t>(information.st_size), information.st_mode,
                               information.st_uid, information.st_gid, information.st_mtime}};
}

std::expected<void, std::string> File::read(std::uint64_t offset, std::span<std::uint8_t> bytes) const
{
    if (offset > metadata_.size || bytes.size() > metadata_.size - offset) {
        return std::unexpected("file range exceeds file size");
    }
    std::size_t copied = 0;
    while (copied < bytes.size()) {
        const auto count = ::pread(fd_.get(), bytes.data() + copied, bytes.size() - copied,
                                   static_cast<off_t>(offset + copied));
        if (count == 0) { return std::unexpected("file was truncated during inspection"); }
        if (count < 0) {
            if (errno == EINTR) { continue; }
            return std::unexpected(error_text(errno));
        }
        copied += static_cast<std::size_t>(count);
    }
    return {};
}

std::string_view signature(std::span<const std::uint8_t> bytes)
{
    const auto matches = [&](std::initializer_list<std::uint8_t> expected) {
        return bytes.size() >= expected.size() && std::equal(expected.begin(), expected.end(), bytes.begin());
    };
    if (bytes.empty()) { return "Empty"; }
    if (matches({0x7f, 'E', 'L', 'F'})) { return "ELF"; }
    if (matches({0x89, 'P', 'N', 'G', 13, 10, 26, 10})) { return "PNG"; }
    if (matches({0xff, 0xd8, 0xff})) { return "JPEG"; }
    if (matches({'G', 'I', 'F', '8', '7', 'a'}) || matches({'G', 'I', 'F', '8', '9', 'a'})) { return "GIF"; }
    if (matches({'%', 'P', 'D', 'F', '-'})) { return "PDF"; }
    if (matches({'P', 'K', 3, 4}) || matches({'P', 'K', 5, 6}) || matches({'P', 'K', 7, 8})) { return "ZIP"; }
    if (matches({0x1f, 0x8b, 8})) { return "Gzip"; }
    if (matches({0xfd, '7', 'z', 'X', 'Z', 0})) { return "XZ"; }
    if (matches({'!', '<', 'a', 'r', 'c', 'h', '>', 10})) { return "ar archive"; }
    if (matches({'M', 'Z'})) { return "MZ executable"; }
    if (matches({0xfe, 0xed, 0xfa, 0xce}) || matches({0xfe, 0xed, 0xfa, 0xcf})
        || matches({0xce, 0xfa, 0xed, 0xfe}) || matches({0xcf, 0xfa, 0xed, 0xfe})) { return "Mach-O"; }
    if (matches({'#', '!'})) { return "Script (shebang)"; }
    if (bytes.size() >= 262 && std::equal(bytes.begin() + 257, bytes.begin() + 262, "ustar")) { return "tar"; }
    return "Unknown";
}

std::expected<std::string, std::string> calculate_hash(const File& file, std::string_view algorithm)
{
    const std::unique_ptr<EVP_MD, decltype(&EVP_MD_free)> method{
        EVP_MD_fetch(nullptr, std::string{algorithm}.c_str(), nullptr), &EVP_MD_free};
    if (!method) { return std::unexpected(std::string{algorithm} + " is unavailable from the OpenSSL provider"); }
    const std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context{EVP_MD_CTX_new(), &EVP_MD_CTX_free};
    if (!context || EVP_DigestInit_ex(context.get(), method.get(), nullptr) != 1) {
        return std::unexpected("could not initialize OpenSSL digest");
    }
    const auto result = stream(file, [&](std::uint64_t, std::span<const std::uint8_t> bytes)
                              -> std::expected<bool, std::string> {
        if (EVP_DigestUpdate(context.get(), bytes.data(), bytes.size()) != 1) {
            return std::unexpected("OpenSSL digest update failed");
        }
        return true;
    });
    if (!result) { return std::unexpected(result.error()); }
    std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
    unsigned size{};
    if (EVP_DigestFinal_ex(context.get(), digest.data(), &size) != 1 || size > digest.size()) {
        return std::unexpected("OpenSSL digest finalization failed");
    }
    constexpr std::string_view digits = "0123456789abcdef";
    std::string encoded;
    encoded.reserve(size * 2);
    for (const auto byte : std::span{digest}.first(size)) {
        encoded += digits[byte >> 4];
        encoded += digits[byte & 15];
    }
    return encoded;
}

std::expected<Entropy, std::string> calculate_entropy(const File& file, std::uint64_t block_size)
{
    Counts total{}, block{};
    Entropy result;
    std::uint64_t used = 0;
    const auto consume = stream(file, [&](std::uint64_t, std::span<const std::uint8_t> bytes)
                               -> std::expected<bool, std::string> {
        for (const auto byte : bytes) {
            ++total[byte];
            if (block_size == 0 || result.truncated) { continue; }
            if (result.blocks.size() == 256) { result.truncated = true; continue; }
            ++block[byte];
            if (++used == block_size) {
                result.blocks.push_back(shannon(block, used));
                block.fill(0);
                used = 0;
            }
        }
        return true;
    });
    if (!consume) { return std::unexpected(consume.error()); }
    if (used > 0) { result.blocks.push_back(shannon(block, used)); }
    result.total = shannon(total, file.metadata().size);
    return result;
}

std::expected<std::vector<StringMatch>, std::string> find_strings(const File& file, std::size_t minimum,
                                                              std::size_t limit)
{
    std::vector<StringMatch> results;
    if (minimum == 0 || limit == 0) { return results; }
    StringMatch current{};
    const auto consume = stream(file, [&](std::uint64_t offset, std::span<const std::uint8_t> bytes)
                                -> std::expected<bool, std::string> {
        for (std::size_t index = 0; index < bytes.size(); ++index) {
            const auto byte = bytes[index];
            if (byte >= 32 && byte <= 126) {
                if (current.length == 0) { current.offset = offset + index; }
                ++current.length;
                if (current.text.size() < 1024) { current.text += static_cast<char>(byte); }
            } else {
                if (current.length >= minimum) { results.push_back(std::move(current)); }
                current = {};
                if (results.size() >= limit) { return false; }
            }
        }
        return true;
    });
    if (!consume) { return std::unexpected(consume.error()); }
    if (current.length >= minimum && results.size() < limit) { results.push_back(std::move(current)); }
    return results;
}

}  // namespace blacksite::forensics
