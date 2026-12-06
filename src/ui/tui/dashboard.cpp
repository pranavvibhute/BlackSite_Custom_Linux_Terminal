#include "../workstation/workstation.hpp"

#include "blacksite/system/process.hpp"
#include "blacksite/system/telemetry.hpp"

#include <algorithm>
#include <chrono>
#include <ftxui/component/component.hpp>
#include <ftxui/component/event.hpp>
#include <ftxui/component/screen_interactive.hpp>
#include <ftxui/dom/elements.hpp>
#include <iomanip>
#include <sstream>
#include <thread>

namespace blacksite::ui {

int run_tui()
{
    using namespace ftxui;
    using namespace std::chrono_literals;
    auto screen = ScreenInteractive::Fullscreen();
    const auto system = system::identify_system();
    system::TelemetryCollector sampler{".", 500ms, 10};
    std::size_t offset = 0;
    std::vector<system::Process> processes;
    auto collected = std::chrono::steady_clock::time_point{};
    const auto capacity = [](std::string name, system::Capacity value) {
        const auto used = value.total - std::min(value.available, value.total);
        const auto percent = value.total == 0 ? 0.0 : static_cast<double>(used) / static_cast<double>(value.total);
        return hbox(text(std::move(name)) | size(WIDTH, EQUAL, 12), gauge(static_cast<float>(percent)) | flex,
                    text("  " + std::to_string(used / 1048576) + '/' + std::to_string(value.total / 1048576) + " MiB"));
    };
    auto dashboard = Renderer([&] {
        const auto now = std::chrono::steady_clock::now();
        if (now - collected >= 2s) {
            processes = system::enumerate_processes();
            std::ranges::stable_sort(processes, std::ranges::greater{}, &system::Process::resident_bytes);
            collected = now;
        }
        const auto samples = sampler.history();
        Elements telemetry;
        if (!samples.empty()) {
            const auto& current = samples.back();
            if (samples.size() >= 2 && current.cpu.contains("cpu") && samples[samples.size() - 2].cpu.contains("cpu")) {
                if (const auto cpu = system::cpu_percent(samples[samples.size() - 2].cpu.at("cpu"), current.cpu.at("cpu"))) {
                    std::ostringstream formatted;
                    formatted << std::fixed << std::setprecision(1) << *cpu;
                    telemetry.push_back(hbox(text("CPU         "), gauge(static_cast<float>(*cpu / 100)) | flex,
                                            text("  " + formatted.str() + '%')));
                }
            }
            if (current.memory) {
                telemetry.push_back(capacity("RAM", current.memory->ram));
                telemetry.push_back(capacity("SWAP", current.memory->swap));
            }
            if (current.filesystem) { telemetry.push_back(capacity("FILESYSTEM", *current.filesystem)); }
        }
        if (telemetry.empty()) { telemetry.push_back(text("Sampling Linux telemetry...")); }
        Elements rows{text("PID       PPID      STATE    RSS MiB     COMMAND") | color(Color::Cyan)};
        const auto start = std::min(offset, processes.size());
        for (std::size_t index = start; index < processes.size() && index - start < 20; ++index) {
            const auto& item = processes[index];
            std::ostringstream line;
            line << std::left << std::setw(10) << item.pid << std::setw(10) << item.parent
                 << std::setw(9) << item.state << std::setw(12) << item.resident_bytes / 1048576;
            auto name = item.name;
            for (auto& byte : name) {
                if (static_cast<unsigned char>(byte) < 32 || byte == 127) { byte = '?'; }
            }
            rows.push_back(text(line.str() + name));
        }
        return vbox(hbox(text(" BLACKSITE ") | bold | color(Color::Cyan), filler(),
                         text(system.hostname + "  Linux " + system.architecture + ' ')) | border,
                    window(text(" SYSTEM TELEMETRY ") | color(Color::Cyan), vbox(std::move(telemetry))),
                    window(text(" PROCESSES BY RSS ") | color(Color::Cyan), vbox(std::move(rows)) | flex) | flex,
                    text(" Up/Down  Scroll processes    R  Refresh    Q  Quit ") | color(Color::Cyan));
    });
    auto control = CatchEvent(dashboard, [&](Event event) {
        if (event == Event::Character('q') || event == Event::Escape) { screen.ExitLoopClosure()(); return true; }
        if (event == Event::ArrowDown && offset + 1 < processes.size()) { ++offset; return true; }
        if (event == Event::ArrowUp && offset > 0) { --offset; return true; }
        if (event == Event::Character('r')) { collected = {}; return true; }
        return false;
    });
    std::jthread updates{[&](std::stop_token stop) {
        while (!stop.stop_requested()) {
            std::this_thread::sleep_for(250ms);
            if (!stop.stop_requested()) { screen.PostEvent(Event::Custom); }
        }
    }};
    screen.Loop(control);
    return 0;
}

}  // namespace blacksite::ui
