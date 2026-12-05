#!/usr/bin/env python3
"""Run the game-free Mach-O host/guest ABI fixture on an Apple Silicon runner."""
import os
import pathlib
import platform
import subprocess
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
FIXTURE = ROOT / "tools/guest/module_abi_fixture"
HEADER = ROOT / "runtime/include"


def run(command):
    print("$", " ".join(map(str, command)), flush=True)
    subprocess.run(list(map(str, command)), check=True)


def main():
    if platform.system() != "Darwin" or platform.machine() != "arm64":
        raise SystemExit("the Mach-O loader fixture requires an Apple Silicon macOS runner")
    sdk = subprocess.check_output(["xcrun", "--sdk", "macosx", "--show-sdk-path"], text=True).strip()
    with tempfile.TemporaryDirectory(prefix="wwhd-game-module-") as temp:
        out = pathlib.Path(temp)
        guest = out / "Guest.dylib"
        host = out / "module-host"
        compat = out / "game_module_compat.o"
        libc = out / "game_module_libc.o"
        run(["xcrun", "--sdk", "macosx", "clang", "-target", "arm64-apple-macosx14.0",
             "-isysroot", sdk, "-dynamiclib", "-fvisibility=hidden", "-I", HEADER,
             FIXTURE / "guest.c", "-Wl,-install_name,@rpath/Guest.dylib",
             "-Wl,-exported_symbol,_wwhd_game_module_v1", "-o", guest])
        run(["xcrun", "--sdk", "macosx", "clang", "-target", "arm64-apple-macosx14.0",
             "-isysroot", sdk, "-I", HEADER, FIXTURE / "host.c", "-o", host, "-ldl"])
        run([host, guest])
        run(["file", guest])
        for source, target in ((ROOT / "runtime/src/game_module_compat.c", compat),
                               (ROOT / "runtime/src/game_module_libc.c", libc)):
            run(["xcrun", "--sdk", "macosx", "clang", "-target", "arm64-apple-macosx14.0",
                 "-isysroot", sdk, "-DWWHD_GAME_MODULE", "-fno-builtin", "-fvisibility=hidden",
                 "-I", ROOT / "runtime/include", "-c", source, "-o", target])
        undefined = subprocess.check_output(["xcrun", "--sdk", "macosx", "nm", "-u", compat, libc], text=True)
        imported = [line for line in undefined.splitlines() if line.strip() and not line.rstrip().endswith(":")]
        if imported:
            raise SystemExit("guest compatibility objects unexpectedly import host symbols:\n" + "\n".join(imported))
        print("Mach-O guest module ABI fixture passed")


if __name__ == "__main__":
    main()
