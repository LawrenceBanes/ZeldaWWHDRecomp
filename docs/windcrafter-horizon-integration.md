# WindCrafter HD — Horizon runtime integration

**Status:** the real Horizon runtime bridge is implemented and its gameplay handlers, typed host pose, exact view ray, block persistence, and break path have been exercised headlessly. A separate Vulkan WWHD build links the bridge and is ready for later live input/visual validation. The game window is closed while the user is unavailable to test.

## Ownership

Wind Waker remains the sole authority for Link, camera, combat, quests, authored island/dungeon presentation and campaign progression. Horizon supplies Minecraft's block and item registries, inventory, block behavior, world state, simulation and persistence. Link's host pose and interaction intent enter Horizon; Horizon state changes return through an in-process bridge to WWHD's existing renderer and native collision hooks.

Mission 02 remains a verified host integration prototype: its Link/camera targeting, native actor rendering and collision registration/removal paths are valuable host seams. Its standalone `WorldStore`, block identifier behavior and save format are test fixtures and migration aids; they must not grow into an independent Minecraft implementation or production source of world state.

## Installed runtime inventory

The user profile is `/home/larry/.local/share/horizon`. It contains Horizon's live configuration, logs, mods, saved game data, resource caches and generated data, rather than a source checkout. The latest profile log identifies **Horizon Nightly 2026-12-06 · 11cd443**, Minecraft Java **26.3**, protocol **777**, data version **5023**, and a Vulkan session on the RTX 3080. It reports 35,723 block states, 1,658 items and 67 biomes. Private world names and account data are intentionally not copied into this report.

The desktop executable and supporting runtime files are installed separately under:

`/home/larry/.local/share/horizon-launcher/versions/nightly-2026-12-06-11cd443-mirror.2/`

`horizon-client` is an x86-64 ELF executable (SHA-256 `26389f7d96ee0f60cfa7c46eea9919a8b2ea496af4c18066c6486fa957af723a`). The bundle also includes Horizon CLI/server/preparation tools, a WASM runtime module, licensing, preparation tools and `research-lock.json`. The launcher itself is separately installed at `/home/larry/Downloads/horizon-launcher-linux-x86_64/horizon-launcher`. The profile's `.horizon-cache` contains serialized block/behavior/resource-pack caches and compiled Wasmtime mod artifacts; those are generated runtime data, not Rust source.

The profile and bundle establish the installed runtime and its content/version identity. The log's short source label `11cd443` has not been matched to a full Git commit; it must not be reported as an exact source revision. The inspected iOS source checkout is `/home/larry/Projects/horizon-ios` at `cd2fbebaac98c43dcaa9492e139bc787617895ff`, tag `ios-build-118.1`, remote `Kelly-Inc/horizon-ios`, license LGPL-3.0-or-later. It targets the same Minecraft data version, but that does **not** prove this checkout produced the installed desktop binary. A reproducible integration pin still needs a verified full source commit/build manifest.

## What Horizon already provides

- The real playable Horizon Rust client and world/gameplay implementation, including block/item rules, inventory, saving and simulation.
- Portable crates such as `horizon-core`, `horizon-world`, `horizon-items` and `horizon-client-core`.
- `horizon-client-render`'s CPU-side world/model/mesh path, currently coupled to the client renderer and resource loading.
- An internal integrated server running on a dedicated thread. The client joins it through an in-memory `Pipe`; Horizon also uses that path for its local split-screen player.
- Agent Control requests are queued to the game thread. `horizon-client/src/control.rs` already provides a process-local `Server::local()` and request sender; Horizon's existing command table covers world queries, inventory and vanilla block interactions.
- An iOS application build that links `horizon-official` for ARM64 and explicitly uses Metal. Its renderer is already native; iOS does not use the standalone desktop executable.

The existing crate named `horizon-ios` is **not** that game runtime. Its `staticlib` currently exports `horizon_probe`, which demonstrates Horizon random/math, palette and NBT code only. The game itself is built by the iOS workflow from `horizon-official`; `horizon-client` still owns the large gameplay `Game` type and integrated-server lifecycle. Thus there is no existing stable C ABI for WWHD to call into the real game session.

## Implemented Linux bridge

The `horizon-windcrafter-bridge` crate now builds a native static library and exposes `include/horizon_windcrafter_bridge.h`. Its C ABI starts Horizon's **real** game via `horizon_game::spawn_embedded`, submits monotonically sequenced typed Link poses, queues Horizon's existing control commands, returns authoritative command/status JSON, and owns returned strings until `wwhd_horizon_free`. The session runs on Horizon's required guest stack. Embedded startup validates that stack and never invokes the standalone Linux stack re-exec, so it cannot re-launch the WWHD executable. `--windcrafter-host` uses a private game root and process-local queue and does not create a Horizon socket, renderer, or second window.

