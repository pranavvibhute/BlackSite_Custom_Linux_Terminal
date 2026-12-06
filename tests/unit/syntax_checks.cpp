#include "blacksite/shell/syntax.hpp"

#include <iostream>

namespace {

using namespace blacksite::shell;

bool matches(std::string_view input, const std::vector<std::string>& arguments)
{
    const auto tokens = lex(input);
    if (!tokens) {
        return false;
    }
    const auto command = parse(*tokens);
    if (arguments.empty()) {
        return command && !command->has_value();
    }
    return command && *command && (**command).commands.size() == 1 && (**command).commands.front().arguments == arguments;
}

bool malformed()
{
    const auto single_quote = lex("echo 'unfinished");
    const auto trailing = lex("echo \\");
    const auto embedded_nul = lex(std::string_view{"ab\0cd", 5});
    const auto multiline = lex("true\nfalse");
    if (single_quote || trailing || embedded_nul || multiline) {
        return false;
    }
    const auto empty_tokens = lex("''");
    if (!empty_tokens) {
        return false;
    }
    const auto empty_command = parse(*empty_tokens);
    return single_quote.error().offset == 5 && trailing.error().offset == 5
        && embedded_nul.error().offset == 2 && multiline.error().offset == 4
        && !empty_command && empty_command.error().offset == 0;
}

bool operators()
{
    for (const auto input : {"cat|", "true&&false", "echo >", "true;false", "cmd &", "echo (foo)"}) {
        const auto tokens = lex(input);
        if (!tokens || parse(*tokens)) {
            return false;
        }
    }
    const auto tokens = lex("cat|grep");
    return tokens && tokens->size() == 3
        && parse(*tokens) && (**parse(*tokens)).commands.size() == 2 && (*tokens)[1].kind == TokenKind::pipe && (*tokens)[1].offset == 3;
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc != 2) {
        return 2;
    }
    const std::string_view name{argv[1]};
    bool passed = false;
    if (name == "arguments") {
        passed = matches(R"(printf '%s\n' ab" c"d '' "a\qb" "a\"b" one\ two \| 'literal#')",
                         {"printf", "%s\\n", "ab cd", "", "a\\qb", "a\"b", "one two", "|", "literal#"});
    } else if (name == "comments") {
        passed = matches("", {}) && matches(" \t# comment", {})
            && matches("cmd a#b # comment", {"cmd", "a#b"})
            && matches(R"(cmd \# "#")", {"cmd", "#", "#"});
    } else if (name == "malformed") {
        passed = malformed();
    } else if (name == "operators") {
        passed = operators() && matches(R"(cmd "|" '<' \&)", {"cmd", "|", "<", "&"});
    }
    if (!passed) {
        std::cerr << "Shell syntax check failed: " << name << '\n';
        return 1;
    }
}
