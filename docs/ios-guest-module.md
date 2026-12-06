# iOS guest module bring-up

Mission 02 adds a game-free Mach-O module boundary in
[`runtime/include/wwhd_game_module_abi.h`](../runtime/include/wwhd_game_module_abi.h), a guest-only adapter in
[`runtime/src/game_module_compat.c`](../runtime/src/game_module_compat.c), and a `recomp.py --game-module`
emission mode. It remains separate from the existing PowerPC code-mod ABI.

The host provides a versioned callback table, the runtime's 4 GiB guest-memory mapping at `PPC_MEM_BASE`,
and the `Cpu` layout size. The guest copies the callback table during initialization so callbacks remain
valid after the host returns from its initializer. The guest init rejects ABI, layout or mapping mismatches
before returning its entry point and function table. Hook and instruction-site calls carry canonical game
addresses through an event callback; PPC dispatch, scheduling, traps and imported-function failures use
named runtime operations.
`game_module_compat.c` and `game_module_libc.c` are guest-only. The module does not import host symbols, and
its strict link does not use `-undefined dynamic_lookup`. No UIKit, Metal or other application-framework
symbols are imported. `recomp.py` emits an explicitly initialized entry point; the module does not need a
constructor to run before host binding.

I regenerated the local USA translation (39,713 functions / 78 C units), cross-compiled every unit with
LLVM 23 for `arm64-apple-ios17.0`, and linked the private Guest framework with LLD using its default
undefined-symbol error behavior. The resulting private Mach-O has one exported entry point, zero undefined
symbols, and an iOS minimum version of 17.0. This verifies compilation, symbol resolution and link-time
relocations. It does not prove dyld loading on iOS or execution of game functions. The game-derived output
and its hash remain in the local private workspace and are not included here.

The local pipeline is captured in [`tools/guest/build_local_game_module.py`](../tools/guest/build_local_game_module.py).
On Linux, provide LLVM/Clang, LLD, LLVM nm and a locally obtained iPhoneOS SDK with `--sdk` (or
`WWHD_IOS_SDK`), then pass the locally extracted RPX and a private output directory. The SDK is read in place
and is never copied into the repository or artifacts. The script emits a framework bundle, checks its
architecture, iOS load command, exported entry point and empty undefined-symbol table, and writes a private
manifest. It compiles the game module with the same `WWHD_TVOS` memory-base setting as the UIKit iOS runtime.
I exercised the Linux path with a private declaration-only SDK fixture; validation against a genuine iPhoneOS
SDK and device dyld loading remain open. The destination directory must remain local because it contains
game-derived executable code.

`tools/guest/test_module_abi.py` builds and runs the synthetic fixture on the Apple Silicon Xcode runner.
A separate Linux check builds the fixture as an ELF shared object and exercises its call path; Linux also
cross-links the synthetic iOS ARM64 Mach-O. The fixture covers initialization, an internal data relocation,
a function-table call, a host callback and a write into mapped guest memory.

## ABI 2 host integration

Mission 03 changes the module descriptor to ABI version 2. It now carries the imported-function records and
the regional address-map record alongside the translated function table. Each hooked entry also carries its
unhooked translated body. `recomp.py --game-module` emits the imports and region identity; import names are
escaped as C string literals. The exported entry point remains named `wwhd_game_module_v1`; its descriptor
`abi_version` is authoritative.

The iOS host now has a module-backed code path in `runtime/src/game_module_host.mm`. It loads the embedded
framework with `NSBundle`, resolves the exported entry with `dlsym`, checks the ABI and address-map records,
registers function and import tables, reuses the runtime's HLE imports, and explicitly logs any missing HLE.
`tools/guest/generate_host_glue.py` generates the runtime hook/site registry and the original-function
trampolines needed by the existing hook implementations. Hook and site callbacks go through the runtime's
guarded PPC call boundary; original-function trampolines preserve the existing caller's exception boundary.
Dispatch, scheduling, traps, timebase, floating-point helpers, code mods and HLE failures
route to their existing runtime operations. Startup checks the local RPX SHA-256 against the bundled module
before loading the game. A game-free iOS host build is added to `tvos/build_test_package.sh` and the Apple
workflow.