The typed pose request travels through `horizon-client/src/control.rs`'s existing FIFO into Horizon's game thread. `game/runtime/control.rs` validates finite coordinates and sequence order, then updates the existing player position, velocity, yaw, pitch, and optional exact host targeting ray. That ray makes the in-game pick use Mission 02's Link-head origin and Wind Waker camera direction rather than a reconstructed Horizon camera. Commands such as `give`, `mouse right click`, `mouse left click`, `status`, and `save` still run through Horizon's own gameplay handlers. A new `getblocks X Y Z` control reads a block and its six neighbors in one queue round-trip.

WWHD's `WWHD_HORIZON_BRIDGE_LIB` CMake option links that static library into the native host. When Mission 02 block mode is active, its runtime maps Link's feet and camera ray into the existing Horizon world, sends typed pose updates, and forwards keyboard place/break input as Horizon mouse actions. For placement, Mission 02 compares one Horizon neighborhood snapshot before and after the click, then adds the actual changed grass-block coordinate to its native actor/collision path. For breaking, it reads the exact target state back from Horizon and removes the host actor when Horizon reports air. The local `WorldStore` remains only a render cache. In block mode, arrow keys are reserved for cycling Horizon hotbar slots; this reuses Horizon's inventory-selection handler. `WWHD_HORIZON_STARTER_ITEM=minecraft:grass_block` optionally grants a test stack via Horizon's real `give` handler on first pose, for sessions whose creative hotbar has no suitable block.

The host pose is mapped relative to the Horizon spawn position on first contact and then scaled at 100 WWHD units per block. This translation/scale is a development mapping, not a final shared-world coordinate policy. Horizon remains the source of block state and saving; Mission 02 does not persist gameplay blocks itself in bridge mode.

## Verification evidence

- Prepared the 26.3 native-client resources from the installed launcher's player-supplied files into `/home/larry/WWHD-Mission02-private/linux/horizon-resources`; the Horizon profile and installed runtime were not changed.
- Built the bridge from `/home/larry/Projects/horizon-ios` with Vulkan and Metal features and no GLES feature in the bridge dependency graph. The full runtime reported 35,723 block states, 1,658 items and 67 biomes.
- The in-process probe started Horizon in the same process, kept the native host working directory unchanged, received a typed pose acknowledgement, and read back the changed Horizon player position. A fresh isolated world then confirmed Horizon's right-click placed grass at `(-29, 70, 1)`, the save handler persisted it across process restart, a typed view ray from the host selected that exact block, and Horizon's left-click handler changed it to air.
- Horizon's own `give minecraft:grass_block 16` handler changed the held item. Its right-click handler placed a grass block at `(-22, 66, 10)` in the `WindCrafter Batch Test` world. The `getblocks` response identified that exact block.
- After `save` and `quit`, a separate probe process reopened that same private world and read the block back as `minecraft:grass_block`. A typed pose aimed at that persisted block, Horizon's left-click handler changed it to air, and the authoritative query confirmed `minecraft:air`.
- Compiled and linked a separate WWHD build at `/home/larry/WWHD-Mission02-private/linux/horizon-build/wwhd`; the original Mission 02 build was preserved. The linked executable started with Vulkan on the RTX 3080. The ordinary sandbox hid the GPU and selected llvmpipe; the host-device launch was then verified on NVIDIA.
- The computer-use inventory does not expose the launched window. Visible in-game startup, action, actor, and collision behavior therefore still needs later confirmation in the live WWHD window. The linked executable was tested on NVIDIA Vulkan, but this report does not claim that the Link-driven host path has been visually validated.

## Remaining work

1. In the Linux build, toggle Mission 02 block mode with **X+V**, cycle Horizon's hotbar with the arrow keys, place with **K/Space**, and break with **J**. Confirm Horizon startup/pose/action logs plus actor creation/removal and collision from WWHD. This live pass has not happened because the user is unavailable to operate the game until later.
2. Fix targeting or coordinate/actor issues found in that live pass. Current host actor conversion intentionally supports only grass blocks; expand model and collision data from Horizon after the first block is confirmed.
3. Surface Horizon inventory and block/item interactions through a Link-facing host UI; the present probe can query/give items, but WWHD does not yet render Horizon's inventory UI.
4. Persist/rehydrate native actor visibility from Horizon-owned state and reconcile world changes after scene transitions. Horizon saves are authoritative; Mission 02 currently updates the render cache on the live action path only.
5. Validate collision against Wind Waker actors and terrain, then add block types, inventory, and simulation events using Horizon's registries and handlers.
6. After Linux gameplay is stable, adapt the same in-process seam for the existing iOS ARM64/Metal workflow and validate it there. No iOS build or Metal session has been tested in this task.

## Source and reference links

- [Horizon iOS source](https://github.com/Kelly-Inc/horizon-ios/tree/cd2fbebaac98c43dcaa9492e139bc787617895ff)
- [Horizon native client architecture](https://github.com/Kelly-Inc/horizon-ios/blob/cd2fbebaac98c43dcaa9492e139bc787617895ff/docs/native-client.md)
- [Horizon layers and portable crates](https://github.com/Kelly-Inc/horizon-ios/blob/cd2fbebaac98c43dcaa9492e139bc787617895ff/docs/layers.md)
- [Minecraft-Ring bridge architecture](https://github.com/siddoff/Minecraft-Ring/blob/main/docs/development.md)
