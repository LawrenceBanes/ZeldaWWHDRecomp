#include "wwhd_game_module_abi.h"

static const WWHDGameHostV1 *g_host;
static uint64_t g_relocated_value = 0x5741484f53545631ull;
static const uint64_t *g_relocated_pointer = &g_relocated_value;
static int g_constructor_ran;

__attribute__((constructor)) static void guest_constructor(void) {
    g_constructor_ran = 1;
}

static uint64_t guest_entry(uint64_t argument) {
    if (!g_host || !g_constructor_ran || !g_host->guest_memory || g_host->guest_memory_size < 32)
        return UINT64_MAX;
    g_host->guest_memory[17] = (uint8_t)argument;
    return g_host->host_call(g_host->context, *g_relocated_pointer, argument);
}

static const WWHDGameFunctionEntryV1 g_functions[] = {
    {0x02000000u, 0u, guest_entry},
};

static const WWHDGameModuleV1 g_module = {
    sizeof(WWHDGameModuleV1), WWHD_GAME_MODULE_ABI_VERSION, 752u,
    0x02000000u, g_functions, 1u, 0u,
};

__attribute__((visibility("default")))
const WWHDGameModuleV1 *wwhd_game_module_v1(const WWHDGameHostV1 *host) {
    if (!host || host->size < sizeof(WWHDGameHostV1) ||
        host->abi_version != WWHD_GAME_MODULE_ABI_VERSION ||
        host->cpu_state_size != g_module.cpu_state_size ||
        !host->guest_memory || !host->host_call)
        return 0;
    g_host = host;
    if (host->log) host->log(host->context, "synthetic guest initialized");
    return &g_module;
}
