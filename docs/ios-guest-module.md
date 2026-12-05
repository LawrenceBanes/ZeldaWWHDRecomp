# iOS guest module bring-up

Mission 02 starts a game-free Mach-O module boundary in
[`runtime/include/wwhd_game_module_abi.h`](../runtime/include/wwhd_game_module_abi.h). It is a prototype for
the translated main game and is deliberately separate from the existing PowerPC code-mod ABI.

The interface gives a module a versioned host structure, a host-owned guest-memory range, and a function
table. The module returns its entry point and functions from `wwhd_game_module_v1`. It imports no host
symbols; relocations within the framework are resolved by dyld, and calls back to the host go through
function pointers. The synthetic module exercises module initialization, a data relocation, a function-table
call, a host callback, and a write into host-mapped guest memory.

The Linux experiment with the private game archive is informative but not acceptance evidence. LLD can emit
the game archive as a Mach-O dylib, but `-undefined dynamic_lookup` leaves 475 imports unresolved. Of those,
273 are game hook functions, 185 are instruction-site callbacks, nine are PPC runtime helpers, three are
runtime globals, one is the unimplemented-import handler, and four are C library calls. The first four groups
need a narrow versioned host interface or module-local adapters; they must not be waved through as arbitrary
imports. The C library symbols need an explicit allowlist and a runtime resolution check.

`tools/guest/test_module_abi.py` builds and runs the fixture on the Apple Silicon Xcode runner. A separate
Linux check builds the same guest sources as an ELF shared object and exercises the same call path; Linux also
cross-links the synthetic iOS ARM64 Mach-O module. These checks establish the fixture ABI only. The production
runtime does not yet load the main game from `Guest.framework`, the complete game-free iOS host has not yet
been exported with this loader, and no game-bearing IPA has been produced.
