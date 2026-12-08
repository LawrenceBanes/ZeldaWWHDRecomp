# WindCrafter HD — Mission 01 report

**Status:** Linux core and private vanilla boot validated; no in-game crossover block slice is claimed.

## Protected baseline

- Repository: `LawrenceBanes/ZeldaWWHDRecomp`, local branch `windcrafter/mission-01-foundation`.
- Baseline before mission work: `996a4486f01d03412d4369d8379e43c28da5126b` (`Fix UIKit touch settings compilation`), from `mission-09-touch-controls`; working tree was clean.
- The mission branch starts at that exact commit. Existing iOS/touch-control changes and private packages were left intact.
- Linux support is native: CMake selects the SDL3/Vulkan host and the project has a Linux workflow. That workflow uses `tools/recomp/stubgen.py`, so its executable and renderer smoke checks do **not** prove a game-bearing Linux build.
- Official upstream `ZeldaWWHDRecomp/ZeldaWWHDRecomp` was inspected at `ee0e94d76bc48660d3b4da05bcb86136b7a04ff7`; its README documents Linux x86-64/aarch64 support. The upstream decomp repository was at `1beef1dfd2bad91b5a579711823d5e868b7a1d13`; this checkout's submodule is pinned to `a13ed11cb3c26b4f66a926c19094b39e0cb148d7`.
- Before this mission there was no local Linux `wwhd` executable. The USA source dump and private assets are available at `/home/larry/WWHD-Mission01-private/game`; no extraction is needed. The source RPX SHA-256 is recorded locally as `c4f0ab300542e0bfc462696850534e71db2ad02288a7eb55e5a4cd4062f16153`.

## Horizon material audit

The earlier literal path `/home/larry/WindCrafter HD/Horizon Games Fi` did not exist; that older audit inspected a separate extracted Documents tree. The current installed profile at `/home/larry/.local/share/horizon` and its adjacent runtime bundle are inventoried in [the Horizon integration report](windcrafter-horizon-integration.md). The profile is not a source checkout. Its latest log identifies Horizon Nightly 2026-12-06 · `11cd443` and Minecraft Java 26.3/data version 5023, but the short label has not been resolved to an exact full source commit.