The production host passes the Xcode 27.1 game-free iOS module-host build and app-bundle guard on the Apple
Silicon runner. The synthetic host/guest ABI test also passes. This validates host compilation and linkage
against the genuine runner SDK, but does not establish device dyld loading or gameplay. The Linux machine
itself still has no Xcode, Apple frameworks or genuine iPhoneOS SDK.

## Apple CI iteration targets

The Apple workflow defaults to the iOS module-host app only. Its game-free synthetic ABI, package and
artifact-integrity checks still run on every iteration. Workflow dispatch can independently add the macOS
setup runtime, tvOS runtime or ordinary iOS runtime. Selecting all three also creates the existing complete
Apple setup kit and runs its runtime-object and link-recipe guards. The workflow caches ccache objects under
an Xcode-version and runner-architecture namespace; ccache validates source, flags and compiler identity
before reuse. New pushes cancel older runs in the same branch group so the current revision gets the runner.
The module-host workflow exposes configuration, object compilation and final app linkage as separate steps;
the latter two print the Ninja commands so C++ and linker failures are distinguishable.

The iOS host selects `Documents/game` when present, otherwise the bundled `game/` tree. Files sharing and
opening-in-place are enabled. The private packager can keep the full non-executable game tree outside the IPA
and embed only a private asset index containing file sizes, SHA-256 digests, the RPX identity, and a canonical
tree digest. Before the guest runtime starts, the iOS host checks every indexed file and the RPX identity,
rejects symlinks, and shows an actionable Files message on missing or invalid data. A legacy bundled `game/`
tree remains supported and is still subject to the runtime's strict RPX identity check. Startup milestones go
to `Documents/WWHD-startup.log`.

For a private build, download the game-free `WindWakerHD.app` from the Apple workflow artifact, build the
framework locally with `tools/guest/build_local_game_module.py`, then run:

```sh
python3 tools/installer/package_guest_ipa.py \
  --app /private/path/WindWakerHD.app \
  --guest-framework /private/path/Guest.framework \
  --game-root /private/path/game \
  --output /private/path/WindWakerHD-experimental.ipa
```

For a private package with external assets, pass `--external-game-root /private/path/game` instead of
`--game-root`. The tool verifies that `code/cking.rpx` matches the local guest module manifest, indexes every
file, embeds only `WWHDGameAssets.json`, and leaves all game content outside the IPA. Copy the separate `game/`
directory into the app's `Documents/game` folder once. `--game-root` retains the legacy option to bundle the
tree directly. The external integrity scan reads files in bounded chunks and does not load the game tree into
memory.

For a private first-entry investigation, `build_local_game_module.py --entry-diagnostics` instruments USA
entry `028EA120` only. Its `ENTRY_DIAG` messages bracket the first host trace/preemption callbacks, initial
guest stack stores, and the `OSGetCurrentThread` and `OSIsDebuggerInitialized` calls. This option is intended
for local diagnostic builds and adds no instrumentation to ordinary Guest.framework builds.
The packager checks the host and guest ARM64 Mach-O slices, iOS minimum versions, framework install name,
host Frameworks rpath and guest undefined-symbol list, then creates and hashes an unsigned IPA. SideStore or
AltStore must sign it with the operator's personal free-account workflow. No signing, installation or launch
is claimed by this script.

The local development environment for Mission 03 has no `xcrun`, `xcodebuild`, or genuine iPhoneOS SDK. I
rebuilt the 39,713-function local USA module against the existing declaration-only SDK fixture after fixing the
ABI-2 address-map initializer. The private framework is ARM64, has the declared iOS 17 minimum and one export,
with zero undefined symbols. A private unsigned experimental IPA has been assembled with that guest framework
and the Xcode-built host. The IPA passes ZIP integrity, ARM64, bundle metadata, minimum-version, rpath,
framework install-name, exported-entry-point, zero-undefined-symbol and unsigned-state checks. Because the
guest used a declaration-only SDK fixture and no iPhone has loaded the framework, the IPA is not claimed as
device-ready. The IPA, guest, assets and private manifest remain in `/home/larry/WWHD-Mission01-private/`
and are not included in this repository or CI.

The Apple Silicon Xcode 27 runner must receive only game-free sources and stub metadata; it must not receive
game-derived translation, assets, the private framework, or IPA files. Synthetic ABI tests do not prove
production dyld loading, and no physical gameplay result is claimed.
