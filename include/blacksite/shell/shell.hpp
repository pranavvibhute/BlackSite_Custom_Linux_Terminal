#pragma once

#include <iosfwd>

#include <string_view>
#include <vector>
#include <sys/types.h>

namespace blacksite::shell {

struct Pipeline;

struct JobProcess {
    pid_t pid;
    int status{0};
    bool completed{false};
    bool stopped{false};
};

struct Job {
    pid_t group{0};
    std::vector<JobProcess> processes;
    pid_t last_pid{0};
    int last_status{0};
    unsigned id{0};
};

class Shell {
public:
    Shell(std::ostream& output, std::ostream& errors) : output_{output}, errors_{errors} {}

    void enable_terminal_jobs() noexcept { terminal_jobs_ = true; }
    int run_line(std::string_view line);
    [[nodiscard]] bool exiting() const noexcept { return exiting_; }
    [[nodiscard]] int status() const noexcept { return status_; }

private:
    void reap_jobs();
    int run_job_command(const Pipeline& pipeline);
    int run_pipeline(Pipeline& pipeline);
    std::ostream& output_;
    std::ostream& errors_;
    int status_{0};
    bool exiting_{false};
    bool terminal_jobs_{false};
    unsigned next_job_id_{1};
    std::vector<Job> jobs_;
};

}  // namespace blacksite::shell
