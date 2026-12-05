#!/usr/bin/env python3
"""Build a private Wind Waker HD Guest.framework from a locally supplied RPX and iOS SDK."""
import argparse
import hashlib
import json
import os
import pathlib
import plistlib
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]


def run(args):
    print("$", " ".join(map(str, args)), flush=True)
    subprocess.run(list(map(str, args)), check=True)


def output(args):
    return subprocess.check_output(list(map(str, args)), text=True).strip()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rpx", type=pathlib.Path, help="locally extracted, supported game/code/cking.rpx")
    parser.add_argument("output", type=pathlib.Path, help="private destination for Guest.framework and manifest")
    parser.add_argument("--sdk", type=pathlib.Path, default=os.environ.get("WWHD_IOS_SDK"),
                        help="locally available iPhoneOS SDK directory (never copied or uploaded)")
    parser.add_argument("--minimum-ios", default=os.environ.get("WWHD_IOS_MIN_VERSION", "17.0"))
    args = parser.parse_args()
    if not args.rpx.is_file():
        parser.error("RPX does not exist: %s" % args.rpx)
    if not args.sdk:
        parser.error("pass --sdk or set WWHD_IOS_SDK to a locally available iPhoneOS SDK")
    sdk = pathlib.Path(args.sdk).resolve()
    if not sdk.is_dir():
        parser.error("iOS SDK directory does not exist: %s" % sdk)
    clang = os.environ.get("WWHD_CLANG", "clang")
    linker = os.environ.get("WWHD_LD64_LLD", "ld64.lld")
    nm = os.environ.get("WWHD_LLVM_NM", "llvm-nm")
    for tool in (clang, linker, nm):
        if not shutil.which(tool):
            parser.error("required cross tool not found: %s" % tool)
    sdk_version = os.environ.get("WWHD_IOS_SDK_VERSION")
    settings = sdk / "SDKSettings.json"
    if not sdk_version and settings.exists():
        sdk_version = json.loads(settings.read_text()).get("Version")
    if not sdk_version:
        parser.error("could not read SDKSettings.json; set WWHD_IOS_SDK_VERSION")

    args.output.mkdir(parents=True, exist_ok=True)
    framework = args.output / "Guest.framework"
    framework.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="wwhd-game-module-objects-") as temp:
        objdir = pathlib.Path(temp)
        generated = objdir / "gen"
        run([sys.executable, ROOT / "tools/recomp/recomp.py", args.rpx, generated, "--game-module"])
        sources = sorted(generated.glob("code_*.c")) + [generated / "table.c", generated / "imports.c",
                                                          generated / "game_module.c"]
        sources += [ROOT / "runtime/src/game_module_compat.c", ROOT / "runtime/src/game_module_libc.c"]
        objects = []
        for index, source in enumerate(sources):
            obj = objdir / ("%03d.o" % index)
            run([clang, "-target", "arm64-apple-ios" + args.minimum_ios, "-isysroot", sdk,
                 "-O3", "-ffp-contract=off", "-fno-strict-aliasing", "-fwrapv", "-w",
                 "-fno-builtin" if source.name == "game_module_libc.c" else "-fno-stack-protector",
                 "-fvisibility=hidden", "-DWWHD_GAME_MODULE=1", "-DWWHD_TVOS=1",
                 "-I", generated, "-I", ROOT / "runtime/include", "-c", source, "-o", obj])
            objects.append(obj)
        binary = framework / "Guest"
        run([linker, "-dylib", "-arch", "arm64", "-platform_version", "ios", args.minimum_ios,
             sdk_version, "-install_name", "@rpath/Guest.framework/Guest", "-exported_symbol",
             "_wwhd_game_module_v1", "-o", binary, *objects])
        undefined = output([nm, "-u", binary])
        if undefined:
            raise SystemExit("Guest.framework has undefined symbols:\n" + undefined)
        exports = output([nm, "-g", binary]).splitlines()
        exported_names = [line.split()[-1] for line in exports if line.split()]
        if exported_names != ["_wwhd_game_module_v1"]:
            raise SystemExit("unexpected Guest.framework exports: %s" % exported_names)
        mach = output(["file", binary])
        if "Mach-O 64-bit arm64 dynamically linked shared library" not in mach:
            raise SystemExit("unexpected Guest.framework binary: " + mach)
        headers = output(["llvm-objdump", "--macho", "--private-headers", binary])
        if "platform ios" not in headers or ("minos " + args.minimum_ios) not in headers:
            raise SystemExit("Guest.framework platform/minimum-OS load command mismatch")
        info = {
            "CFBundleExecutable": "Guest",
            "CFBundleIdentifier": "org.wwhdrecomp.guest",
            "CFBundleInfoDictionaryVersion": "6.0",
            "CFBundleName": "Guest",
            "CFBundlePackageType": "FMWK",
            "CFBundleShortVersionString": "1.0",
            "CFBundleSupportedPlatforms": ["iPhoneOS"],
            "CFBundleVersion": "1",
            "MinimumOSVersion": args.minimum_ios,
        }
        (framework / "Info.plist").write_bytes(plistlib.dumps(info))
        digest = hashlib.sha256(binary.read_bytes()).hexdigest()
        manifest = {
            "artifact": "private Guest.framework",
            "architecture": "arm64",
            "platform": "iOS device",
            "minimum_ios": args.minimum_ios,
            "sdk_version": sdk_version,
            "rpx_sha256": hashlib.sha256(args.rpx.read_bytes()).hexdigest(),
            "guest_sha256": digest,
            "undefined_symbols": 0,
            "exports": exported_names,
        }
        (args.output / "guest-module-manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
        print(mach)
        print("Guest.framework strict link passed; SHA-256:", digest)


if __name__ == "__main__":
    main()
