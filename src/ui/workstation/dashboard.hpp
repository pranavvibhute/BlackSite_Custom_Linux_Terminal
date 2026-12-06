#pragma once

#include <chrono>

#include "canvas.hpp"
#include "blacksite/system/process.hpp"
#include "blacksite/system/network.hpp"
#include "blacksite/system/telemetry.hpp"

#include <atomic>
#include <memory>

namespace blacksite::ui::workstation {

struct Activity {
    std::vector<system::Process> processes;
    std::vector<system::Connection> connections;
    std::map<uid_t, std::string> users;
    std::uint64_t total_memory{};
    double uptime{};
    bool connections_available{};
};

class Dashboard {
public:
    explicit Dashboard(const std::filesystem::path& directory,
                       std::chrono::milliseconds interval = std::chrono::milliseconds{250});
    const system::SystemIdentity& identity() const { return identity_; }
    std::shared_ptr<const Activity> activity() const { return activity_.load(); }

    void telemetry(Canvas& canvas, Rect panel);
    void processes(Canvas& canvas, Rect panel, std::string_view filter, std::size_t selected,
                   std::size_t offset, bool filtering);
    void connections(Canvas& canvas, Rect panel, std::size_t offset = 0);
    void refresh();
    void set_filesystem(std::filesystem::path path);

private:
    system::SystemIdentity identity_{system::identify_system()};
    std::atomic<std::shared_ptr<const Activity>> activity_;
    std::chrono::milliseconds interval_;
    std::unique_ptr<system::TelemetryCollector> telemetry_;
    std::mutex mutex_;
    std::condition_variable_any refresh_;
    bool refresh_requested_{false};
    std::jthread worker_;
};

std::string bytes(double count);
std::string visible_text(std::string value);

}  // namespace blacksite::ui::workstation
