/* Game-module adapters. This translation unit is linked only into Guest.framework.
 * The guest has no direct dependency on UIKit, Metal, dyld-private interfaces, or host globals.
 */
#include "ppc.h"
#include "wwhd_game_module_abi.h"

/* The host may pass an initializer-local descriptor. Retain its callbacks by value because
   translated functions use them long after wwhd_game_module_v1 returns. */
static WWHDGameHostV1 g_game_host;
static int g_game_host_bound;

#ifdef WWHD_GAME_ENTRY_DIAGNOSTICS
static void append_text(char **out, const char *end, const char *text) {
    while (*text && *out < end) *(*out)++ = *text++;
}

static void append_hex(char **out, const char *end, uint32_t value) {
    static const char digits[] = "0123456789ABCDEF";
    for (int shift = 28; shift >= 0 && *out < end; shift -= 4)
        *(*out)++ = digits[(value >> shift) & 15u];
}

static void entry_log(Cpu *c, uint32_t address, const char *phase, uint32_t a, uint32_t b) {
    if (address != 0x028EA120u || !g_game_host_bound || !g_game_host.log) return;
    char message[192];
    char *p = message, *end = message + sizeof(message) - 1;
    append_text(&p, end, "[ios-guest:ENTRY_DIAG] phase="); append_text(&p, end, phase);
    append_text(&p, end, " address="); append_hex(&p, end, address);
    append_text(&p, end, " a="); append_hex(&p, end, a);
    append_text(&p, end, " b="); append_hex(&p, end, b);
    if (c) {
        append_text(&p, end, " pc="); append_hex(&p, end, c->pc);
        append_text(&p, end, " lr="); append_hex(&p, end, c->lr);
        append_text(&p, end, " guest_sp="); append_hex(&p, end, c->r[1]);
        append_text(&p, end, " core="); append_hex(&p, end, c->core);
    }
    *p = 0;
    g_game_host.log(g_game_host.context, message);
}

void wwhd_game_entry_diag(Cpu *c, uint32_t address, uint32_t phase, uint32_t a, uint32_t b) {
    static const char *const phases[] = {
        "after_ppc_enter", "after_mflr", "after_stwu", "after_save_r30", "after_save_r31",
        "after_save_r29", "after_save_lr", "before_OSGetCurrentThread", "after_OSGetCurrentThread",
        "before_OSIsDebuggerInitialized", "after_OSIsDebuggerInitialized"
    };
    if (phase < sizeof(phases) / sizeof(phases[0])) entry_log(c, address, phases[phase], a, b);
}
#endif

uint8_t *g_mod_hook_flags;
static const PpcFunc *g_mod_bodies;
static unsigned g_mod_count;

static void publish_mod_table(void) {
    if (g_game_host_bound && g_mod_hook_flags && g_mod_bodies)
        (void)g_game_host.runtime(g_game_host.context, WWHD_GAME_OP_MOD_REGISTER,
                                   (Cpu *)g_mod_hook_flags, (uint64_t)(uintptr_t)g_mod_bodies, g_mod_count);
}

int wwhd_game_module_bind(const WWHDGameHostV1 *host) {
    if (!host || host->size < sizeof(*host) ||
        host->abi_version != WWHD_GAME_MODULE_ABI_VERSION ||
        host->cpu_state_size != sizeof(Cpu) || !host->guest_memory ||
        host->guest_memory != PPC_MEM_BASE || host->guest_memory_size < 0x100000000ull ||
        !host->runtime || !host->event)
        return 0;
    /* Spell out the copy so older Apple Clang versions don't lower this assignment to a
       memcpy import in the guest compatibility object. */
    g_game_host.size = host->size;
    g_game_host.abi_version = host->abi_version;
    g_game_host.cpu_state_size = host->cpu_state_size;
    g_game_host.reserved = host->reserved;
    g_game_host.context = host->context;
    g_game_host.guest_memory = host->guest_memory;
    g_game_host.guest_memory_size = host->guest_memory_size;
    g_game_host.host_call = host->host_call;
    g_game_host.log = host->log;
    g_game_host.runtime = host->runtime;
    g_game_host.event = host->event;
    g_game_host_bound = 1;
    publish_mod_table(); /* A dylib constructor may have registered the table before explicit init. */
    return 1;
}

