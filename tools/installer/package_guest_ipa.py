#!/usr/bin/env python3
"""Assemble a private unsigned iOS IPA with a locally built Guest.framework.

This tool never downloads or uploads files. The app, framework, optional extracted game tree and output must
remain in a private local workspace. It does not sign the app or bypass iOS signing.
"""
import argparse
import plistlib
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

import package_ipa


def run(command):
    result = subprocess.run(command, text=True, capture_output=True)
    if result.returncode:
        raise ValueError("command failed: %s\n%s" % (" ".join(map(str, command)), result.stderr.strip()))
    return result.stdout


def version(value):
    return tuple(int(part) for part in value.split("."))


def has_required_libsystem_dependency(load_commands: str) -> bool:
    for block in re.split(r"(?=^\s*cmd )", load_commands, flags=re.MULTILINE):
        if "cmd LC_LOAD_DYLIB" in block and "/usr/lib/libSystem.B.dylib" in block:
            return True
    return False


def package_guest(app: Path, framework: Path, output: Path, game_root: Path | None, objdump: str, nm: str):
    app = app.resolve(); framework = framework.resolve()
    info_path = app / "Info.plist"
    app_info = plistlib.loads(info_path.read_bytes())
    if not app.is_dir() or app.suffix != ".app" or app_info.get("CFBundlePackageType") != "APPL":
        raise ValueError("--app must be an iPhoneOS application bundle")
    host = app / app_info.get("CFBundleExecutable", "")
    if not host.is_file() or not package_ipa.arm64_macho(host):
        raise ValueError("host executable is missing or has no ARM64 Mach-O slice")
    if "iPhoneOS" not in app_info.get("CFBundleSupportedPlatforms", []):
        raise ValueError("host app is not built for iPhoneOS")
    minimum = app_info.get("MinimumOSVersion")
    if not minimum:
        raise ValueError("host app is missing MinimumOSVersion")
    if not (framework / "Info.plist").is_file() or not (framework / "Guest").is_file():
        raise ValueError("Guest.framework needs Info.plist and its Guest executable")
    guest_info = plistlib.loads((framework / "Info.plist").read_bytes())
    guest = framework / guest_info.get("CFBundleExecutable", "")
    if guest_info.get("CFBundlePackageType") != "FMWK" or not guest.is_file():
        raise ValueError("Guest.framework metadata does not describe a framework executable")
    if guest_info.get("CFBundleExecutable") != guest.name:
        raise ValueError("Guest.framework CFBundleExecutable must match its executable filename")
    if guest_info.get("CFBundleIdentifier") != "org.wwhdrecomp.guest":
        raise ValueError("Guest.framework bundle identifier must be org.wwhdrecomp.guest")
    if "iPhoneOS" not in guest_info.get("CFBundleSupportedPlatforms", []) or not package_ipa.arm64_macho(guest):
        raise ValueError("Guest.framework must be an iPhoneOS ARM64 Mach-O")
    guest_minimum = guest_info.get("MinimumOSVersion")
    if not guest_minimum or version(guest_minimum) > version(minimum):
        raise ValueError("Guest.framework minimum iOS version exceeds host deployment target")
    host_load = run([objdump, "--macho", "--private-headers", host])
    if "@executable_path/Frameworks" not in host_load:
        raise ValueError("host is missing the @executable_path/Frameworks rpath")
    if "PLATFORM IOS" not in host_load.upper() or ("minos " + minimum) not in host_load:
        raise ValueError("host executable iOS platform or minimum-OS load command is inconsistent")
    guest_load = run([objdump, "--macho", "--private-headers", guest])
    if not has_required_libsystem_dependency(guest_load):
        raise ValueError("Guest.framework must contain LC_LOAD_DYLIB /usr/lib/libSystem.B.dylib")
    expected_install_name = "@rpath/Guest.framework/Guest"
    if expected_install_name not in guest_load:
        raise ValueError("Guest.framework install name must be " + expected_install_name)
    if "PLATFORM IOS" not in guest_load.upper() or ("minos " + guest_minimum) not in guest_load:
        raise ValueError("Guest.framework iOS platform or minimum-OS load command is inconsistent")
    if "LC_CODE_SIGNATURE" in host_load or "LC_CODE_SIGNATURE" in guest_load:
        raise ValueError("host or guest Mach-O contains a code-signature load command; rebuild unsigned")
    undefined = run([nm, "-u", guest]).strip()
    if undefined:
        raise ValueError("Guest.framework has unresolved imports:\n" + undefined)
    exports = run([nm, "-gU", guest])
    if "_wwhd_game_module_v1" not in exports.split():
        raise ValueError("Guest.framework does not export _wwhd_game_module_v1")
    if game_root is not None:
        game_root = game_root.resolve()
        for relative in ("code/cking.rpx", "content", "meta/meta.xml"):
            if not (game_root / relative).exists():
                raise ValueError("game input is incomplete; missing " + relative)
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="wwhd-private-ipa-") as temp:
        staged = Path(temp) / app.name
        shutil.copytree(app, staged, symlinks=True)
        # Personal signing tools must sign every executable in their own app identity.
        for signature in list(staged.rglob("_CodeSignature")):
            if signature.is_dir(): shutil.rmtree(signature)
        (staged / "embedded.mobileprovision").unlink(missing_ok=True)
        if game_root is not None:
            dest = staged / "game"
            if dest.exists(): shutil.rmtree(dest)
            shutil.copytree(game_root, dest, symlinks=True)
        frameworks = staged / "Frameworks"
        frameworks.mkdir(exist_ok=True)
        dest_framework = frameworks / "Guest.framework"
        if dest_framework.exists(): shutil.rmtree(dest_framework)
        shutil.copytree(framework, dest_framework, symlinks=True)
        # Match the standard version metadata present in Xcode-produced and working Guest.framework
        # bundles. Normalize only the staged copy; never change the private framework or Mach-O.
        staged_info_path = dest_framework / "Info.plist"
        staged_info = plistlib.loads(staged_info_path.read_bytes())
        staged_info.setdefault("CFBundleInfoDictionaryVersion", "6.0")
        staged_info.setdefault("CFBundleShortVersionString", "1.0")
        staged_info.setdefault("CFBundleVersion", "1")
        staged_info.setdefault("CFBundleName", "Guest")
        staged_info_path.write_bytes(plistlib.dumps(staged_info, fmt=plistlib.FMT_XML, sort_keys=True))
        package_ipa.package(staged, output)
    print("Guest.framework: %s" % guest)
    print("Private game assets: %s" % (game_root if game_root else "external Files/Documents/game"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--app", required=True, type=Path)
    parser.add_argument("--guest-framework", required=True, type=Path)
    parser.add_argument("--game-root", type=Path, help="local extracted game/ root; never archived publicly")
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--llvm-objdump", default="llvm-objdump")
    parser.add_argument("--llvm-nm", default="llvm-nm")
    args = parser.parse_args()
    try:
        package_guest(args.app, args.guest_framework, args.output, args.game_root, args.llvm_objdump, args.llvm_nm)
    except (OSError, ValueError, plistlib.InvalidFileException, subprocess.SubprocessError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
