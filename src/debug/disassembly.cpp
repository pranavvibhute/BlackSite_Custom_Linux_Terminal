#include "blacksite/debug/disassembly.hpp"

#include <capstone/capstone.h>

namespace blacksite::debug {

std::expected<std::vector<Instruction>, std::string> disassemble(
    std::span<const std::uint8_t> bytes, std::uint64_t address, std::size_t count)
{
    if (bytes.empty() || count == 0 || count > 128) { return std::unexpected("invalid disassembly range"); }
    struct Decoder {
        csh handle{};
        ~Decoder() { if (handle) { cs_close(&handle); } }
    } decoder;
    const auto opened = cs_open(CS_ARCH_X86, CS_MODE_64, &decoder.handle);
    if (opened != CS_ERR_OK) { return std::unexpected(cs_strerror(opened)); }
    struct Instructions {
        cs_insn* data{};
        std::size_t size{};
        ~Instructions() { if (data) { cs_free(data, size); } }
    } instructions;
    instructions.size = cs_disasm(decoder.handle, bytes.data(), bytes.size(), address, count, &instructions.data);
    if (instructions.size == 0) {
        const auto error = cs_errno(decoder.handle);
        return std::unexpected(error == CS_ERR_OK ? "no complete instruction decoded" : cs_strerror(error));
    }
    std::vector<Instruction> result;
    result.reserve(instructions.size);
    for (std::size_t index = 0; index < instructions.size; ++index) {
        const auto& line = instructions.data[index];
        result.push_back({line.address, line.mnemonic, line.op_str});
    }
    return result;
}

}  // namespace blacksite::debug
