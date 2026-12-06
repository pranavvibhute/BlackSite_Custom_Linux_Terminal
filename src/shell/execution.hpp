#pragma once

#include "blacksite/shell/syntax.hpp"
#include "blacksite/shell/shell.hpp"

#include <iosfwd>
#include <optional>

namespace blacksite::shell {

struct BuiltinResult {
    int status;
    bool exit_requested{false};
};

[[nodiscard]] std::optional<BuiltinResult> run_builtin(const Command& command, int previous_status,
                                                       std::ostream& output, std::ostream& errors);
[[nodiscard]] bool is_builtin(std::string_view name);
[[nodiscard]] int execute_pipeline(Pipeline& pipeline, int previous_status, std::ostream& errors,
                                   bool terminal_jobs, std::vector<Job>& jobs, unsigned& next_id);
int wait_for_job(Job& job, std::ostream& errors);
void update_job(Job& job, pid_t pid, int status);
bool job_done(const Job& job);
bool job_stopped(const Job& job);

}  // namespace blacksite::shell
