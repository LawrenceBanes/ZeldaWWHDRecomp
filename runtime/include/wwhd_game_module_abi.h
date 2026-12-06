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

#define WWHD_GAME_MODULE_ABI_VERSION 2u
#define WWHD_GAME_MODULE_INIT_SYMBOL "wwhd_game_module_v1"

struct Cpu;

enum WWHDGameHostOperationV1 {
    WWHD_GAME_OP_DISPATCH = 1,
    WWHD_GAME_OP_UNIMPLEMENTED,
    WWHD_GAME_OP_TRAP,
    WWHD_GAME_OP_TIMEBASE,
    WWHD_GAME_OP_FRES,
    WWHD_GAME_OP_FRSQRTE,
    WWHD_GAME_OP_PREEMPT,
    WWHD_GAME_OP_TRACE_ENTER,
    WWHD_GAME_OP_MOD_RUN,
    WWHD_GAME_OP_MOD_REGISTER,
    WWHD_GAME_OP_HLE_UNIMPLEMENTED,
    /* Resolve a registered host HLE once while binding generated weak imports. */
    WWHD_GAME_OP_HLE_RESOLVE,
};

enum WWHDGameEventKindV1 {
    WWHD_GAME_EVENT_HOOK = 1,
    WWHD_GAME_EVENT_SITE = 2,
};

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
    /* MOD_REGISTER passes the flags array as cpu, the PpcFunc table as a, and count as b. */
    uint64_t (*runtime)(void *context, uint32_t operation, struct Cpu *cpu, uint64_t a, uint64_t b);
    void (*event)(void *context, uint32_t kind, uint32_t address, struct Cpu *cpu);
} WWHDGameHostV1;

typedef void (*WWHDGameFunctionV1)(struct Cpu *cpu);
typedef struct WWHDGameFunctionEntryV1 {
    uint32_t address;
    uint32_t flags;
    WWHDGameFunctionV1 function;
    /* Non-null for addresses with a runtime hook: the unhooked translated body. */
    WWHDGameFunctionV1 original_function;
} WWHDGameFunctionEntryV1;

typedef struct WWHDGameImportEntryV1 {
    uint32_t slot;
    uint32_t address;
    const char *library;
    const char *name;
    int32_t is_function;
    WWHDGameFunctionV1 function;
} WWHDGameImportEntryV1;

typedef struct WWHDGameAddressStepV1 { uint32_t start; int32_t delta; } WWHDGameAddressStepV1;
typedef struct WWHDGameChangedRangeV1 { uint32_t start, end; } WWHDGameChangedRangeV1;
typedef struct WWHDGameAddressMapV1 {
    const WWHDGameAddressStepV1 *code_steps;
    uint32_t code_step_count;
    const WWHDGameAddressStepV1 *data_steps;
    uint32_t data_step_count;
    uint32_t code_lo, code_hi, data_lo, data_hi;
    const WWHDGameChangedRangeV1 *changed_code;
    uint32_t changed_code_count;
    const WWHDGameChangedRangeV1 *removed_code;
    uint32_t removed_code_count;
    const char *build_name;
    const char *title_id;
    const char *rpx_sha256;
} WWHDGameAddressMapV1;

typedef struct WWHDGameEventEntryV1 {
    uint32_t kind;
    uint32_t address;
} WWHDGameEventEntryV1;

typedef struct WWHDGameModuleV1 {
    uint32_t size;
    uint32_t abi_version;
    uint32_t cpu_state_size;
    uint32_t entry_point;
    const WWHDGameFunctionEntryV1 *functions;
    uint32_t function_count;
    const WWHDGameImportEntryV1 *imports;
    uint32_t import_count;
    const WWHDGameEventEntryV1 *events;
    uint32_t event_count;
    uint32_t reserved;
    const WWHDGameAddressMapV1 *address_map;
} WWHDGameModuleV1;

typedef const WWHDGameModuleV1 *(*WWHDGameModuleInitV1)(const WWHDGameHostV1 *host);

/* Implemented by the guest compatibility layer. The explicit init function binds callbacks before
 * exposing the function table; the guest never relies on a constructor running first. */
int wwhd_game_module_bind(const WWHDGameHostV1 *host);

#ifdef __cplusplus
}
#endif
