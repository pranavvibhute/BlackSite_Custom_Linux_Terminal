#pragma once

#include <array>
#include <csignal>
#include <cstdint>
#include <expected>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>
#include <sys/types.h>
#include <sys/user.h>

namespace blacksite::debug {

enum class Action { run, step, syscall };
enum class StopKind { exec, breakpoint, step, signal, syscall, paused, exited, terminated };

struct Stop {
    StopKind kind;
    int value{};
    std::uint64_t address{};
};

struct Mapping {
    std::uint64_t begin, end, offset;
    std::string permission, path;
};

struct Syscall {
    bool entering{};
    std::uint64_t number{};
    std::int64_t result{};
    bool error{};
    std::array<std::uint64_t, 6> arguments{};
};

class Session {
public:
    static std::expected<Session, std::string> launch(std::span<const std::string> args);
    static std::expected<Session, std::string> attach(pid_t pid);

    ~Session();
    Session(Session&& source) noexcept;
    Session& operator=(Session&&) = delete;
    [[nodiscard]] pid_t pid() const noexcept { return pid_; }
    [[nodiscard]] bool stopped() const noexcept { return stopped_; }
    [[nodiscard]] Stop stop() const noexcept { return last_; }

    std::expected<Stop, std::string> resume(Action action, const volatile std::sig_atomic_t* interrupt = nullptr);
    std::expected<void, std::string> detach();
    std::expected<user_regs_struct, std::string> registers() const;
    std::expected<std::vector<Mapping>, std::string> mappings() const;
    std::expected<std::vector<std::uint8_t>, std::string> memory(std::uint64_t address, std::size_t count) const;
    std::expected<Syscall, std::string> syscall() const;
    std::expected<void, std::string> add_breakpoint(std::uint64_t address);
    std::expected<void, std::string> delete_breakpoint(std::uint64_t address);
    std::vector<std::uint64_t> breakpoints() const;

private:
    struct Breakpoint { std::uint8_t original; bool armed; };
    explicit Session(pid_t pid, bool owned) : pid_{pid}, owned_{owned} {}

    std::expected<Stop, std::string> wait(Action action, const volatile std::sig_atomic_t* interrupt = nullptr);
    std::expected<void, std::string> start(Action action, int signal);
    std::expected<void, std::string> set_trap(std::uint64_t address, bool armed);
    std::expected<void, std::string> require_single_thread() const;

    pid_t pid_{};
    bool owned_{};
    bool stopped_{};
    Stop last_{StopKind::paused};
    int pending_signal_{};
    bool pending_pause_signal_{};
    std::map<std::uint64_t, Breakpoint> breakpoints_;
    std::optional<std::uint64_t> pending_breakpoint_;
};

int run_target(int argc, char** argv);

}  // namespace blacksite::debug
