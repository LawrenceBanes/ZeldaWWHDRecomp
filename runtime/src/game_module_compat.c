/* Game-module adapters. This translation unit is linked only into Guest.framework.
 * The guest has no direct dependency on UIKit, Metal, dyld-private interfaces, or host globals.
 */
#include "ppc.h"
#include "wwhd_game_module_abi.h"

static const WWHDGameHostV1 *g_game_host;
uint8_t *g_mod_hook_flags;
static const PpcFunc *g_mod_bodies;
static unsigned g_mod_count;

static void publish_mod_table(void) {
    if (g_game_host && g_mod_hook_flags && g_mod_bodies)
        (void)g_game_host->runtime(g_game_host->context, WWHD_GAME_OP_MOD_REGISTER,
                                   (Cpu *)g_mod_hook_flags, (uint64_t)(uintptr_t)g_mod_bodies, g_mod_count);
}

int wwhd_game_module_bind(const WWHDGameHostV1 *host) {
    if (!host || host->size < sizeof(*host) ||
        host->abi_version != WWHD_GAME_MODULE_ABI_VERSION ||
        host->cpu_state_size != sizeof(Cpu) || !host->guest_memory ||
        host->guest_memory != PPC_MEM_BASE || host->guest_memory_size < 0x100000000ull ||
        !host->runtime || !host->event)
        return 0;
    g_game_host = host;
    publish_mod_table(); /* A dylib constructor may have registered the table before explicit init. */
    return 1;
}

void wwhd_game_enter(Cpu *c, uint32_t address) {
    if (!g_game_host) return;
    (void)g_game_host->runtime(g_game_host->context, WWHD_GAME_OP_TRACE_ENTER, c, address, 0);
    ppc_preempt(c); /* The host callback performs the scheduler's ready check. */
}

void wwhd_game_hook(Cpu *c, uint32_t address) {
    if (g_game_host) g_game_host->event(g_game_host->context, WWHD_GAME_EVENT_HOOK, address, c);
}

void wwhd_game_site(Cpu *c, uint32_t address) {
    if (g_game_host) g_game_host->event(g_game_host->context, WWHD_GAME_EVENT_SITE, address, c);
}

void ppc_host_call(Cpu *c, PpcFunc fn) { if (fn) fn(c); }
void ppc_dispatch(Cpu *c) {
    if (g_game_host) (void)g_game_host->runtime(g_game_host->context, WWHD_GAME_OP_DISPATCH, c, c->pc, 0);
}
void ppc_unimplemented(Cpu *c, uint32_t address, uint32_t insn) {
    if (g_game_host) (void)g_game_host->runtime(g_game_host->context, WWHD_GAME_OP_UNIMPLEMENTED, c, address, insn);
}
void ppc_trap(Cpu *c, uint32_t address) {
    if (g_game_host) (void)g_game_host->runtime(g_game_host->context, WWHD_GAME_OP_TRAP, c, address, 0);
}
uint64_t ppc_timebase(void) {
    return g_game_host ? g_game_host->runtime(g_game_host->context, WWHD_GAME_OP_TIMEBASE, 0, 0, 0) : 0;
}
double ppc_fres(double x) {
    union { double d; uint64_t u; } value = {x};
    value.u = g_game_host ? g_game_host->runtime(g_game_host->context, WWHD_GAME_OP_FRES, 0, value.u, 0) : 0;
    return value.d;
}
double ppc_frsqrte(double x) {
    union { double d; uint64_t u; } value = {x};
    value.u = g_game_host ? g_game_host->runtime(g_game_host->context, WWHD_GAME_OP_FRSQRTE, 0, value.u, 0) : 0;
    return value.d;
}
void ppc_preempt(Cpu *c) {
    if (g_game_host) (void)g_game_host->runtime(g_game_host->context, WWHD_GAME_OP_PREEMPT, c, 0, 0);
}
void ppc_trace_enter(uint32_t address) {
    if (g_game_host) (void)g_game_host->runtime(g_game_host->context, WWHD_GAME_OP_TRACE_ENTER, 0, address, 0);
}
void ppc_mod_run(Cpu *c) {
    if (g_game_host) (void)g_game_host->runtime(g_game_host->context, WWHD_GAME_OP_MOD_RUN, c, c->pc, 0);
}
void ppc_mod_register(unsigned count, uint8_t *flags, const PpcFunc *bodies) {
    g_mod_hook_flags = flags;
    g_mod_bodies = bodies;
    g_mod_count = count;
    publish_mod_table();
}
void hle_unimplemented(Cpu *c, const char *lib, const char *name) {
    if (g_game_host) (void)g_game_host->runtime(g_game_host->context, WWHD_GAME_OP_HLE_UNIMPLEMENTED, c,
                                                (uint64_t)(uintptr_t)lib, (uint64_t)(uintptr_t)name);
}
