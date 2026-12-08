#!/usr/bin/env python3
"""Assemble a private unsigned iOS IPA with a locally built Guest.framework.

This tool never downloads or uploads files. The app, framework, optional extracted game tree and output must
remain in a private local workspace. It does not sign the app or bypass iOS signing.
"""
import argparse
import json
import plistlib
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

import package_ipa
import external_game_assets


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


def has_files_document_sharing(info: dict) -> bool:
    return all(type(info.get(key)) is bool and info[key] is True for key in
               ("UIFileSharingEnabled", "LSSupportsOpeningDocumentsInPlace"))


def validate_horizon_resources(root: Path):
    required_files = ("registries.json", "items.json", "model-states.json")
    required_directories = ("assets", "data")
    missing = [name for name in required_files if not (root / name).is_file()]
    missing.extend(name for name in required_directories if not (root / name).is_dir())
    if missing:
        raise ValueError("prepared Horizon resources are incomplete; missing " + ", ".join(missing))


def package_guest(app: Path, framework: Path, output: Path, game_root: Path | None, objdump: str, nm: str,
                  external_game_root: Path | None = None, external_region: str = "USA",
                  horizon_resources_root: Path | None = None):
    app = app.resolve(); framework = framework.resolve()
    if game_root is not None and external_game_root is not None:
        raise ValueError("choose either bundled --game-root or external --external-game-root")
    if horizon_resources_root is not None:
        horizon_resources_root = horizon_resources_root.resolve()
        validate_horizon_resources(horizon_resources_root)
    info_path = app / "Info.plist"
    app_info = plistlib.loads(info_path.read_bytes())
    if not app.is_dir() or app.suffix != ".app" or app_info.get("CFBundlePackageType") != "APPL":
        raise ValueError("--app must be an iPhoneOS application bundle")
    if not has_files_document_sharing(app_info):
        raise ValueError("app Info.plist must enable UIFileSharingEnabled and LSSupportsOpeningDocumentsInPlace as Booleans")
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
    external_index = None
    if external_game_root is not None:
        external_game_root = external_game_root.resolve()
        module_manifest_path = framework.parent / "guest-module-manifest.json"
        if not module_manifest_path.is_file():
            raise ValueError("external assets require guest-module-manifest.json beside Guest.framework")
        module_manifest = json.loads(module_manifest_path.read_text(encoding="utf-8"))
        expected_rpx = module_manifest.get("rpx_sha256")
        if not isinstance(expected_rpx, str) or not re.fullmatch(r"[0-9a-f]{64}", expected_rpx):
            raise ValueError("guest module manifest has no valid RPX SHA-256 identity")
        external_index = external_game_assets.build_index(external_game_root, expected_rpx, external_region)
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
        if external_index is not None:
            (staged / "WWHDGameAssets.json").write_text(
                json.dumps(external_index, indent=2, sort_keys=True) + "\n", encoding="utf-8")
        if horizon_resources_root is not None:
            destination = staged / "WindCrafter" / "Horizon" / "resources"
            shutil.copytree(horizon_resources_root, destination, symlinks=True)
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
    print("Private game assets: %s" % (game_root if game_root else external_game_root or "external Files/Documents/game"))
    if horizon_resources_root is not None:
        print("Private Horizon resources: %s" % horizon_resources_root)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--app", required=True, type=Path)
    parser.add_argument("--guest-framework", required=True, type=Path)
    parser.add_argument("--game-root", type=Path, help="local extracted game/ root; never archived publicly")
    parser.add_argument("--external-game-root", type=Path,
                        help="index this local game/ tree, leaving non-executable content for Files/Documents/game")
    parser.add_argument("--external-region", default="USA", help="label recorded in the private asset index")
    parser.add_argument("--horizon-resources-root", type=Path,
                        help="locally prepared Minecraft resources; copied into this private IPA only")
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--llvm-objdump", default="llvm-objdump")
    parser.add_argument("--llvm-nm", default="llvm-nm")
    args = parser.parse_args()
    try:
        package_guest(args.app, args.guest_framework, args.output, args.game_root, args.llvm_objdump, args.llvm_nm,
                      args.external_game_root, args.external_region, args.horizon_resources_root)
    except (OSError, ValueError, plistlib.InvalidFileException, subprocess.SubprocessError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
