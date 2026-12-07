# WindCrafter HD architecture

**Status:** core data contracts are implemented; host and Horizon adapters below are the target design and are not wired to gameplay yet.

## Ownership rules

| State or system | Authority |
|---|---|
| Link position, movement, camera, health, native actors, native items and campaign progression | Wind Waker |
| Minecraft block/item identifiers and behavior | Pinned Horizon adapter, once a headless boundary exists |
| Placed construction, Minecraft containers and crossover settings | Separate versioned WindCrafter store |
| Frame scheduling and scene transitions | Wind Waker lifecycle; Horizon receives bounded updates |

The crossover never spawns a second player controller. A Horizon-side player context, if required by the selected engine subset, is a proxy populated from Link's pose and host-targeting ray; it cannot move Link or own camera/health.

## Layer boundaries

### Reusable core

Implemented in `runtime/include/windcrafter/core.hpp` and `runtime/src/windcrafter_core.cpp`:

- core ABI version and host capability descriptor;
- default-disabled session gate;
- explicit scene identity and coordinate-frame conversion;
- scene-scoped block records and dirty 16-block regions;
- bounded, versioned architecture-independent save encoding/decoding;
- fixed 20 TPS scheduler with bounded catch-up.

This code has no Zelda IDs, actor pointers, guest-memory addresses, renderer API, SDL/Metal/Vulkan type, window, or filesystem data paths. The current `WorldStore` is single-thread-owned; the future host adapter must hand changes to the game thread through a bounded queue rather than sharing the maps across render/simulation threads.

### Horizon adapter (planned)

Pin the exact upstream/fork revision and keep its LGPL notices and dependency notices. The preferred first boundary is a narrow Rust static library with a versioned C ABI, opaque adapter handle, fixed-width values, explicit ownership, and caller-provided buffers for bounded block/mesh records. No Rust allocation or raw guest pointer crosses the ABI. The adapter should expose only the block state lookup, place/break semantics, collision shapes and mesh/texture data needed by the slice; it should not create a window, accept OS input, choose camera/player state, or run unrelated mob/redstone/survival systems.

Current source audit shows that Horizon has reusable crates but no stable in-process ABI. The world-storage crate is not a complete gameplay engine, while the playable client library depends on both `winit` and `wgpu`. The source fork and resource export do not establish that a headless subset already exists. A small isolated build probe of the candidate crates is required before choosing exact Cargo dependencies or claiming an integration.

### Wind Waker host adapter (planned)

The host adapter owns all game-specific code and is the only layer allowed to see stage/room names, guest addresses, Link actor state, camera matrices, GX2/Vulkan/Metal submission, native collision registration or controller/touch events. It translates those into core scene IDs, coordinate frames and capability bits. Any guest-memory access must use the existing ABI/HLE registry and validate the active game build; the core never receives a PPC pointer.

For rendering, submit only dirty Minecraft section meshes through the native game frame and camera/depth path. Preserve opaque/cutout/transparent ordering and avoid a second renderer or framebuffer compositor. For collision, use the native dynamic collision interface after auditing ownership, lifetime and removal behavior. If the existing API cannot safely register a placed block, the feature stays unavailable rather than adding a second physics controller.

## Host contract and feature negotiation

`HostDescriptor` is versioned and advertises optional capabilities. The implemented `supports_block_building` check requires scene identity, coordinate frame, player pose, camera ray, host rendering, host collision and persistence. A host without those capabilities can still use a later read-only or menu-only feature; it cannot start the building session. Input routing, native item actions, damage, audio and lights remain optional extensions and must not be faked.

Core-to-adapter calls should be synchronous only for bounded pure queries. Expensive mesh rebuilds, file IO and broad collision scans stay off the render thread. The host drains a bounded queue on its established game thread and reports completion or rejection by stable operation ID. Shutdown must unregister collision and render resources before dropping adapter-owned storage.

## Coordinates and scenes

`CoordinateFrame` records host origin, host units per Minecraft block, axis permutation/sign and integer block origin. The scale must be measured against Link and host geometry; there is no guessed default suitable for gameplay. `world_to_cell` uses floor semantics, so positions just below zero map to the preceding cell. Validate finite values, a complete axis permutation, signs of ±1 and a positive measured scale.

`SceneIdentity` contains host, native save/world slot and stage/room identity. It prevents a dungeon room or island-local coordinate space from aliasing another scene. The host adapter creates stable IDs and changes them at safe scene boundaries. Constructions remain stored when the feature is disabled and are loaded only when a compatible enabled session starts.

## Persistence

The initial core save format is little-endian `WCHDSAVE`, schema version 1, bounded to 64 MiB and 1,000,000 blocks, with UTF-8 scene IDs and CRC-32. Unknown versions, invalid IDs, duplicate cells, invalid block IDs, bad checksums, truncation and oversized inputs are rejected. `save_atomic` writes a sibling temporary file and renames it over the destination; callers must choose an app-owned per-slot path, not the native Zelda save file.

Version 1 is a foundation, not the final migration system. Before transferring saves between platforms, add explicit schema migration functions, stable Horizon registry-name mapping rather than transient numeric state IDs, and host storage hooks. The checksum detects accidental corruption; it is not an authentication mechanism.

## Lifecycle and controls

`Config{}` is disabled by default. `Session::configure` allocates the in-memory store only when enabled and the required host capabilities exist; `disable` destroys session memory and leaves serialized data untouched. App settings persistence, a visible user control, scene reload/restart policy and actual runtime invocation remain unimplemented. The target is a safe live transition at a scene boundary, with a restart fallback if native render/collision resources cannot be rebuilt safely.

The eventual control adapter must preserve existing Zelda input, recognize configurable edge-triggered chords without leaking partial presses, and rearm after release/focus changes. L3+R3 remains a candidate only after the actual iOS/Linux mapping is inspected. The touch inventory control must use the existing touch-layout configuration. No control or placeholder inventory UI has been added yet.

## Future vertical-slice path

1. Load one real Horizon block state through the pinned adapter, with the feature off proving no adapter initialization.
2. Put one safe test block in a scene-scoped store and convert it with a measured frame.
3. Build one correct native host mesh and confirm depth occlusion with vanilla geometry.
4. Register/remove native dynamic collision and test Link standing, walking, camera and scene transitions.
5. Add targeting preview, placement/removal input and safe scene persistence.
6. Only then add the visible unified inventory and native item proxies.

At each step, compare the disabled game to the unchanged vanilla baseline. Automated core tests are not evidence of any step above having run in gameplay.
