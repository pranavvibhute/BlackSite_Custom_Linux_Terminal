#include "blacksite/shell/syntax.hpp"

namespace blacksite::shell {
namespace {

RedirectKind redirect_kind(std::string_view spelling)
{
    if (spelling == "<") { return RedirectKind::input; }
    if (spelling == ">") { return RedirectKind::output; }
    if (spelling == ">>") { return RedirectKind::append; }
    if (spelling == "2>") { return RedirectKind::error; }
    return RedirectKind::append_error;
}

}  // namespace

std::expected<std::optional<Pipeline>, SyntaxError> parse(std::span<const Token> tokens)
{
    if (tokens.empty()) {
        return std::nullopt;
    }
    Pipeline pipeline;
    auto* command = &pipeline.commands.emplace_back();
    for (std::size_t index = 0; index < tokens.size(); ++index) {
        const auto& token = tokens[index];
        switch (token.kind) {
        case TokenKind::word:
            if (command->arguments.empty() && token.text.empty()) {
                return std::unexpected(SyntaxError{token.offset, "command name is empty"});
            }
            command->arguments.push_back(token.text);
            command->argument_expansions.push_back(token.expansions);
            break;
        case TokenKind::pipe:
            if (command->arguments.empty()) {
                return std::unexpected(SyntaxError{token.offset, "expected a command before '|'"});
            }
            command = &pipeline.commands.emplace_back();
            break;
        case TokenKind::redirect:
            if (index + 1 == tokens.size() || tokens[index + 1].kind != TokenKind::word
                || tokens[index + 1].text.empty()) {
                return std::unexpected(SyntaxError{token.offset, "expected a filename after '" + token.text + "'"});
            }
            ++index;
            command->redirections.push_back({redirect_kind(token.text), tokens[index].text, tokens[index].expansions});
            break;
        case TokenKind::list_operator:
        case TokenKind::unsupported_operator:
            return std::unexpected(SyntaxError{token.offset, "operator '" + token.text + "' is unavailable"});
        }
    }
    if (command->arguments.empty()) {
        return std::unexpected(SyntaxError{tokens.back().offset, "expected a command"});
    }
    return pipeline;
}

std::expected<std::vector<ListEntry>, SyntaxError> parse_list(std::span<const Token> tokens)
{
    std::vector<ListEntry> entries;
    auto condition = ListCondition::always;
    std::size_t start = 0;
    for (std::size_t end = 0; end <= tokens.size(); ++end) {
        const bool at_end = end == tokens.size();
        if (!at_end && tokens[end].kind != TokenKind::list_operator) {
            continue;
        }
        if (start == end) {
            if (at_end && condition == ListCondition::always) {
                break;
            }
            return std::unexpected(SyntaxError{tokens[at_end ? end - 1 : end].offset, "expected a pipeline"});
        }
        auto pipeline = parse(tokens.subspan(start, end - start));
        if (!pipeline) {
            return std::unexpected(pipeline.error());
        }
        if (!at_end && tokens[end].text == "&") {
            (**pipeline).background = true;
        }
        entries.push_back({condition, std::move(**pipeline)});
        if (!at_end) {
            const auto& separator = tokens[end].text;
            condition = separator == "&&" ? ListCondition::success
                : separator == "||" ? ListCondition::failure : ListCondition::always;
        }
        start = end + 1;
    }
    return entries;
}

}  // namespace blacksite::shell
