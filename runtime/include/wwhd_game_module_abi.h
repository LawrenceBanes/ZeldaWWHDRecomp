/* Narrow interface for an iOS game-code framework.
 *
 * This is a prototype ABI for the main translated game module. It is separate
 * from the PowerPC mod ABI in wwhd_guest_abi.h. The host passes callbacks and
 * the guest-memory mapping explicitly; the module does not import host symbols.
 */
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WWHD_GAME_MODULE_ABI_VERSION 1u
#define WWHD_GAME_MODULE_INIT_SYMBOL "wwhd_game_module_v1"

typedef struct WWHDGameHostV1 {
    uint32_t size;
    uint32_t abi_version;
    uint32_t cpu_state_size;
    uint32_t reserved;
    void *context;
    uint8_t *guest_memory;
    uint64_t guest_memory_size;
    uint64_t (*host_call)(void *context, uint64_t selector, uint64_t value);
    void (*log)(void *context, const char *message);
} WWHDGameHostV1;

typedef uint64_t (*WWHDGameFunctionV1)(uint64_t argument);
typedef struct WWHDGameFunctionEntryV1 {
    uint32_t address;
    uint32_t flags;
    WWHDGameFunctionV1 function;
} WWHDGameFunctionEntryV1;

typedef struct WWHDGameModuleV1 {
    uint32_t size;
    uint32_t abi_version;
    uint32_t cpu_state_size;
    uint32_t entry_point;
    const WWHDGameFunctionEntryV1 *functions;
    uint32_t function_count;
    uint32_t reserved;
} WWHDGameModuleV1;

typedef const WWHDGameModuleV1 *(*WWHDGameModuleInitV1)(const WWHDGameHostV1 *host);

#ifdef __cplusplus
}
#endif
