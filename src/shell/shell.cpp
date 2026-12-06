#include "blacksite/shell/shell.hpp"

#include "execution.hpp"
#include "forensics_commands.hpp"

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <csignal>
#include <cstdlib>
#include <sys/wait.h>
#include <unistd.h>
#include <fstream>
#include <glob.h>
#include <ostream>

namespace blacksite::shell {
namespace {

std::vector<std::string> expand(std::string_view word, const std::vector<Expansion>& expansions, int status)
{
    std::string value;
    std::string pattern;
    bool has_wildcard = false;
    const auto append_literal = [&](std::string_view literal) {
        value += literal;
        for (const char character : literal) {
            if (std::string_view{"*?[]\\"}.contains(character)) {
                pattern += '\\';
            }
            pattern += character;
        }
    };
    std::size_t cursor = 0;
    for (const auto& item : expansions) {
        append_literal(word.substr(cursor, item.offset - cursor));
        if (item.name == "*" || item.name == "glob-question") {
            has_wildcard = true;
            value += word[item.offset];
            pattern += word[item.offset];
        } else if (item.name == "?") {
            append_literal(std::to_string(status));
        } else if (item.name == "~") {
            const auto* home = std::getenv("HOME");
            append_literal(home ? home : "~");
        } else {
            const auto* environment_value = std::getenv(item.name.c_str());
            append_literal(environment_value ? environment_value : "");
        }
        cursor = item.offset + item.length;
    }
    append_literal(word.substr(cursor));
    if (!has_wildcard) {
        return {std::move(value)};
    }
    struct GlobResult {
        glob_t entries{};
        ~GlobResult() { ::globfree(&entries); }
    } result;
    if (::glob(pattern.c_str(), 0, nullptr, &result.entries) != 0) {
        return {std::move(value)};
    }
    return {result.entries.gl_pathv, result.entries.gl_pathv + result.entries.gl_pathc};
}

}  // namespace

int Shell::run_line(std::string_view line)
{
    reap_jobs();
    const auto tokens = lex(line);
    auto entries = tokens ? parse_list(*tokens) : std::unexpected(tokens.error());
    if (!entries) {
        errors_ << "blacksite: byte " << entries.error().offset + 1 << ": " << entries.error().message << '\n';
        status_ = 2;
        return status_;
    }
    for (auto& entry : *entries) {
        if ((entry.condition == ListCondition::success && status_ != 0)
            || (entry.condition == ListCondition::failure && status_ == 0)) {
            continue;
        }
        run_pipeline(entry.pipeline);
        if (exiting_) {
            break;
        }
    }
    return status_;
}

int Shell::run_pipeline(Pipeline& pipeline)
{
    auto& commands = pipeline.commands;
    for (auto& command : commands) {
        std::vector<std::string> arguments;
        for (std::size_t index = 0; index < command.arguments.size(); ++index) {
            auto words = expand(command.arguments[index], command.argument_expansions[index], status_);
            for (auto& word : words) {
                arguments.push_back(std::move(word));
            }
        }
        command.arguments = std::move(arguments);
        if (command.arguments.front().empty()) {
            errors_ << "blacksite: command name is empty after expansion\n";
            return status_ = 2;
        }
        for (auto& redirect : command.redirections) {
            auto paths = expand(redirect.path, redirect.expansions, status_);
            if (paths.size() != 1) {
                errors_ << "blacksite: ambiguous redirection: " << redirect.path << '\n';
                return status_ = 1;
            }
            redirect.path = std::move(paths.front());
        }
    }
    const auto& first_command = commands.front().arguments.front();
    if (first_command == "jobs" || first_command == "fg" || first_command == "bg") {
        return status_ = run_job_command(pipeline);
    }
    for (const auto& command : commands) {
        if (!is_builtin(command.arguments.front())) {
            continue;
        }
        const auto& name = command.arguments.front();
        if (commands.size() != 1 || pipeline.background || name == "profile" || name == "telemetry" || name == "net"
#ifdef BLACKSITE_HAS_FORENSICS
            || is_forensics_command(name)
#endif
#ifdef BLACKSITE_HAS_DEBUGGER
            || name == "debug" || name == "trace"
#endif
#ifdef BLACKSITE_HAS_SANDBOX
            || name == "sandbox"
#endif
        ) {
            break;
        }
        std::ofstream redirected_output;
        std::ofstream redirected_errors;
        for (const auto& redirect : command.redirections) {
            if (redirect.kind == RedirectKind::input) {
                std::ifstream input{redirect.path};
                if (input) {
                    continue;
                }
            } else {
                const bool is_error = redirect.kind == RedirectKind::error
                    || redirect.kind == RedirectKind::append_error;
                const bool append = redirect.kind == RedirectKind::append
                    || redirect.kind == RedirectKind::append_error;
                auto& destination = is_error ? redirected_errors : redirected_output;
                if (destination.is_open()) {
                    destination.close();
                }
                destination.open(redirect.path, append ? std::ios::app : std::ios::trunc);
                if (destination) {
                    continue;
                }
            }
            errors_ << "blacksite: cannot open redirection '" << redirect.path << "'\n";
            status_ = 1;
            return status_;
        }
        std::ostream& output = redirected_output.is_open() ? redirected_output : output_;
        std::ostream& errors = redirected_errors.is_open() ? redirected_errors : errors_;
        const auto builtin = run_builtin(command, status_, output, errors);
        if (redirected_output.is_open()) {
            redirected_output.close();
        }
        if (redirected_errors.is_open()) {
            redirected_errors.close();
        }
        if (!redirected_output || !redirected_errors) {
            errors_ << "blacksite: could not write redirected built-in output\n";
            exiting_ = builtin && builtin->exit_requested;
            status_ = 1;
            return status_;
        }
        if (builtin) {
            exiting_ = builtin->exit_requested;
            status_ = builtin->status;
            return status_;
        }
    }
    output_.flush();
    errors_.flush();
    status_ = execute_pipeline(pipeline, status_, errors_, terminal_jobs_, jobs_, next_job_id_);
    return status_;
}

void Shell::reap_jobs()
{
    for (auto& job : jobs_) {
        for (;;) {
            int status{};
            const auto child = ::waitpid(-job.group, &status, WNOHANG | WUNTRACED | WCONTINUED);
            if (child <= 0) {
                break;
            }
            update_job(job, child, status);
        }
    }
    std::erase_if(jobs_, job_done);
}

int Shell::run_job_command(const Pipeline& pipeline)
{
    const auto& command = pipeline.commands.front();
    const auto& name = command.arguments.front();
    const auto count = command.arguments.size();
    if (pipeline.background || pipeline.commands.size() != 1 || !command.redirections.empty()
        || count > (name == "jobs" ? 1U : 2U)) {
        errors_ << "blacksite: invalid use of " << name << '\n';
        return 2;
    }
    if (name == "jobs") {
        for (const auto& job : jobs_) {
            output_ << '[' << job.id << "] " << job.group
                    << (job_stopped(job) ? " Stopped" : " Running") << '\n';
        }
        return 0;
    }

    unsigned id = jobs_.empty() ? 0 : jobs_.back().id;
    if (count == 2) {
        std::string_view text = command.arguments[1];
        if (text.starts_with('%')) {
            text.remove_prefix(1);
        }
        const auto end = text.data() + text.size();
        const auto result = std::from_chars(text.data(), end, id);
        if (result.ec != std::errc{} || result.ptr != end) {
            errors_ << "blacksite: invalid job id\n";
            return 2;
        }
    }
    const auto found = std::ranges::find(jobs_, id, &Job::id);
    if (found == jobs_.end()) {
        errors_ << "blacksite: no such job\n";
        return 1;
    }
    const bool foreground = name == "fg";
    if (foreground && terminal_jobs_ && ::tcsetpgrp(STDIN_FILENO, found->group) < 0) {
        errors_ << "blacksite: could not give job the terminal\n";
        return 1;
    }
    int status = 0;
    if (::kill(-found->group, SIGCONT) < 0) {
        errors_ << "blacksite: could not resume job\n";
        status = 1;
    } else {
        for (auto& process : found->processes) {
            process.stopped = false;
        }
        if (foreground) {
            status = wait_for_job(*found, errors_);
        }
    }
    if (foreground && terminal_jobs_ && ::tcsetpgrp(STDIN_FILENO, ::getpgrp()) < 0) {
        errors_ << "blacksite: could not restore shell terminal\n";
        status = 1;
    }
    if (job_done(*found)) {
        jobs_.erase(found);
    }
    return status;
}

}  // namespace blacksite::shell
