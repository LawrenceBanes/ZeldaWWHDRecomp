#pragma once

#include <cstdint>
#include "ppc.h"
#include "wwhd_game_module_abi.h"

struct WWHDModuleEvent {
    uint32_t kind;
    uint32_t address;
    PpcFunc function;
};

const WWHDModuleEvent* wwhd_game_module_events(unsigned* count);
void wwhd_game_module_call(Cpu* cpu, uint32_t address, int original);
bool wwhd_game_module_load();
