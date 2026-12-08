# WindCrafter HD Mission 02 — First Contact

## Architecture scope correction

Mission 02 is preserved as a verified **WWHD host integration prototype**, not as a standalone Minecraft implementation. The block actor, Link/camera targeting, render path and native collision registration are reusable host hooks. The current C++ `WorldStore`, local Minecraft block behavior and `blocks.bin` format are fixtures/migration aids only. Horizon's actual runtime must own Minecraft block/item registries, inventory, simulation, world state and durable world persistence. New Minecraft mechanics should wait until the in-process Horizon bridge is communicating through these hooks. See [the Horizon integration report](windcrafter-horizon-integration.md).

## Current result

Branch `windcrafter/mission-02-first-contact` is based on Mission 01 commit `bbe2a729`.
Commit `3f359f4b` adds stable string block IDs with a v1 save migration, section mesh
generation, block ray queries, and a re-armed controller chord latch. The runtime adapter
is checkpointed locally at `cad833c7238ea5d371449b48f96a7755aa0c74af` in
`runtime/src/windcrafter_runtime.cpp` and `runtime/include/windcrafter/adapter.hpp`, with
Link/input hook points in `runtime/src/mods/camera.cpp`.

The feature is off by default and only responds in a loaded quest, never in title or file
select. L3+R3 toggles creative block mode; while it is active, A places and B breaks. The
default keyboard mapping is X+V together to toggle, K or Space to place, and J to break.
WASD moves Link; arrow keys turn the camera. The adapter reads Link's game-thread position
and heading, uses a 450-unit DDA ray with a bounded nearest-block fallback for breaking, and
creates/removes the existing textured GLB through the native world-actor path. Empty-space
placement targets four blocks ahead to clear authored island objects while staying inside
reach. Saved crossover blocks live in `WindCrafter/blocks.bin` under the host config directory,
separate from the campaign save.

A private package using the operator-supplied Minecraft 26.3 grass textures passes
`tools/story_mods/actor_model.py`: four 64×64 textures, 20 render triangles, and 12
collision triangles. It loads a static actor in Great Sea room 12. The package, derived
textures, generated model, saves, and logs remain under
`/home/larry/WWHD-Mission02-private/`.

The final scripted keyboard run loaded the imported slot 1 save into Ganon's Tower, rendered
Link, and exercised two place/break cycles through the native actor system. The corrected
frame capture shows the grass band on top; after breaking, the later capture has no block.
The current camera-ray implementation uses the live camera target direction from Link's
upper body. `final-test5/launch-final.log` records a direct hit on `(0,0,-4)`, face `(0,0,1)`,
at 3.0 blocks, then removal of that same cell. The earlier fallback-based result is
superseded by this direct-ray test.

One isolated run saved a single GanonM grass block to `final-test/user/WindCrafter/blocks.bin`
(79 bytes, save format v2, cell `(0,0,-4)`). This confirms the write path and payload. A
fresh process with that file in a separate profile reached the title and file-selection flow;
captures confirm Quest Log 1 is Ganon's Tower with 20 hearts. It had not yet entered the room
or logged the store load and actor respawn when this check ended. A separate movement/collision
run also ended before its scripted placement, so solid player collision has not been verified
in live gameplay. The model package contains 12 collision triangles and the native actor path
assigns that model as its collision mesh; this is setup evidence, not a collision pass.

## Test save installed in slot 1

