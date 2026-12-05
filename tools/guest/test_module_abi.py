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
        run(["xcrun", "--sdk", "macosx", "clang", "-target", "arm64-apple-macosx14.0",
             "-isysroot", sdk, "-dynamiclib", "-fvisibility=hidden", "-I", HEADER,
             FIXTURE / "guest.c", "-Wl,-install_name,@rpath/Guest.dylib",
             "-Wl,-exported_symbol,_wwhd_game_module_v1", "-o", guest])
        run(["xcrun", "--sdk", "macosx", "clang", "-target", "arm64-apple-macosx14.0",
             "-isysroot", sdk, "-I", HEADER, FIXTURE / "host.c", "-o", host, "-ldl"])
        run([host, guest])
        run(["file", guest])
        print("Mach-O guest module ABI fixture passed")


if __name__ == "__main__":
    main()
