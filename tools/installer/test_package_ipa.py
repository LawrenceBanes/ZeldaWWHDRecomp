import plistlib
import struct
import tempfile
import unittest
import zipfile
from pathlib import Path

import package_ipa


class PackageIpaTests(unittest.TestCase):
    def make_app(self, root):
        app = root / "WindWakerHD.app"
        app.mkdir()
        # A minimal ARM64 Mach-O header fixture; no executable/game code is included.
        (app / "WindWakerHD").write_bytes(struct.pack("<IiiIIIII", 0xFEEDFACF, 0x0100000C, 0, 2, 0, 0, 0, 0))
        (app / "Info.plist").write_bytes(plistlib.dumps({
            "CFBundleExecutable": "WindWakerHD",
            "CFBundleIdentifier": "org.example.wwhd",
            "CFBundlePackageType": "APPL",
            "CFBundleSupportedPlatforms": ["iPhoneOS"],
            "MinimumOSVersion": "17.0",
        }))
        return app

    def test_archives_unsigned_arm64_bundle_and_checks_zip(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            app = self.make_app(root)
            out = root / "WindWakerHD.ipa"
            package_ipa.package(app, out)
            with zipfile.ZipFile(out) as archive:
                self.assertIsNone(archive.testzip())
                self.assertIn("Payload/WindWakerHD.app/Info.plist", archive.namelist())

    def test_rejects_non_arm64_executable(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            app = self.make_app(root)
            (app / "WindWakerHD").write_bytes(struct.pack("<IiiIIIII", 0xFEEDFACF, 0x01000007, 0, 2, 0, 0, 0, 0))
            with self.assertRaisesRegex(ValueError, "ARM64"):
                package_ipa.package(app, root / "bad.ipa")

    def test_rejects_provisioned_bundle(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            app = self.make_app(root)
            (app / "embedded.mobileprovision").write_bytes(b"fixture")
            with self.assertRaisesRegex(ValueError, "already provisioned"):
                package_ipa.package(app, root / "bad.ipa")


if __name__ == "__main__":
    unittest.main()