void wwhd_game_enter(Cpu *c, uint32_t address) {
    if (!g_game_host_bound) return;
#ifdef WWHD_GAME_ENTRY_DIAGNOSTICS
    entry_log(c, address, "trace_callback_begin", c ? c->r[1] : 0, c ? c->lr : 0);
#endif
    (void)g_game_host.runtime(g_game_host.context, WWHD_GAME_OP_TRACE_ENTER, c, address, 0);
#ifdef WWHD_GAME_ENTRY_DIAGNOSTICS
    entry_log(c, address, "trace_callback_done", c ? c->r[1] : 0, c ? c->lr : 0);
    entry_log(c, address, "preempt_callback_begin", c ? c->r[1] : 0, c ? c->lr : 0);
#endif
    ppc_preempt(c); /* The host callback performs the scheduler's ready check. */
#ifdef WWHD_GAME_ENTRY_DIAGNOSTICS
    entry_log(c, address, "preempt_callback_done", c ? c->r[1] : 0, c ? c->lr : 0);
#endif
}

void wwhd_game_hook(Cpu *c, uint32_t address) {
    if (g_game_host_bound) g_game_host.event(g_game_host.context, WWHD_GAME_EVENT_HOOK, address, c);
}

void wwhd_game_site(Cpu *c, uint32_t address) {
    if (g_game_host_bound) g_game_host.event(g_game_host.context, WWHD_GAME_EVENT_SITE, address, c);
}

void ppc_host_call(Cpu *c, PpcFunc fn) { if (fn) fn(c); }
void ppc_dispatch(Cpu *c) {
    if (g_game_host_bound) (void)g_game_host.runtime(g_game_host.context, WWHD_GAME_OP_DISPATCH, c, c->pc, 0);
}
void ppc_unimplemented(Cpu *c, uint32_t address, uint32_t insn) {
    if (g_game_host_bound) (void)g_game_host.runtime(g_game_host.context, WWHD_GAME_OP_UNIMPLEMENTED, c, address, insn);
}
void ppc_trap(Cpu *c, uint32_t address) {
    if (g_game_host_bound) (void)g_game_host.runtime(g_game_host.context, WWHD_GAME_OP_TRAP, c, address, 0);
}
uint64_t ppc_timebase(void) {
    return g_game_host_bound ? g_game_host.runtime(g_game_host.context, WWHD_GAME_OP_TIMEBASE, 0, 0, 0) : 0;
}
double ppc_fres(double x) {
    union { double d; uint64_t u; } value = {x};
    value.u = g_game_host_bound ? g_game_host.runtime(g_game_host.context, WWHD_GAME_OP_FRES, 0, value.u, 0) : 0;
    return value.d;
}
double ppc_frsqrte(double x) {
    union { double d; uint64_t u; } value = {x};
    value.u = g_game_host_bound ? g_game_host.runtime(g_game_host.context, WWHD_GAME_OP_FRSQRTE, 0, value.u, 0) : 0;
    return value.d;
}
void ppc_preempt(Cpu *c) {
    if (g_game_host_bound) (void)g_game_host.runtime(g_game_host.context, WWHD_GAME_OP_PREEMPT, c, 0, 0);
}
void ppc_trace_enter(uint32_t address) {
    if (g_game_host_bound) (void)g_game_host.runtime(g_game_host.context, WWHD_GAME_OP_TRACE_ENTER, 0, address, 0);
}
void ppc_mod_run(Cpu *c) {
    if (g_game_host_bound) (void)g_game_host.runtime(g_game_host.context, WWHD_GAME_OP_MOD_RUN, c, c->pc, 0);
}
void ppc_mod_register(unsigned count, uint8_t *flags, const PpcFunc *bodies) {
    g_mod_hook_flags = flags;
    g_mod_bodies = bodies;
    g_mod_count = count;
    publish_mod_table();
}
void hle_unimplemented(Cpu *c, const char *lib, const char *name) {
    if (g_game_host_bound) (void)g_game_host.runtime(g_game_host.context, WWHD_GAME_OP_HLE_UNIMPLEMENTED, c,
                                                (uint64_t)(uintptr_t)lib, (uint64_t)(uintptr_t)name);
}

uintptr_t wwhd_game_module_resolve_hle(const char *lib, const char *name) {
    if (!g_game_host_bound || !lib || !name) return 0;
    return (uintptr_t)g_game_host.runtime(g_game_host.context, WWHD_GAME_OP_HLE_RESOLVE, 0,
                                          (uint64_t)(uintptr_t)lib, (uint64_t)(uintptr_t)name);
}
