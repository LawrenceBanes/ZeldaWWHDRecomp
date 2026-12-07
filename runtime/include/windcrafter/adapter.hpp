#pragma once

#include <cstdint>

namespace input { struct PadState; }
struct Cpu;

namespace windcrafter::adapter {

// Called after the host's ordinary camera/editor filters. The L3+R3 master chord and the
// temporary place/break buttons are consumed only while the crossover mode is active.
void filter_pad(input::PadState& pad);

// Called after Link's native execute step, on the game thread. Uses Link's pose and the
// already-loaded GLB actor/collision model; no second player or window is introduced.
void link_tick(Cpu* cpu, std::uint32_t link);

}  // namespace windcrafter::adapter
