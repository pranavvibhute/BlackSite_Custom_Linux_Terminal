#pragma once

#include <cstddef>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace blacksite::shell {

enum class TokenKind { word, pipe, redirect, list_operator, unsupported_operator };

struct Expansion {
    std::size_t offset;
    std::size_t length;
    std::string name;
};

struct Token {
    TokenKind kind;
    std::string text;
    std::size_t offset;  // Zero-based byte offset in the command line.
    std::vector<Expansion> expansions{};
};

struct SyntaxError {
    std::size_t offset;
    std::string message;
};

enum class RedirectKind { input, output, append, error, append_error };

struct Redirection {
    RedirectKind kind;
    std::string path;
    std::vector<Expansion> expansions{};
};

struct Command {
    std::vector<std::string> arguments;
    std::vector<Redirection> redirections;
    std::vector<std::vector<Expansion>> argument_expansions{};
};

struct Pipeline {
    std::vector<Command> commands;
    bool background{false};
};

enum class ListCondition { always, success, failure };

struct ListEntry {
    ListCondition condition;
    Pipeline pipeline;
};

[[nodiscard]] std::expected<std::vector<ListEntry>, SyntaxError> parse_list(std::span<const Token> tokens);
[[nodiscard]] std::expected<std::vector<Token>, SyntaxError> lex(std::string_view line);
[[nodiscard]] std::expected<std::optional<Pipeline>, SyntaxError> parse(std::span<const Token> tokens);

}  // namespace blacksite::shell
