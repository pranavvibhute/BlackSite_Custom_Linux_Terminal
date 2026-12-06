#include "execution.hpp"
#include "blacksite/core/unique_fd.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <ostream>
#include <spawn.h>
#include <system_error>
#include <sys/wait.h>
#include <unistd.h>

namespace blacksite::shell {
namespace {

using core::UniqueFd;

// The attributes belong to the parent and are freed after posix_spawnp returns.
class SpawnAttributes {
public:
    SpawnAttributes() : error{::posix_spawnattr_init(&value)} {}
    ~SpawnAttributes()
    {
        if (error == 0) {
            ::posix_spawnattr_destroy(&value);
        }
    }
    SpawnAttributes(const SpawnAttributes&) = delete;
    SpawnAttributes& operator=(const SpawnAttributes&) = delete;

    posix_spawnattr_t value{};
    const int error;
};

class FileActions {
public:
    FileActions() : error{::posix_spawn_file_actions_init(&value)} {}
    ~FileActions()
    {
        if (error == 0) {
            ::posix_spawn_file_actions_destroy(&value);
        }
    }
    FileActions(const FileActions&) = delete;
    FileActions& operator=(const FileActions&) = delete;

    posix_spawn_file_actions_t value{};
    const int error;
};

struct Pipe {
    UniqueFd reader;
    UniqueFd writer;
};

void report(std::ostream& errors, std::string_view operation, int error)
{
    errors << "blacksite: " << operation << ": " << std::generic_category().message(error) << '\n';
}

// Temporary handles must stay distinct from the standard descriptors targeted by dup2.
std::expected<UniqueFd, int> above_standard_descriptors(UniqueFd descriptor)
{
    if (!descriptor) {
        return std::unexpected(errno);
    }
    if (descriptor.get() > STDERR_FILENO) {
        return descriptor;
    }
    UniqueFd duplicate{::fcntl(descriptor.get(), F_DUPFD_CLOEXEC, STDERR_FILENO + 1)};
    if (!duplicate) {
        return std::unexpected(errno);
    }
    return duplicate;
}

int configure_signals(posix_spawnattr_t& attributes, bool grouped)
{
    sigset_t default_signals;
    if (::sigemptyset(&default_signals) < 0
        || ::sigaddset(&default_signals, SIGINT) < 0
        || ::sigaddset(&default_signals, SIGQUIT) < 0
        || ::sigaddset(&default_signals, SIGTSTP) < 0
        || ::sigaddset(&default_signals, SIGTTIN) < 0
        || ::sigaddset(&default_signals, SIGTTOU) < 0) {
        return errno;
    }
    if (const int error = ::posix_spawnattr_setsigdefault(&attributes, &default_signals); error != 0) {
        return error;
    }
    return ::posix_spawnattr_setflags(&attributes,
        static_cast<short>(POSIX_SPAWN_SETSIGDEF | (grouped ? POSIX_SPAWN_SETPGROUP : 0)));
}

int target_descriptor(RedirectKind kind)
{
    if (kind == RedirectKind::input) {
        return STDIN_FILENO;
    }
    if (kind == RedirectKind::error || kind == RedirectKind::append_error) {
        return STDERR_FILENO;
    }
    return STDOUT_FILENO;
}

int open_flags(RedirectKind kind)
{
    if (kind == RedirectKind::input) {
        return O_RDONLY | O_CLOEXEC;
    }
    const bool append = kind == RedirectKind::append || kind == RedirectKind::append_error;
    return O_WRONLY | O_CREAT | O_CLOEXEC | (append ? O_APPEND : O_TRUNC);
}

std::expected<pid_t, int> launch(Command& command, int input, int output,
                                 const posix_spawnattr_t& attributes, int previous_status, bool take_terminal, std::ostream& errors)
{
    std::array<UniqueFd, 3> files;
    std::array descriptors{input, output, -1};
    // Apply file redirections after the pipe wiring, in source order.
    for (const auto& redirection : command.redirections) {
        auto descriptor = above_standard_descriptors(
            UniqueFd{::open(redirection.path.c_str(), open_flags(redirection.kind), 0666)});
        if (!descriptor) {
            report(errors, redirection.path, descriptor.error());
            return std::unexpected(1);
        }
        const auto target = static_cast<std::size_t>(target_descriptor(redirection.kind));
        files[target] = std::move(*descriptor);
        descriptors[target] = files[target].get();
    }

    FileActions actions;
    if (actions.error != 0) {
        report(errors, "spawn file actions", actions.error);
        return std::unexpected(1);
    }
    if (take_terminal) {
        const int error = ::posix_spawn_file_actions_addtcsetpgrp_np(&actions.value, STDIN_FILENO);
        if (error != 0) {
            report(errors, "foreground terminal", error);
            return std::unexpected(1);
        }
    }
    for (std::size_t target = 0; target < descriptors.size(); ++target) {
        if (descriptors[target] < 0) {
            continue;
        }
        const int error = ::posix_spawn_file_actions_adddup2(
            &actions.value, descriptors[target], static_cast<int>(target));
        if (error != 0) {
            report(errors, "spawn descriptor mapping", error);
            return std::unexpected(1);
        }
    }

    std::vector<char*> argv;
    // Re-exec BLACKSITE to reuse the built-in dispatcher after spawn wires the descriptors.
    const bool builtin = is_builtin(command.arguments.front());
    char executable[] = "/proc/self/exe";
    char operation[] = "--builtin-stage";
    auto status_argument = std::to_string(previous_status);
    argv.reserve(command.arguments.size() + (builtin ? 4 : 1));
    if (builtin) {
        argv.push_back(executable);
        argv.push_back(operation);
        argv.push_back(status_argument.data());
    }
    for (auto& argument : command.arguments) {
        argv.push_back(argument.data());
    }
    argv.push_back(nullptr);

    pid_t child{};
    const int launch_error = ::posix_spawnp(&child, argv.front(), &actions.value, &attributes, argv.data(), environ);
    if (launch_error != 0) {
        report(errors, command.arguments.front(), launch_error);
        return std::unexpected(launch_error == ENOENT ? 127 : 126);
    }
    return child;
}

int wait_for(pid_t child, std::ostream& errors)
{
    int status{};
    while (::waitpid(child, &status, 0) < 0) {
        const int error = errno;
        if (error != EINTR) {
            report(errors, "waitpid", error);
            return 1;
        }
    }
    if (WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
    if (WIFSIGNALED(status)) {
        return 128 + WTERMSIG(status);
    }
    errors << "blacksite: waitpid: unexpected child status\n";
    return 1;
}

}  // namespace

bool job_done(const Job& job)
{
    return std::ranges::all_of(job.processes, [](const auto& process) { return process.completed; });
}

bool job_stopped(const Job& job)
{
    return !job_done(job) && std::ranges::all_of(job.processes, [](const auto& process) {
        return process.completed || process.stopped;
    });
}

void update_job(Job& job, pid_t pid, int status)
{
    for (auto& process : job.processes) {
        if (process.pid != pid) {
            continue;
        }
        process.status = status;
        process.completed = WIFEXITED(status) || WIFSIGNALED(status);
        process.stopped = WIFSTOPPED(status);
        if (process.completed && pid == job.last_pid) {
            job.last_status = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        }
        break;
    }
}

int wait_for_job(Job& job, std::ostream& errors)
{
    while (!job_done(job) && !job_stopped(job)) {
        int status{};
        const auto child = ::waitpid(-job.group, &status, WUNTRACED);
        if (child < 0) {
            if (errno == EINTR) {
                continue;
            }
            report(errors, "waitpid", errno);
            return 1;
        }
        update_job(job, child, status);
    }
    for (const auto& process : job.processes) {
        if (process.stopped) {
            return 128 + WSTOPSIG(process.status);
        }
    }
    return job.last_status;
}

int execute_pipeline(Pipeline& pipeline, int previous_status, std::ostream& errors,
                     bool terminal_jobs, std::vector<Job>& jobs, unsigned& next_id)
{
    const bool grouped = terminal_jobs || pipeline.background;
    SpawnAttributes attributes;
    const int setup_error = attributes.error == 0 ? configure_signals(attributes.value, grouped) : attributes.error;
    if (setup_error != 0) {
        report(errors, "spawn attributes", setup_error);
        return 1;
    }

    const auto count = pipeline.commands.size();
    std::vector<Pipe> pipes;
    pipes.reserve(count - 1);
    for (std::size_t stage = 1; stage < count; ++stage) {
        int ends[2]{};
        if (::pipe2(ends, O_CLOEXEC) < 0) {
            report(errors, "pipe2", errno);
            return 1;
        }
        UniqueFd writer{ends[1]};
        auto read_end = above_standard_descriptors(UniqueFd{ends[0]});
        auto write_end = above_standard_descriptors(std::move(writer));
        if (!read_end || !write_end) {
            report(errors, "pipe descriptor", read_end ? write_end.error() : read_end.error());
            return 1;
        }
        pipes.push_back({std::move(*read_end), std::move(*write_end)});
    }

    std::vector<std::expected<pid_t, int>> children;
    children.reserve(count);
    Job job;
    job.processes.reserve(count);
    for (std::size_t stage = 0; stage < count; ++stage) {
        const int input = stage == 0 ? -1 : pipes[stage - 1].reader.get();
        const int output = stage + 1 == count ? -1 : pipes[stage].writer.get();
        if (grouped) {
            ::posix_spawnattr_setpgroup(&attributes.value, job.group);
        }
        auto child = launch(pipeline.commands[stage], input, output, attributes.value, previous_status,
                            terminal_jobs && !pipeline.background && job.group == 0, errors);
        children.push_back(child);
        if (grouped && child) {
            if (job.group == 0) {
                job.group = *child;
            }
            job.processes.push_back({*child});
        }
        if (stage + 1 == count) {
            job.last_pid = child.value_or(0);
            job.last_status = child ? 0 : child.error();
        }
        if (input >= 0) {
            pipes[stage - 1].reader.reset();
        }
        if (output >= 0) {
            pipes[stage].writer.reset();
        }
    }

    if (grouped) {
        int status = job.group == 0 ? job.last_status : 0;
        if (!pipeline.background) {
            if (job.group != 0) {
                status = wait_for_job(job, errors);
            }
            // Spawn can hand off the PTY before exec fails and returns no child PID.
            int restored;
            do {
                restored = ::tcsetpgrp(STDIN_FILENO, ::getpgrp());
            } while (restored < 0 && errno == EINTR);
            if (restored < 0) {
                report(errors, "restore terminal", errno);
            }
        }
        if (!job_done(job)) {
            job.id = next_id++;
            errors << '[' << job.id << "] " << job.group
                   << (job_stopped(job) ? " Stopped" : "") << '\n';
            jobs.push_back(std::move(job));
        }
        return status;
    }
    // Wait only after every stage has launched, so a full pipe cannot block startup.
    int status = 0;
    for (const auto& child : children) {
        status = child ? wait_for(*child, errors) : child.error();
    }
    return status;
}

}  // namespace blacksite::shell
