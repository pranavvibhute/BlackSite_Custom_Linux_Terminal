#include "blacksite/plugin/abi.h"

#include <cstdio>

extern "C" const blacksite_plugin_descriptor* blacksite_plugin_v1(void)
{
    static const blacksite_plugin_descriptor descriptor{
#ifdef WRONG_ABI
        99,
#else
        BLACKSITE_PLUGIN_ABI_VERSION,
#endif
        sizeof(blacksite_plugin_descriptor), "fixture", "A local test command",
        [](int argc, const char* const* argv) {
            if (argc != 1 || argv[1] != nullptr) { return 2; }
            std::puts(argv[0]);
            return 7;
        }};
    return &descriptor;
}
