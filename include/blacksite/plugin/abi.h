#ifndef BLACKSITE_PLUGIN_ABI_H
#define BLACKSITE_PLUGIN_ABI_H

#include <stdint.h>

#define BLACKSITE_PLUGIN_ABI_VERSION 1u

#ifdef __cplusplus
extern "C" {
#endif

/* Strings and descriptors remain owned by the module. Return an exit status. */
typedef struct blacksite_plugin_descriptor {
    uint32_t abi_version;
    uint32_t struct_size;
    const char* name;
    const char* description;
    int (*run)(int argc, const char* const* argv);
} blacksite_plugin_descriptor;

/* Export this symbol with default visibility. Do not throw across the ABI. */
const blacksite_plugin_descriptor* blacksite_plugin_v1(void);

#ifdef __cplusplus
}
#endif
#endif
