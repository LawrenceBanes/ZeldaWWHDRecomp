# WindCrafter HD Mission 02 — First Contact

## Current result

Branch `windcrafter/mission-02-first-contact` is based on Mission 01 commit `bbe2a729`.
Commit `3f359f4b` adds stable string block IDs with a v1 save migration, section mesh
generation, block ray queries, and a re-armed controller chord latch. The core test passes
with assertions enabled and under AddressSanitizer and UndefinedBehaviorSanitizer.

The Linux executable was rebuilt from an isolated USA recompile generated with
`--mod-hooks`. A private package using the operator-supplied Minecraft 26.3 grass textures
passes `tools/story_mods/actor_model.py`: four 64×64 textures, 20 render triangles, and
12 collision triangles. Its package manifest loads one static mod actor in Great Sea room
12. With the isolated package enabled, the executable logged one loaded actor and a native
`mod_actor` profile. A first placement in room 44 was rejected by the room-boundary
validator; it was moved to room 12 at the coordinates used by the existing world-object
examples. The package, derived textures, generated model, saves, and logs remain under
`/home/larry/WWHD-Mission02-private/`.

The block is currently a fixed world actor. The core mesh and ray-query code is not yet
connected to game rendering or Link's input, so player placement, breaking, persistence in
gameplay, and the master crossover setting are not complete. This is useful infrastructure,
not yet the Mission 02 playable acceptance milestone.

## Linux build and isolated launch

Game-bearing executable:
`/home/larry/WWHD-Mission02-private/linux/build/wwhd`

Generated guest code:
`/home/larry/WWHD-Mission02-private/linux/gen`

Private actor package:
`/home/larry/WWHD-Mission02-private/linux/manager/Mods/windcrafter-grass-block`

For native NVIDIA selection, do not set `VK_ICD_FILENAMES`; the operator's supplied log
already shows the RTX 3080 selected by their existing build. This session's automated
launch forced llvmpipe and reached the game's title flow. Its private profile, save, config,
guest build config, and user directories are separated from the everyday profile:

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

This launch profile has the test actor enabled. A normal fresh profile does not install or
enable the package.

## iOS status

No Mission 02 IPA was built. This host has no `xcodebuild`, `xcrun`, or Apple SDK. The
existing Apple workflow is game-free CI; producing a game-bearing artifact from the new
source would require a separate authorized private Apple build route. The Mission 09 IPA
was left intact and is not a WindCrafter deliverable. No public push or publication was
made.

## Verification

- `cmake --build /home/larry/WWHD-Mission02-private/linux/build --target wwhd -j 8` — linked
  the x86-64 executable.
- `cmake --build /home/larry/WWHD-Mission02-private/linux/build --target windcrafter_core_test -j 8`
  and `ctest --test-dir /home/larry/WWHD-Mission02-private/linux/build --output-on-failure -R '^windcrafter_core$'`
  — 1/1 passed.
- Standalone `clang++ -fsanitize=address,undefined` core test — passed.
- Private model conversion — 20 render triangles, 12 collision triangles, 4 textures.
- Software Vulkan launch — llvmpipe selected; title flow reached; the private actor package
  reported one actor and no room-boundary rejection at the final room-12 placement.
- Operator-provided run — NVIDIA GeForce RTX 3080 selected by Vulkan; this is separate from
  the sandbox's llvmpipe run and does not validate the Mission 02 binary on that hardware.