The closest matching source is the current [Kelly-Inc/horizon-ios](https://github.com/Kelly-Inc/horizon-ios) fork of `horizon-rust/horizon`, pinned for this audit at `cd2fbebaac98c43dcaa9492e139bc787617895ff` (LGPL-3.0-or-later). The export identifies Minecraft 26.3 but does not contain a source commit or app build identity, so this is a version match, not proof that this exact commit produced the installed app. The other candidate, [Hocine123321/iMC-Horizon](https://github.com/Hocine123321/iMC-Horizon), is pinned at `4e188f5c670c0e91d35c679dbac218fb2d754a80`; its README describes a distinct iOS port and a Horizon snapshot at upstream commit `2832168`. Its wrapper is MIT-licensed, but the vendored engine and third-party notices still require per-file review before reuse.


The audited Kelly tree has meaningful reusable Rust crates, including `horizon-world` (Anvil region/chunk storage and block-state records), `horizon-items`, real Horizon gameplay, and the block/model mesher under `horizon-client-render`. The iOS workflow builds the actual `horizon-official` game for ARM64/Metal; the separate `horizon-ios` static library only exports a small subsystem probe. The integrated server already runs in-process on a server thread and the client attaches through an in-memory connection, but the gameplay `Game` and integrated-server lifecycle are internal to the client crate. There is no stable host-facing C ABI for an external application. An in-process WWHD adapter therefore needs a small extraction/exposure at the existing gameplay/server seam and a Link-as-host-player bridge. It should keep Horizon's window/renderer/input loop out of the embedded path and feed Horizon-derived state through WWHD's established Vulkan/Metal host paths. Do not start a separate desktop client or implement Minecraft mechanics in the host.

## Crossover research matrix

Pins below are the default-branch `HEAD` values read on 2026-12-06. No external code has been copied into this project.

| Project and pin | License / implementation evidence | Decision for WindCrafter |
|---|---|---|
| [minecraft-crossover-bridge](https://github.com/justbustin/minecraft-crossover-bridge/commit/d1723873ec8f370389cf19f74fac455b9e581321), `d1723873…` | MIT. `docs/how-it-works.md`, `monster-hunter-world/mhw-bridge/include/bridge_protocol.h`: Fabric guest and Windows DLL exchange camera, host collision rays, entities, damage, color and depth through shared memory; host composites at Present. Guest owns its player/camera. | Pixel/depth compositing and seqlock/ring design are useful references. Do not adopt its Windows/CrossOver hooks or second-player camera ownership. |
| [Minecraft-Ring](https://github.com/siddoff/Minecraft-Ring/commit/711015afa67ab25c7b9597c68038718d1cef322e), `711015af…` | MIT; derived from the bridge above; its `bridge-base/elden-ring/er-bridge` and Fabric sources use a Windows DLL and shared-memory protocol. Its README documents host depth compositing, terrain sampling and offline gameplay. | Good lifecycle and collision-sampling examples, but camera/player and game-specific Windows integration conflict with Link remaining authoritative. |
| [SkyCraft](https://github.com/chasmlol/SkyCraft/commit/bfcaf178524b92c2cdeb88e4ce0f13ef9ded6f32), `bfcaf178…` | MIT. `protocol/skycraft_protocol.h`, Skyrim SKSE plugin and Fabric mod. The host sends collision geometry; the guest Minecraft renderer supplies meshes and Minecraft owns movement, inventory and camera. | Mesh transfer is the closest rendering precedent. Reuse no code now: its Java/Fabric guest and movement authority do not fit the product boundary. |
| [ArkWeb](https://github.com/luki-1/ArkWeb/commit/17ec697bd431fce96a60fff1075f7e399d296058), `17ec697b…` | No repository license was exposed in the inspected tree. C++ host DLLs and a Python geometry streamer join Spider-Man Remastered and Arkham Knight; `PHASE1.md` documents collision/geometry investigations. | Coordinates and geometry-streaming are research leads only. No code reuse without an explicit license. |
| [Minecraft-X-HalfLife](https://github.com/SawyerTheNerd/Minecraft-X-HalfLife/commit/fecf40cfbbdc22b30e7a4f31d8d221923d546532), `fecf40cf…` | One-commit repository; no root license found. `README.md` says it ports SkyCraft, downloads the Half-Life SDK and pinned SkyCraft, and routes Half-Life player position through Minecraft physics. | Useful source lineage and porting notes; no code reuse because licensing is unclear and it makes Minecraft the player controller. |
| [GalaxyCraft](https://github.com/M0uidev/GalaxyCraft/commit/a716b53e451af2d6ca5b8882ec8de32b3b9e4478), `a716b53e…` | MIT. `protocol/galaxycraft_protocol.h`, patched Dolphin, Syati module and Fabric mod share world state; Mario is adapted to Minecraft movement and the host draws voxel geometry. The README reports Linux development and gameplay. | Strong evidence that native geometry and collision can be integrated, but its patched emulator/game module and Mario camera/player model are not portable to this native recompile. |
| [MCInBlender](https://github.com/CS-LX/MCInBlender/commit/5827664fbde01d0cb81e8b263ade5aee62123d70), `5827664f…` | MIT with SkyCraft and third-party notices. Blender owns the viewport, camera, input, mesh display and scene collision; hidden Java Minecraft owns simulation/UI. Source README describes Windows x64 support. | Supports host-rendered mesh approach, but the Blender adapter and Windows/Java process boundary do not apply. |
| [LibertyCraft](https://github.com/mrborghini/libertycraft/commit/dd33058742d891d6138f379e62d7af93e110a418), `dd330587…` | Root MIT; `asi/` plugin GPL-3.0 due to IV-SDK; SkyCraft-derived Fabric guest. GTA IV owns the picture/camera while Minecraft drives player state. | Useful real-game integration comparison. No adoption: guest owns movement, API is Windows-specific, and the GPL plugin is not a suitable dependency for this project. |
| [Passthrough bridge spectrum](https://martianlee.github.io/posts/2026-10-08-passthrough-bridge-spectrum), 2026-10-08 | Research article, not an implementation/license. Its stated scope is static code reading, not launched gameplay. It separates pixel, mesh, logic-only and no-bridge approaches. | Use as a taxonomy, not proof. It supports preferring host-native geometry for visual integration while minimizing per-frame bridge data. |

Across these projects the host/guest ownership varies, but most let Minecraft own the player. WindCrafter keeps Wind Waker as the sole player, camera, health and native-item authority. The chosen direction is therefore a small in-process adapter: scene-scoped voxel state and meshes go to Wind Waker's renderer/collision hooks; no guest player, window, framebuffer bridge or network protocol is required.

## Foundation implemented

`runtime/include/windcrafter/core.hpp` and `runtime/src/windcrafter_core.cpp` define the first platform-neutral core layer. It includes:

- a versioned host descriptor and required capability negotiation;
- a default-disabled `Config` and session object that does not allocate per-session world state until enabled, and releases it on disable;
- measured-scale/axis/origin coordinate conversion with floor semantics for negative positions;
- a scene/save-namespaced block store, 16-block dirty regions, bounded version-1 little-endian serialization, CRC validation, size/count limits, and same-directory temporary-file replacement;
- a fixed-step 20 TPS clock with three-step catch-up bound and pause reset.

The Wind Waker app settings, Horizon adapter, rendering, collision, input/UI and inventory are not wired to this core yet. In particular, `Config` is a core default, not a user-visible persistent app preference. No Horizon code or Minecraft resources were copied into the repository.

The Horizon-first ownership plan is documented in [windcrafter-architecture.md](windcrafter-architecture.md) and [the integration report](windcrafter-horizon-integration.md). The focused test in `tests/windcrafter_core_test.cpp` covers the old host prototype's default-disabled lifecycle, capability rejection, coordinate conversion, scene isolation, local place/remove, dirty-region invalidation, local save round-trip and bounded/pause-aware ticks. It uses deterministic host metadata; it is not Horizon integration or gameplay evidence. Retain this fixture to exercise host hooks, but do not treat its `WorldStore` or save file as the product Minecraft world.

## Baselines and validation

### Linux

The reproducible source path uses the existing USA RPX and keeps all game-derived output private:

```sh
cd /home/larry/Projects/wwhd-ios
python3 tools/recomp/recomp.py \
  /home/larry/WWHD-Mission01-private/game/code/cking.rpx \
  /home/larry/WWHD-Mission10-private/linux/gen
cmake -S . -B /home/larry/WWHD-Mission10-private/linux/build -G Ninja \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DGEN_DIR=/home/larry/WWHD-Mission10-private/linux/gen -DWWHD_SETUP_GUI=ON
  cmake --build /home/larry/WWHD-Mission10-private/linux/build --target wwhd -j 8
```

Recompilation completed for USA: 39,713 functions, 78 generated C units and 397/408 imports used. The actual game-bearing `wwhd` target built successfully with Clang 23.1.5 and the local SDL3/Vulkan dependencies. The renderer smoke test passed device upload, clear, blit, depth, triangle and present paths, including stereo, UBO, scan and HDR checks. It selected Vulkan `llvmpipe` software rendering. The NVIDIA ICD could not enumerate a GPU, `nvidia-smi` could not communicate with a driver, and `/dev/nvidia*` devices were absent, so hardware performance and NVIDIA rendering remain unverified.

The built executable was launched on the Wayland desktop with the extracted USA game tree and fresh private save/config/data directories. It recognized the USA RPX, loaded translated guest code, initialized audio and Vulkan, started Wii U threads and reached the game's save-created screen. The isolated test save was generated outside the user's existing save tree. This confirms a real game-bearing Linux startup and private asset acceptance, but not controllable in-world gameplay or a representative crossover scene. The host's existing Linux CI remains game-free.

The focused core test was built and passed through CTest (`windcrafter_core`, 1/1); it also passed a direct Clang build with `-Wall -Wextra -Werror`. `git diff --check` passed. These checks validate only the platform-neutral contracts and Linux compilation; they do not establish iOS compilation, Horizon integration, or gameplay.

### iOS

The existing private Mission 09 package is still present at `/home/larry/WWHD-Mission09-private/WindWakerHD-Mission09-touch-controls.ipa` and mirrored at `/home/larry/iOS-Builds/Wind-Waker-HD/WindWakerHD-Mission09-touch-controls.ipa`. Its Airbridge manifest ties it to the baseline commit and records external game assets and unsigned SideStore installation; the shared relative path is `Wind-Waker-HD/WindWakerHD-Mission09-touch-controls.ipa`. I verified the ZIP, iOS 17.0 minimum, `iPhoneOS` platform metadata, external asset index, and absence of bundled `game/`, provisioning profile and code signature. Physical-device validation remains pending. This Linux host has no `xcodebuild`, `xcrun`, or Apple SDK, so it cannot reproduce the real Apple-toolchain build. The current iOS workflow is game-free CI; it is not a substitute for private-asset packaging or device testing. The Mission 09 IPA remains the vanilla/touch-controls fallback and was not replaced.

## Feature status by platform

| Platform | Verified here | Compiled only / pending | Not implemented or blocked |
|---|---|---|---|
| Linux x86-64 | USA recompilation; game-bearing `wwhd` target; focused core CTest; Vulkan renderer smoke under Wayland; actual private-game startup to save-created screen. | Vulkan software renderer only (`llvmpipe`); NVIDIA device/driver unavailable. | No in-game core wiring, Horizon simulation, block render/collision, input/UI, persisted setting, performance comparison or controllable gameplay validation. |
| iOS ARM64 | Existing private unsigned Mission 09 IPA and its baseline manifest are present. Its ZIP and metadata checks pass. | Core/header are written in portable C++ but were not built with Apple's toolchain in this session. | No Mission 01 IPA, no WindCrafter app setting/adapter, and no new physical-device test; this Linux host lacks `xcodebuild`, `xcrun` and Apple SDK. |

No frame-time, CPU/GPU, memory, mesh or collision measurements have been taken. The core test does not establish playability, dual-platform compilation, or Horizon parity.

## Next recommended work

1. Confirm the intended Horizon source lineage and identify a reproducible headless simulation/mesh call. The supplied Documents export contains resources but no engine binary or source revision, and the candidate client currently owns its window/render loop.
2. Build a small Horizon Rust/C boundary and demonstrate one real block state and mesh on both Linux and iOS before connecting gameplay. Keep dependency notices and LGPL obligations intact.
3. Audit Wind Waker's draw and dynamic-collision lifetimes, then measure Link/world scale and stable scene identity before implementing a host-owned block geometry test path.
4. Add a persisted, visible master setting defaulting off and validate input routing/lifecycle cleanup. Obtain an Apple-toolchain build and device validation before publishing any new IPA.

The smallest real block slice remains open. This report distinguishes its core tests from any future compiled-only or gameplay evidence.
