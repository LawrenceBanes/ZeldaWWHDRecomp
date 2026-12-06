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


def required_libsystem_interface(sdk: pathlib.Path, temp: pathlib.Path) -> tuple[pathlib.Path, str]:
    """Return a real SDK TBD when present, otherwise create a dependency-only local interface.

    The local fallback intentionally exports no symbols. It can add libSystem's required Mach-O
    dependency, but cannot satisfy or hide an unresolved guest symbol.
    """
    for candidate in (sdk / "usr/lib/libSystem.tbd", sdk / "usr/lib/libSystem.B.tbd"):
        if candidate.is_file():
            return candidate, "iOS SDK TBD"
    interface = temp / "libSystem.B.dylib.tbd"
    interface.write_text("""--- !tapi-tbd
tbd-version: 4
targets: [ arm64-ios ]
install-name: '/usr/lib/libSystem.B.dylib'
current-version: 1351.0
compatibility-version: 1.0
exports:
  - targets: [ arm64-ios ]
    symbols: []
...
""")
    return interface, "local dependency-only TBD (exports no symbols)"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rpx", type=pathlib.Path, help="locally extracted, supported game/code/cking.rpx")
    parser.add_argument("output", type=pathlib.Path, help="private destination for Guest.framework and manifest")
    parser.add_argument("--sdk", type=pathlib.Path, default=os.environ.get("WWHD_IOS_SDK"),
                        help="locally available iPhoneOS SDK directory (never copied or uploaded)")
    parser.add_argument("--minimum-ios", default=os.environ.get("WWHD_IOS_MIN_VERSION", "17.0"))
    parser.add_argument("--entry-diagnostics", action="store_true",
                        help="instrument the first translated USA entry path for a private diagnostic build")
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
        libsystem_interface, libsystem_source = required_libsystem_interface(sdk, objdir)
        print("libSystem linker interface:", libsystem_interface, "[", libsystem_source, "]", flush=True)
        generated = objdir / "gen"
        recomp_args = [sys.executable, ROOT / "tools/recomp/recomp.py", args.rpx, generated, "--game-module"]
        if args.entry_diagnostics:
            recomp_args.append("--entry-diagnostics")
        run(recomp_args)
        sources = sorted(generated.glob("code_*.c")) + [generated / "table.c", generated / "imports.c",
                                                          generated / "game_module.c"]
        sources += [ROOT / "runtime/src/game_module_compat.c", ROOT / "runtime/src/game_module_libc.c"]
        objects = []
        for index, source in enumerate(sources):
            obj = objdir / ("%03d.o" % index)
            command = [clang, "-target", "arm64-apple-ios" + args.minimum_ios, "-isysroot", sdk,
                 "-O3", "-ffp-contract=off", "-fno-strict-aliasing", "-fwrapv", "-w",
                 "-fno-builtin" if source.name == "game_module_libc.c" else "-fno-stack-protector",
                 "-fvisibility=hidden", "-DWWHD_GAME_MODULE=1", "-DWWHD_TVOS=1"]
            if args.entry_diagnostics:
                command.append("-DWWHD_GAME_ENTRY_DIAGNOSTICS=1")
            command += ["-I", generated, "-I", ROOT / "runtime/include", "-c", source, "-o", obj]
            run(command)
            objects.append(obj)
        binary = framework / "Guest"
        run([linker, "-dylib", "-arch", "arm64", "-platform_version", "ios", args.minimum_ios,
             sdk_version, "-install_name", "@rpath/Guest.framework/Guest", "-exported_symbol",
             "_wwhd_game_module_v1", "-needed_library", libsystem_interface, "-o", binary, *objects])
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
        if not has_libsystem_dependency(headers):
            raise SystemExit("Guest.framework is missing LC_LOAD_DYLIB /usr/lib/libSystem.B.dylib")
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
            "required_dependency": "/usr/lib/libSystem.B.dylib",
            "libsystem_interface": libsystem_source,
            "exports": exported_names,
        }
        (args.output / "guest-module-manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
        print(mach)
        print("Guest.framework strict link passed; SHA-256:", digest)


def has_libsystem_dependency(load_commands: str) -> bool:
    for block in re.split(r"(?=^\s*cmd )", load_commands, flags=re.MULTILINE):
        if "cmd LC_LOAD_DYLIB" in block and "/usr/lib/libSystem.B.dylib" in block:
            return True
    return False


if __name__ == "__main__":
    main()
