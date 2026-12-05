# iOS guest module bring-up

Mission 02 adds a game-free Mach-O module boundary in
[`runtime/include/wwhd_game_module_abi.h`](../runtime/include/wwhd_game_module_abi.h), a guest-only adapter in
[`runtime/src/game_module_compat.c`](../runtime/src/game_module_compat.c), and a `recomp.py --game-module`
emission mode. It remains separate from the existing PowerPC code-mod ABI.

The host provides a versioned callback table, the runtime's 4 GiB guest-memory mapping at `PPC_MEM_BASE`,
and the `Cpu` layout size. The guest init rejects ABI, layout or mapping mismatches before returning its
entry point and function table. Hook and instruction-site calls carry canonical game addresses through an
event callback; PPC dispatch, scheduling, traps and imported-function failures use named runtime operations.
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

The production iOS runtime does not yet load the main game from `Guest.framework`. Runtime table, import and
regional address-map consumption, host event dispatch and end-to-end startup still need integration and
validation. The game-free host has not yet been exported with this loader, and no game-bearing IPA has been
produced. This architecture is a validated private link experiment, not a gameplay claim.
