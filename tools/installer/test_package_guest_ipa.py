import plistlib
import struct
import tempfile
import zipfile
from pathlib import Path

import package_guest_ipa


MACHO64_ARM64 = struct.pack("<IiiIIIII", 0xFEEDFACF, 0x0100000C, 0, 6, 0, 0, 0, 0)


def bundle(path, executable, bundle_type, supported):
    path.mkdir(parents=True)
    (path / executable).write_bytes(MACHO64_ARM64)
    (path / "Info.plist").write_bytes(plistlib.dumps({
        "CFBundleExecutable": executable,
        "CFBundleIdentifier": "org.example." + executable.lower(),
        "CFBundlePackageType": bundle_type,
        "CFBundleSupportedPlatforms": [supported],
        "MinimumOSVersion": "17.0",
    }))


def test_private_unsigned_framework_ipa_and_local_game_tree():
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        app = root / "WindWakerHD.app"
        bundle(app, "WindWakerHD", "APPL", "iPhoneOS")
        (app / "Info.plist").write_bytes(plistlib.dumps({
            "CFBundleExecutable": "WindWakerHD", "CFBundleIdentifier": "org.example.wwhd",
            "CFBundlePackageType": "APPL", "CFBundleSupportedPlatforms": ["iPhoneOS"],
            "MinimumOSVersion": "17.0",
        }))
        framework = root / "Guest.framework"
        bundle(framework, "Guest", "FMWK", "iPhoneOS")
        framework_info_path = framework / "Info.plist"
        framework_info = plistlib.loads(framework_info_path.read_bytes())
        framework_info["CFBundleIdentifier"] = "org.wwhdrecomp.guest"
        framework_info_path.write_bytes(plistlib.dumps(framework_info))
        game = root / "game"
        (game / "code").mkdir(parents=True)
        (game / "content").mkdir()
        (game / "meta").mkdir()
        (game / "code" / "cking.rpx").write_bytes(b"private fixture")
        (game / "meta" / "meta.xml").write_text("private fixture")
        prior = package_guest_ipa.run

        def fake_run(command):
            if "-u" in command:
                return ""
            if "-gU" in command:
                return "0000000000001000 T _wwhd_game_module_v1\n"
            if "--private-headers" in command:
                binary = Path(command[-1]).name
                if binary == "WindWakerHD":
                    return "LC_RPATH @executable_path/Frameworks\nplatform IOS\nminos 17.0"
                return "LC_ID_DYLIB @rpath/Guest.framework/Guest\nplatform IOS\nminos 17.0"
            raise AssertionError(command)

        package_guest_ipa.run = fake_run
        try:
            output = root / "private.ipa"
            package_guest_ipa.package_guest(app, framework, output, game, "llvm-objdump", "llvm-nm")
        finally:
            package_guest_ipa.run = prior
        with zipfile.ZipFile(output) as archive:
            assert archive.testzip() is None
            assert "Payload/WindWakerHD.app/Frameworks/Guest.framework/Guest" in archive.namelist()
            assert "Payload/WindWakerHD.app/game/code/cking.rpx" in archive.namelist()
            info = plistlib.loads(archive.read("Payload/WindWakerHD.app/Frameworks/Guest.framework/Info.plist"))
            assert info["CFBundleInfoDictionaryVersion"] == "6.0"
            assert info["CFBundleShortVersionString"] == "1.0"
            assert info["CFBundleVersion"] == "1"
            assert info["CFBundleIdentifier"] == "org.wwhdrecomp.guest"


if __name__ == "__main__":
    test_private_unsigned_framework_ipa_and_local_game_tree()
    print("private Guest.framework IPA packaging fixture passed")
