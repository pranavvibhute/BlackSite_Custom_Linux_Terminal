#include "blacksite/shell/syntax.hpp"

#include <utility>

namespace blacksite::shell {
namespace {

bool is_separator(char character)
{
    return character == ' ' || character == '\t';
}

bool is_operator(char character)
{
    return std::string_view{"|&;<>()"}.contains(character);
}

bool name_start(char character)
{
    return std::string_view{"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_"}.contains(character);
}

void append_expansion(std::string_view line, std::size_t& index, std::string& word,
                      std::vector<Expansion>& expansions)
{
    const auto start = index - 1;
    auto cursor = index;
    const bool braced = cursor < line.size() && line[cursor] == '{';
    if (braced) {
        ++cursor;
    }
    const auto name_begin = cursor;
    if (cursor < line.size() && line[cursor] == '?') {
        ++cursor;
    } else if (cursor < line.size() && name_start(line[cursor])) {
        ++cursor;
        while (cursor < line.size() && (name_start(line[cursor])
               || (line[cursor] >= '0' && line[cursor] <= '9'))) {
            ++cursor;
        }
    }
    if (cursor == name_begin || (braced && (cursor == line.size() || line[cursor] != '}'))) {
        word += '$';
        return;
    }
    const auto name = line.substr(name_begin, cursor - name_begin);
    const auto end = cursor + static_cast<std::size_t>(braced);
    expansions.push_back({word.size(), end - start, std::string{name}});
    word += line.substr(start, end - start);
    index = end;
}

std::optional<Token> operator_at(std::string_view line, std::size_t offset)
{
    using Kind = TokenKind;
    const auto remaining = line.substr(offset);
    for (const auto text : {"2>>", "2>", ">>"}) {
        if (remaining.starts_with(text)) {
            return Token{Kind::redirect, text, offset};
        }
    }
    for (const auto text : {"||", "&&", ";", "&"}) {
        if (remaining.starts_with(text)) {
            return Token{Kind::list_operator, text, offset};
        }
    }
    for (const auto text : {"<<", ">&", "<&", ">|", "<>"}) {
        if (remaining.starts_with(text)) {
            return Token{Kind::unsupported_operator, text, offset};
        }
    }
    if (remaining.front() == '|') {
        return Token{Kind::pipe, "|", offset};
    }
    if (remaining.front() == '<' || remaining.front() == '>') {
        return Token{Kind::redirect, std::string{remaining.front()}, offset};
    }
    if (is_operator(remaining.front())) {
        return Token{Kind::unsupported_operator, std::string{remaining.front()}, offset};
    }
    return std::nullopt;
}

}  // namespace

std::expected<std::vector<Token>, SyntaxError> lex(std::string_view line)
{
    if (const auto invalid = line.find_first_of(std::string_view{"\0\n", 2}); invalid != line.npos) {
        return std::unexpected(SyntaxError{invalid, "expected a single line without NUL bytes"});
    }

    std::vector<Token> tokens;
    std::size_t index = 0;
    while (index < line.size()) {
        if (is_separator(line[index])) {
            ++index;
            continue;
        }
        if (line[index] == '#') {
            break;
        }
        const auto start = index;
        if (auto operation = operator_at(line, index)) {
            index += operation->text.size();
            tokens.push_back(std::move(*operation));
            continue;
        }

        std::string word;
        std::vector<Expansion> expansions;
        while (index < line.size() && !is_separator(line[index]) && !is_operator(line[index])) {
            const char character = line[index++];
            if (character == '\\') {
                if (index == line.size()) {
                    return std::unexpected(SyntaxError{index - 1, "trailing backslash"});
                }
                word += line[index++];
            } else if (character == '\'' || character == '"') {
                const auto quote_offset = index - 1;
                while (index < line.size() && line[index] != character) {
                    if (character == '"' && line[index] == '\\' && index + 1 < line.size()
                        && std::string_view{"\"\\$`"}.contains(line[index + 1])) {
                        ++index;
                        word += line[index++];
                    } else if (character == '"' && line[index] == '$') {
                        ++index;
                        append_expansion(line, index, word, expansions);
                    } else {
                        word += line[index++];
                    }
                }
                if (index == line.size()) {
                    return std::unexpected(SyntaxError{quote_offset, "unterminated quote"});
                }
                ++index;
            } else if (character == '$') {
                append_expansion(line, index, word, expansions);
            } else {
                if (character == '*' || character == '?'
                    || (character == '~' && index == start + 1
                        && (index == line.size() || line[index] == '/'
                            || is_separator(line[index]) || is_operator(line[index])))) {
                    expansions.push_back({word.size(), 1, std::string{character}});
                    // A wildcard question mark is distinct from the $? substitution.
                    if (character == '?') {
                        expansions.back().name = "glob-question";
                    }
                }
                word += character;
            }
        }
        tokens.push_back({TokenKind::word, std::move(word), start, std::move(expansions)});
    }
    return tokens;
}

}  // namespace blacksite::shell
