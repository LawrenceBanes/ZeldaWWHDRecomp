# WindCrafter HD architecture

**Status:** Mission 02 proves the WWHD host hooks. Horizon's real runtime is now the required source for Minecraft state and mechanics; the Rust/C bridge is not wired yet. See [the Horizon integration plan](windcrafter-horizon-integration.md).

## Ownership rules

| State or system | Authority |
|---|---|
| Link position, movement, camera, combat, quests, authored world and campaign progression | Wind Waker HD |
| Minecraft blocks, item registry, inventory, mechanics, world simulation and durable Minecraft state | Horizon runtime and its normal world/save data |
| Native presentation and collision hooks for Horizon state | Wind Waker HD |
| Host-to-Horizon input snapshot and Horizon-to-host presentation deltas | Versioned in-process bridge |
| Frame scheduling and scene transitions | Wind Waker lifecycle; Horizon receives bounded, ordered updates |

The crossover never spawns a second playable character or player controller. Horizon consumes Link's authoritative pose and interaction intent as its host player context; it cannot move Link or own the camera, combat, quests or campaign health. The Mission 02 `WorldStore` is retained as a host-hook fixture and migration aid, not a competing Minecraft world authority.

## Layer boundaries

### Host-hook fixture core

Implemented in `runtime/include/windcrafter/core.hpp` and `runtime/src/windcrafter_core.cpp`:

- core ABI version and host capability descriptor;
- default-disabled session gate;
- explicit scene identity and coordinate-frame conversion;
- scene-scoped block records and dirty 16-block regions;
- bounded, versioned architecture-independent save encoding/decoding;
- fixed 20 TPS scheduler with bounded catch-up.

This code has no Zelda IDs, actor pointers, guest-memory addresses, renderer API, SDL/Metal/Vulkan type, window, or filesystem data paths. Its local `WorldStore` exists to exercise host hooks and serialization; it is not the product's Minecraft world. The future runtime bridge must hand Horizon updates to the WWHD game thread through a bounded queue rather than sharing engine state across render/simulation threads.

### Horizon runtime bridge (planned)

Pin the exact Horizon source revision and preserve its LGPL and dependency notices. Extend Horizon's iOS Rust/native boundary with a narrow versioned C ABI, opaque runtime/session handle, fixed-width values and bounded buffers. Send Link's scene identity, transformed pose, camera ray/hit and discrete host actions into Horizon; return Horizon-owned inventory snapshots, block-state deltas, collision/model facts and simulation events. Rust allocations, engine pointers and guest pointers never cross the ABI. Horizon must not create another window or OS input loop in this mode. Do not implement Minecraft rules in the WWHD adapter.

Current source audit confirms the full Horizon client is already a native Rust game linked into its iOS application, with a Metal backend. Its portable crates include real block/item/world formats, while gameplay is still in the client crate and the in-process integrated server is internal to that client. The separate `horizon-ios` static library only probes math, palettes and NBT; it is not the gameplay engine. The smallest practical source change is to extract an embeddable gameplay/session entry point from Horizon's client loop and let the host attach Link to the existing integrated server using an internal memory connection or a dedicated host-player interface. Keep Horizon's renderer out of this path and feed Horizon's CPU world/model results through the existing WWHD Vulkan/Metal host hooks. The extraction must continue to use Horizon's actual item, world and gameplay code.

### Wind Waker host adapter (planned)

The host adapter owns all game-specific code and is the only layer allowed to see stage/room names, guest addresses, Link actor state, camera matrices, GX2/Vulkan/Metal submission, native collision registration or controller/touch events. It translates those into core scene IDs, coordinate frames and capability bits. Any guest-memory access must use the existing ABI/HLE registry and validate the active game build; the core never receives a PPC pointer.

For rendering, submit Horizon-derived Minecraft section meshes through the native game frame and camera/depth path. Preserve opaque/cutout/transparent ordering and avoid a second renderer or framebuffer compositor. For collision, reuse Mission 02's native dynamic collision interface after auditing ownership, lifetime and removal behavior. Horizon remains authoritative for block state; WWHD consumes its deltas and collision/model facts. If the existing API cannot safely register a change, keep that change unavailable rather than adding duplicate block rules or physics.

## Host contract and feature negotiation

The existing versioned `HostDescriptor` and `supports_block_building` check belong to the host-hook fixture. Production capability negotiation must also require an attached Horizon session and actual Horizon block/item/world APIs. A host missing native presentation or collision capabilities must reject those operations; it must not silently substitute local Minecraft behavior. Input routing, native item actions, damage, audio and lights remain extensions and must not be faked.

Core-to-adapter calls should be synchronous only for bounded pure queries. Expensive mesh rebuilds, file IO and broad collision scans stay off the render thread. The host drains a bounded queue on its established game thread and reports completion or rejection by stable operation ID. Shutdown must unregister collision and render resources before dropping adapter-owned storage.

## Coordinates and scenes

`CoordinateFrame` records host origin, host units per Minecraft block, axis permutation/sign and integer block origin. The scale must be measured against Link and host geometry; there is no guessed default suitable for gameplay. `world_to_cell` uses floor semantics, so positions just below zero map to the preceding cell. Validate finite values, a complete axis permutation, signs of ±1 and a positive measured scale. The current conversion tests establish only fixture behavior.

`SceneIdentity` contains host, native save/world slot and stage/room identity. It prevents a dungeon room or island-local coordinate space from aliasing another scene. The host adapter creates stable IDs and changes them at safe scene boundaries. Production block state and persistence remain in Horizon's world/session model; WindCrafter stores only its own settings and host-to-world mapping metadata.

## Persistence

Mission 02's `WCHDSAVE` store is a prototype format for host-hook testing only. Production Minecraft blocks and inventory must be saved through Horizon's world/save APIs and stable registry names; do not grow a second persistence format into the product path. Keep WindCrafter settings separate from both the WWHD campaign save and Horizon world data.

## Lifecycle and controls

The current `Config{}` and `Session::configure` are fixture lifecycle APIs. They keep the host-hook exercise default-disabled, but do not start Horizon or represent a production integration. App settings persistence, a visible user control, Horizon session lifecycle and scene reload/restart policy remain unimplemented. The target is a safe transition at a scene boundary with the Horizon session and native render/collision resources retired together.

The eventual control adapter must preserve existing Zelda input, recognize configurable edge-triggered chords without leaking partial presses, and rearm after release/focus changes. L3+R3 remains a candidate only after the actual iOS/Linux mapping is inspected. The touch inventory control must use the existing touch-layout configuration. No control or placeholder inventory UI has been added yet.

## Horizon-first integration path

1. Pin and record the installed/runtime source provenance; build only from a matching source revision.
2. Extract the smallest Horizon-owned embedded gameplay session that loads real Minecraft block/item/world registries without a second window or player controller.
3. Define and implement the in-process Link snapshot/action and Horizon state-delta ABI; exercise it on Linux.
4. Route one real Horizon block placement/break and inventory update from Link through the bridge and back to the verified native WWHD actor/collision hooks.
5. Verify persistence by saving/reloading with Horizon's normal world format; then test Link collision and scene cleanup.
6. Keep Vulkan/Metal render compatibility and prove the iOS workflow can link the combined app before expanding gameplay scope.

At each step, compare the disabled game to the unchanged vanilla baseline. Automated core tests are not evidence of any step above having run in gameplay.
