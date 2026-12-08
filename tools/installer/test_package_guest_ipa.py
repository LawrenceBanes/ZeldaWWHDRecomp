import plistlib
import hashlib
import json
import re
import struct
import tempfile
import zipfile
from pathlib import Path

import package_guest_ipa
import external_game_assets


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
            "UIFileSharingEnabled": True,
            "LSSupportsOpeningDocumentsInPlace": True,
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
        rpx_bytes = b"private fixture"
        (game / "code" / "cking.rpx").write_bytes(rpx_bytes)
        (game / "meta" / "meta.xml").write_text("private fixture")
        (root / "guest-module-manifest.json").write_text(json.dumps({
            "rpx_sha256": hashlib.sha256(rpx_bytes).hexdigest()
        }))
        index = external_game_assets.build_index(game, hashlib.sha256(rpx_bytes).hexdigest(), "USA")
        assert external_game_assets.verify_index(game, index)
        (game / "meta" / "meta.xml").write_text("changed fixture")
        try:
            external_game_assets.verify_index(game, index)
        except ValueError as exc:
            assert "size mismatch" in str(exc) or "SHA-256 mismatch" in str(exc)
        else:
            raise AssertionError("asset index accepted modified external content")
        (game / "meta" / "meta.xml").write_text("private fixture")
        prior = package_guest_ipa.run
        include_libsystem = [True]

        def fake_run(command):
            if "-u" in command:
                return ""
            if "-gU" in command:
                return "0000000000001000 T _wwhd_game_module_v1\n"
            if "--private-headers" in command:
                binary = Path(command[-1]).name
                if binary == "WindWakerHD":
                    return "LC_RPATH @executable_path/Frameworks\nplatform IOS\nminos 17.0"
                dependency = "cmd LC_LOAD_DYLIB\nname /usr/lib/libSystem.B.dylib\n" if include_libsystem[0] else ""
                return "cmd LC_ID_DYLIB\nname @rpath/Guest.framework/Guest\n" + dependency + "platform IOS\nminos 17.0"
            raise AssertionError(command)

        package_guest_ipa.run = fake_run
        try:
            horizon_resources = root / "horizon-resources"
            for name in ("registries.json", "items.json", "model-states.json"):
                (horizon_resources / name).parent.mkdir(parents=True, exist_ok=True)
                (horizon_resources / name).write_text("{}")
            (horizon_resources / "assets").mkdir()
            (horizon_resources / "assets" / "pack.mcmeta").write_text("{}")
            (horizon_resources / "data").mkdir()
            output = root / "private.ipa"
            package_guest_ipa.package_guest(app, framework, output, game, "llvm-objdump", "llvm-nm")
            external_output = root / "external.ipa"
            package_guest_ipa.package_guest(app, framework, external_output, None, "llvm-objdump", "llvm-nm",
                                            game, "USA")
            external_with_horizon = root / "external-with-horizon.ipa"
            package_guest_ipa.package_guest(app, framework, external_with_horizon, None, "llvm-objdump", "llvm-nm",
                                            game, "USA", horizon_resources)
            include_libsystem[0] = False
            try:
                package_guest_ipa.package_guest(app, framework, root / "missing-libsystem.ipa", None,
                                                "llvm-objdump", "llvm-nm")
            except ValueError as exc:
                assert "LC_LOAD_DYLIB /usr/lib/libSystem.B.dylib" in str(exc)
            else:
                raise AssertionError("packager accepted a guest missing required libSystem dependency")
        finally:
            package_guest_ipa.run = prior
        with zipfile.ZipFile(output) as archive:
            assert archive.testzip() is None
            assert "Payload/WindWakerHD.app/Frameworks/Guest.framework/Guest" in archive.namelist()
            assert "Payload/WindWakerHD.app/game/code/cking.rpx" in archive.namelist()
            app_info = plistlib.loads(archive.read("Payload/WindWakerHD.app/Info.plist"))
            assert type(app_info["UIFileSharingEnabled"]) is bool and app_info["UIFileSharingEnabled"] is True
            assert type(app_info["LSSupportsOpeningDocumentsInPlace"]) is bool and app_info["LSSupportsOpeningDocumentsInPlace"] is True
            info = plistlib.loads(archive.read("Payload/WindWakerHD.app/Frameworks/Guest.framework/Info.plist"))
            assert info["CFBundleInfoDictionaryVersion"] == "6.0"
            assert info["CFBundleShortVersionString"] == "1.0"
            assert info["CFBundleVersion"] == "1"
            assert info["CFBundleIdentifier"] == "org.wwhdrecomp.guest"
        with zipfile.ZipFile(external_output) as archive:
            assert archive.testzip() is None
            names = set(archive.namelist())
            assert "Payload/WindWakerHD.app/WWHDGameAssets.json" in names
            assert "Payload/WindWakerHD.app/game/code/cking.rpx" not in names
            index = json.loads(archive.read("Payload/WindWakerHD.app/WWHDGameAssets.json"))
            assert index["rpx_sha256"] == hashlib.sha256(rpx_bytes).hexdigest()
            assert index["region"] == "USA"
        with zipfile.ZipFile(external_with_horizon) as archive:
            assert archive.testzip() is None
            names = set(archive.namelist())
            assert "Payload/WindWakerHD.app/WWHDGameAssets.json" in names
            assert "Payload/WindWakerHD.app/WindCrafter/Horizon/resources/registries.json" in names
            assert "Payload/WindWakerHD.app/WindCrafter/Horizon/resources/assets/pack.mcmeta" in names
            assert "Payload/WindWakerHD.app/game/code/cking.rpx" not in names


def test_required_libsystem_load_command():
    valid = "cmd LC_LOAD_DYLIB\n name /usr/lib/libSystem.B.dylib (offset 24)"
    weak = "cmd LC_LOAD_WEAK_DYLIB\n name /usr/lib/libSystem.B.dylib (offset 24)"
    missing = "cmd LC_ID_DYLIB\n name /usr/lib/libSystem.B.dylib (offset 24)"
    assert package_guest_ipa.has_required_libsystem_dependency(valid)
    assert not package_guest_ipa.has_required_libsystem_dependency(weak)
    assert not package_guest_ipa.has_required_libsystem_dependency(missing)


def test_files_document_sharing_requires_boolean_true():
    assert package_guest_ipa.has_files_document_sharing({
        "UIFileSharingEnabled": True, "LSSupportsOpeningDocumentsInPlace": True})
    assert not package_guest_ipa.has_files_document_sharing({
        "UIFileSharingEnabled": 1, "LSSupportsOpeningDocumentsInPlace": True})
    assert not package_guest_ipa.has_files_document_sharing({
        "UIFileSharingEnabled": True, "LSSupportsOpeningDocumentsInPlace": False})


if __name__ == "__main__":
    test_private_unsigned_framework_ipa_and_local_game_tree()
    test_required_libsystem_load_command()
    test_files_document_sharing_requires_boolean_true()
    print("private Guest.framework IPA packaging fixture passed")
