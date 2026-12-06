#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "ppc.h"
#include "wwhd_game_module_abi.h"

static uint32_t operations[4];
static unsigned operation_count;
static char logs[16][192];
static unsigned log_count;

static uint64_t runtime(void *context, uint32_t operation, Cpu *cpu, uint64_t a, uint64_t b) {
    (void)context;
    (void)cpu;
    (void)b;
    assert(operation_count < sizeof(operations) / sizeof(operations[0]));
    operations[operation_count++] = operation;
    if (operation == WWHD_GAME_OP_TRACE_ENTER) assert(a == 0x028EA120u);
    return 0;
}

static void log_message(void *context, const char *message) {
    (void)context;
    assert(log_count < sizeof(logs) / sizeof(logs[0]));
    size_t n = strlen(message);
    assert(n < sizeof(logs[0]));
    memcpy(logs[log_count++], message, n + 1);
}

static void event(void *context, uint32_t kind, uint32_t address, Cpu *cpu) {
    (void)context; (void)kind; (void)address; (void)cpu;
}

static int has_log(const char *phase) {
    for (unsigned i = 0; i < log_count; ++i)
        if (strstr(logs[i], phase)) return 1;
    return 0;
}

int main(void) {
    assert(sizeof(Cpu) == 752);
    assert(offsetof(Cpu, lr) == 0x80);
    assert(offsetof(Cpu, cr) == 0x88);
    assert(offsetof(Cpu, f) == 0xB0);
    assert(offsetof(Cpu, pc) == 0x2DC);
    assert(offsetof(Cpu, thread) == 0x2E8);

    WWHDGameHostV1 host = {0};
    host.size = sizeof(host);
    host.abi_version = WWHD_GAME_MODULE_ABI_VERSION;
    host.cpu_state_size = sizeof(Cpu);
    host.guest_memory = PPC_MEM_BASE;
    host.guest_memory_size = 0x100000000ull;
    host.runtime = runtime;
    host.log = log_message;
    host.event = event;
    assert(wwhd_game_module_bind(&host));

    Cpu cpu = {0};
    cpu.pc = 0x028EA120u;
    cpu.lr = 0;
    cpu.r[1] = 0x601000A0u;
    cpu.core = 1;
    wwhd_game_enter(&cpu, 0x028EA120u);
    assert(operation_count == 2);
    assert(operations[0] == WWHD_GAME_OP_TRACE_ENTER);
    assert(operations[1] == WWHD_GAME_OP_PREEMPT);
    assert(has_log("phase=trace_callback_begin"));
    assert(has_log("phase=trace_callback_done"));
    assert(has_log("phase=preempt_callback_done"));

    wwhd_game_entry_diag(&cpu, 0x028EA120u, 2, 0x60100088u, 0x601000A0u);
    assert(has_log("phase=after_stwu"));
    assert(has_log("a=60100088 b=601000A0"));
    return 0;
}
