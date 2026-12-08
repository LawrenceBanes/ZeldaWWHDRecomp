#pragma once

#include <cstdint>

namespace input { struct PadState; }
struct Cpu;

namespace windcrafter::adapter {

// Called after the host's ordinary camera/editor filters. The L3+R3 master chord and the
// temporary place/break buttons are consumed only while the crossover mode is active.
void filter_pad(input::PadState& pad);

// Temporary iPhone/iPad overlay actions. They feed the same edge-triggered path as keyboard input.
bool touch_mode_enabled();
void touch_set_mode(bool enabled);
void touch_place();
void touch_break();
void touch_hotbar(int delta);

// Called after Link's native execute step, on the game thread. Uses Link's pose and the
// already-loaded GLB actor/collision model; no second player or window is introduced.
void link_tick(Cpu* cpu, std::uint32_t link);

}  // namespace windcrafter::adapter
