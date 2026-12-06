#include "blacksite/plugin/abi.h"

#include <algorithm>
#include <cstdlib>
#include <dlfcn.h>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string_view>
#include <vector>

namespace blacksite::extension {

int plugin_cli(int argc, char** argv)
{
    namespace fs = std::filesystem;
    if (argc == 2 && std::string_view{argv[0]} == "list") {
        std::vector<fs::path> paths;
        std::error_code error;
        fs::directory_iterator entries{argv[1], error};
        for (; !error && entries != fs::directory_iterator{}; entries.increment(error)) {
            const auto path = entries->path();
            if (path.extension() == ".so" && fs::is_regular_file(entries->symlink_status(error))) {
                paths.push_back(path);
            }
        }
        if (error) {
            std::cerr << "blacksite: plugin discovery: " << error.message() << '\n';
            return 1;
        }
        std::sort(paths.begin(), paths.end());
        for (const auto& path : paths) { std::cout << path << '\n'; }
        return 0;
    }
    const std::string_view action = argc > 0 ? argv[0] : "";
    const bool describe = action == "describe" && argc == 2;
    if (argc < 2 || (!describe && action != "run") || !fs::path{argv[1]}.is_absolute()) {
        std::cerr << "Usage: blacksite --plugin list DIRECTORY | --plugin describe /absolute/module.so | --plugin run /absolute/module.so [args...]\n";
        return 2;
    }
    const auto close_module = [](void* module) { ::dlclose(module); };
    const std::unique_ptr<void, decltype(close_module)> module{::dlopen(argv[1], RTLD_NOW | RTLD_LOCAL), close_module};
    if (!module) {
        std::cerr << "blacksite: plugin: " << ::dlerror() << '\n';
        return 1;
    }
    const auto entry = reinterpret_cast<decltype(&blacksite_plugin_v1)>(::dlsym(module.get(), "blacksite_plugin_v1"));
    const auto* descriptor = entry ? entry() : nullptr;
    if (!descriptor || descriptor->abi_version != BLACKSITE_PLUGIN_ABI_VERSION ||
        descriptor->struct_size < sizeof(blacksite_plugin_descriptor) || !descriptor->name ||
        !descriptor->description || !descriptor->run) {
        std::cerr << "blacksite: incompatible plugin descriptor\n";
        return 1;
    }
    if (describe) {
        std::cout << descriptor->name << '\n' << descriptor->description << '\n';
        return 0;
    }
    std::vector<const char*> arguments(argv + 2, argv + argc);
    arguments.push_back(nullptr);
    const auto status = descriptor->run(argc - 2, arguments.data());
    return status >= 0 && status <= 255 ? status : EXIT_FAILURE;
}

}  // namespace blacksite::extension
