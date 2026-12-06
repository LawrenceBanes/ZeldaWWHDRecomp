#include "wwhd_game_module_abi.h"

struct Cpu { uint64_t argument, result; };

uintptr_t wwhd_game_module_resolve_hle(const char *, const char *);
static void (*resolved_memcpy)(struct Cpu *);
static void imp_coreinit_memcpy(struct Cpu *cpu) {
    if (resolved_memcpy) resolved_memcpy(cpu);
    else cpu->result = UINT64_MAX;
}

static const WWHDGameHostV1 *g_host;
uintptr_t wwhd_game_module_resolve_hle(const char *lib, const char *name) {
    if (!g_host || !lib || !name) return 0;
    return (uintptr_t)g_host->runtime(g_host->context, WWHD_GAME_OP_HLE_RESOLVE, 0,
                                      (uint64_t)(uintptr_t)lib, (uint64_t)(uintptr_t)name);
}
static uint64_t g_relocated_value = 0x5741484f53545631ull;
static const uint64_t *g_relocated_pointer = &g_relocated_value;
static int g_constructor_ran;

__attribute__((constructor)) static void guest_constructor(void) {
    g_constructor_ran = 1;
}

static void guest_entry(struct Cpu *cpu) {
    uint64_t argument = cpu->argument;
    if (!g_host || !g_constructor_ran || !g_host->guest_memory || g_host->guest_memory_size < 32) {
        cpu->result = UINT64_MAX;
        return;
    }
    g_host->guest_memory[17] = (uint8_t)argument;
    imp_coreinit_memcpy(cpu);
    if (cpu->result != argument + 0x100u) return;
    cpu->result = g_host->host_call(g_host->context, *g_relocated_pointer, argument);
}

static const WWHDGameFunctionEntryV1 g_functions[] = {
    {0x02000000u, 0u, guest_entry},
};

static const WWHDGameModuleV1 g_module = {
    sizeof(WWHDGameModuleV1), WWHD_GAME_MODULE_ABI_VERSION, 752u,
    0x02000000u, g_functions, 1u, 0, 0u, 0, 0u, 0u, 0,
};

__attribute__((visibility("default")))
const WWHDGameModuleV1 *wwhd_game_module_v1(const WWHDGameHostV1 *host) {
    if (!host || host->size < sizeof(WWHDGameHostV1) ||
        host->abi_version != WWHD_GAME_MODULE_ABI_VERSION ||
        host->cpu_state_size != g_module.cpu_state_size ||
        !host->guest_memory || !host->host_call || !host->runtime || !host->event)
        return 0;
    if (!wwhd_game_module_bind(host)) return 0;
    resolved_memcpy = (void (*)(struct Cpu *))wwhd_game_module_resolve_hle("coreinit", "memcpy");
    if (!resolved_memcpy) return 0;
    if (host->log) host->log(host->context, "synthetic guest initialized");
    return &g_module;
}

int wwhd_game_module_bind(const WWHDGameHostV1 *host) {
    if (!host || host->size < sizeof(*host) || !host->guest_memory || !host->host_call ||
        !host->runtime || !host->event) return 0;
    g_host = host;
    return 1;
}
