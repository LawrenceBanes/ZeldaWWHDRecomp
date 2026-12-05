#!/usr/bin/env python3
"""Package a locally built iOS app bundle as an unsigned IPA for personal signing/sideloading.

This tool only archives an existing app. It does not sign, provision, fetch, or distribute game data.
"""
import argparse
import hashlib
import plistlib
import struct
import sys
import zipfile
from pathlib import Path


def arm64_macho(path):
    data = path.read_bytes()[:4096]
    if len(data) < 4:
        return False
    magic = struct.unpack(">I", data[:4])[0]
    if magic in (0xFEEDFACF, 0xCFFAEDFE):
        endian = ">" if magic == 0xFEEDFACF else "<"
        return struct.unpack(endian + "I", data[4:8])[0] == 0x0100000C
    if magic in (0xCAFEBABE, 0xBEBAFECA):
        endian = ">" if magic == 0xCAFEBABE else "<"
        count = struct.unpack(endian + "I", data[4:8])[0]
        return any(struct.unpack(endian + "II", data[8 + i * 20:16 + i * 20])[0] == 0x0100000C
                   for i in range(count) if len(data) >= 16 + i * 20)
    return False


def package(app, output):
    app = app.resolve()
    if app.suffix != ".app" or not app.is_dir():
        raise ValueError("--app must name an existing .app directory")
    info_path = app / "Info.plist"
    if not info_path.is_file():
        raise ValueError("app bundle has no Info.plist")
    info = plistlib.loads(info_path.read_bytes())
    executable = info.get("CFBundleExecutable")
    if not executable or not (app / executable).is_file():
        raise ValueError("Info.plist does not name an existing app executable")
    if info.get("CFBundlePackageType") != "APPL":
        raise ValueError("Info.plist does not identify an iOS application bundle")
    if not info.get("CFBundleIdentifier"):
        raise ValueError("Info.plist is missing CFBundleIdentifier")
    if "iPhoneOS" not in info.get("CFBundleSupportedPlatforms", []):
        raise ValueError("app bundle is not built for iPhoneOS")
    if not arm64_macho(app / executable):
        raise ValueError("app executable has no ARM64 Mach-O slice")
    minimum = info.get("MinimumOSVersion")
    if not minimum:
        raise ValueError("Info.plist is missing MinimumOSVersion")
    if (app / "embedded.mobileprovision").exists():
        raise ValueError("app is already provisioned; build with --apple-unsigned for a personal signing workflow")
    output.parent.mkdir(parents=True, exist_ok=True)
    temporary = output.with_suffix(output.suffix + ".tmp")
    try:
        with zipfile.ZipFile(temporary, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=6) as archive:
            for path in sorted(app.rglob("*")):
                if path.is_file() and not path.is_symlink():
                    archive.write(path, Path("Payload") / app.name / path.relative_to(app))
        with zipfile.ZipFile(temporary) as archive:
            bad = archive.testzip()
            if bad:
                raise ValueError("ZIP integrity check failed at " + bad)
            names = archive.namelist()
            if not any(name.startswith("Payload/" + app.name + "/") for name in names):
                raise ValueError("IPA has no Payload app bundle")
        temporary.replace(output)
    finally:
        temporary.unlink(missing_ok=True)
    digest = hashlib.sha256(output.read_bytes()).hexdigest()
    print("IPA: %s" % output)
    print("Bundle: %s" % info.get("CFBundleIdentifier", "unknown"))
    print("Minimum iOS: %s" % minimum)
    print("ARM64: yes")
    print("Signed/provisioned: no")
    print("SHA-256: %s" % digest)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--app", required=True, type=Path, help="locally built unsigned iOS .app bundle")
    parser.add_argument("--output", required=True, type=Path, help="destination .ipa")
    args = parser.parse_args()
    try:
        package(args.app, args.output)
    except (OSError, ValueError, zipfile.BadZipFile) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
