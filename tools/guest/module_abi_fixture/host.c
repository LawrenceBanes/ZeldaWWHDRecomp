#include "wwhd_game_module_abi.h"
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

struct Cpu { uint64_t argument, result; };

static void resolved_memcpy(struct Cpu *cpu) { cpu->result = cpu->argument + 0x100u; }

static uint64_t host_call(void *context, uint64_t selector, uint64_t value) {
    unsigned *calls = (unsigned *)context;
    ++*calls;
    return selector ^ value;
}

static void host_log(void *context, const char *message) {
    (void)context;
    if (message) fprintf(stderr, "guest: %s\n", message);
}

static uint64_t host_runtime(void *context, uint32_t operation, struct Cpu *cpu, uint64_t a, uint64_t b) {
    (void)cpu;
    if (operation == WWHD_GAME_OP_HLE_RESOLVE) {
        if (a && b && __builtin_strcmp((const char *)(uintptr_t)a, "coreinit") == 0 &&
            __builtin_strcmp((const char *)(uintptr_t)b, "memcpy") == 0)
            return (uint64_t)(uintptr_t)resolved_memcpy;
    }
    return 0;
}

static void host_event(void *context, uint32_t kind, uint32_t address, struct Cpu *cpu) {
    (void)context; (void)kind; (void)address; (void)cpu;
}

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    void *image = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!image) { fprintf(stderr, "dlopen: %s\n", dlerror()); return 3; }
    WWHDGameModuleInitV1 init = (WWHDGameModuleInitV1)dlsym(image, WWHD_GAME_MODULE_INIT_SYMBOL);
    if (!init) { fprintf(stderr, "dlsym: %s\n", dlerror()); return 4; }

    uint8_t *memory = mmap(NULL, 4096, PROT_READ | PROT_WRITE,
                           MAP_PRIVATE | MAP_ANON, -1, 0);
    if (memory == MAP_FAILED) { perror("mmap"); return 5; }
    unsigned calls = 0;
    WWHDGameHostV1 host = {
        sizeof(host), WWHD_GAME_MODULE_ABI_VERSION, 752u, 0u,
        &calls, memory, 4096u, host_call, host_log, host_runtime, host_event,
    };
    const WWHDGameModuleV1 *module = init(&host);
    if (!module || module->size < sizeof(*module) ||
        module->abi_version != WWHD_GAME_MODULE_ABI_VERSION ||
        module->cpu_state_size != 752u || module->entry_point != 0x02000000u ||
        module->function_count != 1u || !module->functions ||
        module->functions[0].address != module->entry_point || !module->functions[0].function) {
        fprintf(stderr, "guest module ABI validation failed\n"); return 6;
    }
    struct Cpu cpu = {0xA5u, 0u};
    module->functions[0].function(&cpu);
    if (cpu.result != (0x5741484f53545631ull ^ 0xA5u) || memory[17] != 0xA5u || calls != 1u) {
        fprintf(stderr, "guest function/relocation/memory/callback validation failed\n"); return 7;
    }
    if (munmap(memory, 4096) != 0) { perror("munmap"); return 8; }
    if (dlclose(image) != 0) { fprintf(stderr, "dlclose: %s\n", dlerror()); return 9; }
    puts("Mach-O guest ABI: load, init, relocation, mapping, callback and function table passed");
    return 0;
}
