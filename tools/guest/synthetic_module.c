/* Game-free iOS module used to exercise the production ABI and IPA packaging contract. */
#include "wwhd_game_module_abi.h"

static void synthetic_entry(struct Cpu *cpu) { (void)cpu; }
static const WWHDGameFunctionEntryV1 functions[] = {
    { 0x1000u, 0u, synthetic_entry, 0 }
};
static const WWHDGameAddressStepV1 code_steps[] = { { 0x1000u, 0 } };
static const WWHDGameAddressStepV1 data_steps[] = { { 0x2000u, 0 } };
static const char rpx_sha256[] = "0000000000000000000000000000000000000000000000000000000000000000";
static const WWHDGameAddressMapV1 address_map = {
    code_steps, 1, data_steps, 1,
    0x1000u, 0x1004u, 0x2000u, 0x2004u,
    0, 0, 0, 0, "synthetic-xcode", "0005000010000000", rpx_sha256
};
static WWHDGameModuleV1 module = {
    sizeof(WWHDGameModuleV1), WWHD_GAME_MODULE_ABI_VERSION, 0, 0x1000u,
    functions, 1, 0, 0, 0, 0, 0, &address_map
};

__attribute__((visibility("default")))
const WWHDGameModuleV1 *wwhd_game_module_v1(const WWHDGameHostV1 *host) {
    if (!host || host->size < sizeof(*host) || host->abi_version != WWHD_GAME_MODULE_ABI_VERSION ||
        !host->cpu_state_size || !host->guest_memory || host->guest_memory_size != 0x100000000ull ||
        !host->runtime || !host->event || !host->log)
        return 0;
    /* The synthetic ABI module uses the actual host Cpu size, without defining a fake Cpu layout. */
    module.cpu_state_size = host->cpu_state_size;
    return &module;
}
