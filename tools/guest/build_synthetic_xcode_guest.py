#!/usr/bin/env python3
"""Build a game-free iOS Guest.framework with Xcode's genuine iPhoneOS SDK/toolchain."""
import argparse
import pathlib
import plistlib
import subprocess


def run(args):
    print("$", " ".join(map(str, args)), flush=True)
    subprocess.run(list(map(str, args)), check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=pathlib.Path)
    parser.add_argument("--minimum-ios", default="17.0")
    args = parser.parse_args()
    output = args.output.resolve()
    framework = output / "Guest.framework"
    framework.mkdir(parents=True, exist_ok=True)
    sdk = subprocess.check_output(["xcrun", "--sdk", "iphoneos", "--show-sdk-path"], text=True).strip()
    binary = framework / "Guest"
    run(["xcrun", "--sdk", "iphoneos", "clang", "-target", "arm64-apple-ios" + args.minimum_ios,
         "-isysroot", sdk, "-fvisibility=hidden", "-I", pathlib.Path(__file__).resolve().parent.parent.parent / "runtime/include",
         "-dynamiclib", pathlib.Path(__file__).with_name("synthetic_module.c"),
         "-Wl,-install_name,@rpath/Guest.framework/Guest", "-Wl,-exported_symbol,_wwhd_game_module_v1",
         "-Wl,-undefined,error", "-o", binary])
    subprocess.run(["file", str(binary)], check=True)
    headers = subprocess.check_output(["xcrun", "--find", "llvm-objdump"], text=True).strip()
    run([headers, "--macho", "--private-headers", binary])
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
    (framework / "Info.plist").write_bytes(plistlib.dumps(info, fmt=plistlib.FMT_XML, sort_keys=True))
    print("Xcode synthetic Guest.framework:", framework)


if __name__ == "__main__":
    main()
