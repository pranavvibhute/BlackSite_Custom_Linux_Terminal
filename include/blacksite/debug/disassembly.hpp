#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

namespace blacksite::debug {

struct Instruction {
    std::uint64_t address;
    std::string mnemonic, operands;
};

std::expected<std::vector<Instruction>, std::string> disassemble(
    std::span<const std::uint8_t> bytes, std::uint64_t address, std::size_t count);

}  // namespace blacksite::debug