The community archive linked from [WiiU Game Saves for Cemu](https://chriztr.github.io/wiiu-game-saves-for-cemu/)
contains three Wind Waker HD quest logs. The third log is labeled the normal-quest 100%
save. Its parsed contents show 20/20 hearts, the full Master Sword, Mirror Shield, eight
Triforce shards, all three pearls, all six dungeon bosses defeated, 49/49 islands charted,
and 61 charts. That log was copied into slot 1 of the isolated Linux profile while retaining
the existing slots 2 and 3. The previous `cking.sav` is backed up as
`/home/larry/WWHD-Mission02-private/linux/save/user/cking.sav.before-windcrafter-100pct.bak`.

The downloaded archive and extracted files are under `/tmp/wwhd-100-save/` and
`/tmp/zeldawwhd_100percent.zip`; the installed save is
`/home/larry/WWHD-Mission02-private/linux/save/user/cking.sav`.

## Linux build and isolated launch

Game-bearing executable:
`/home/larry/WWHD-Mission02-private/linux/build/wwhd`

Generated guest code:
`/home/larry/WWHD-Mission02-private/linux/gen`

Private actor package:
`/home/larry/WWHD-Mission02-private/linux/manager/Mods/windcrafter-grass-block`

For native NVIDIA selection, do not set `VK_ICD_FILENAMES`; the operator's supplied log
shows the RTX 3080 selected by their existing executable. Automated validation forced
llvmpipe, not that GPU. Use the private binary and profile below to test this source build;
the operator's Mission 10 executable was not replaced. Its private save, config, guest build
config, and user directories are separated from the everyday profile:

```bash
mkdir -p /home/larry/WWHD-Mission02-private/linux/save
WWHD_CODE_MODS=1 \
WWHD_GUEST_BUILD_CONFIG=/home/larry/WWHD-Mission02-private/linux/guest-sdk.json \
WWHD_MOD_MANAGER_DIR=/home/larry/WWHD-Mission02-private/linux/manager \
WWHD_USER_DIR=/home/larry/WWHD-Mission02-private/linux/user \
XDG_DATA_HOME=/home/larry/WWHD-Mission02-private/linux/data \
XDG_CONFIG_HOME=/home/larry/WWHD-Mission02-private/linux/config \
/home/larry/WWHD-Mission02-private/linux/build/wwhd \
  --game /home/larry/WWHD-Mission01-private/game \
  --save /home/larry/WWHD-Mission02-private/linux/save \
  --renderer vulkan
```

Continue slot 1 into a quest. With a controller, press L3+R3 to enable creative block mode,
then A to place and B to break. With the default keyboard mapping, hold X+V together to
toggle, tap K or Space to place, and tap J to break. Press the chord again to leave the mode.
A successful placement is persisted to the separate crossover save. The final automated
keyboard run used an isolated profile and did not alter the campaign save.

## iOS status

Deferred per the user's direction. iOS packaging will use the existing GitHub workflow after
the Linux gameplay slice is together; no iOS artifact was created.

## Verification

- `cmake --build /home/larry/WWHD-Mission02-private/linux/build --target wwhd -j 8` — linked
  the x86-64 executable with the runtime adapter.
- `ctest --test-dir /home/larry/WWHD-Mission02-private/linux/build --output-on-failure -R '^windcrafter_core$'`
  — 1/1 passed.
- Standalone `clang++ -fsanitize=address,undefined` core test — passed before the runtime
  adapter integration.
- Private model conversion — refreshed the actor archive from the flipped-side-UV GLB;
  converter reports 20 render triangles, 12 collision triangles, and four 64×64 textures.
- Software Vulkan scripted gameplay — loaded Ganon's Tower and placed the block at
  `GanonM:0` using keyboard input. `final-test5/launch-final.log` records direct camera-ray
  hit at `(0,0,-4)`, face `(0,0,1)`, 3.0 blocks away, followed by actor removal; repeated
  successfully. `final-test4/frame_1965.png` shows Link with the corrected grass top and
  `frame_2160.png` shows the block removed. The isolated run is under
  `/home/larry/WWHD-Mission02-private/linux/final-test4/`.
- Persistence write — `final-test/user/WindCrafter/blocks.bin` is 79 bytes and contains one
  GanonM grass block at `(0,0,-4)`. The fresh-process check reached file select and confirmed
  the intended slot visually, but had not reached the room; actor restoration remains
  unverified because no store-load or actor-add log was produced.
- Solid collision — unverified in gameplay. The GLB conversion reports 12 collision triangles
  and the actor spec points at the collision-enabled model, but the movement run ended before
  the scripted placement and produced no collision measurement.
- Operator-provided run — NVIDIA GeForce RTX 3080 selected by Vulkan; this is separate from
  the sandbox's llvmpipe run and does not validate the Mission 02 binary on that hardware.
- iOS — deferred by user request; use the existing GitHub workflow after Linux validation.
- No public push or publication was made.

## Minecraft-Ring reference

The user supplied [Minecraft-Ring](https://github.com/siddoff/Minecraft-Ring) and its
[installation guide](https://github.com/siddoff/Minecraft-Ring/blob/main/docs/installation.md).
The inspected revision was `711015a` (MIT). Its Windows-only bridge is a useful reference
for mapping host collision/ray queries into block actions, but it gives Minecraft its own
player and world runtime. No code was imported; WindCrafter keeps Link and the WWHD world
authoritative.
