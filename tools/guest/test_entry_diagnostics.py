#!/usr/bin/env python3
"""Check entry-path instrumentation and the guest callback/CPU ABI without game data."""
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FIXTURE = ROOT / "tools/guest/module_abi_fixture/entry_diagnostics.c"
sys.path.insert(0, str(ROOT / "tools/recomp"))
import recomp  # noqa: E402


class EntryDiagnosticTests(unittest.TestCase):
    def test_recompiler_probes_only_the_entry_path(self):
        self.assertIn("after_ppc_enter", (ROOT / "runtime/src/game_module_compat.c").read_text())
        self.assertEqual(
            recomp.entry_diagnostic_probe(0x028EA140, after=False),
            "    wwhd_game_entry_diag(c, 0x028EA140u, 7u, r1, r3);",
        )
        self.assertEqual(
            recomp.entry_diagnostic_probe(0x028EA140, after=True),
            "    wwhd_game_entry_diag(c, 0x028EA140u, 8u, r3, c->lr);",
        )
        self.assertEqual(recomp.entry_diagnostic_probe(0x028EA124, after=True),
                         "    wwhd_game_entry_diag(c, 0x028EA124u, 2u, r1, r0);")
        self.assertIsNone(recomp.entry_diagnostic_probe(0x028EA144, after=True))

    def test_guest_entry_callback_and_cpu_layout(self):
        compiler = os.environ.get("CC") or shutil.which("clang") or shutil.which("cc")
        if not compiler:
            self.skipTest("no C compiler available")
        with tempfile.TemporaryDirectory(prefix="wwhd-entry-diag-test-") as temp:
            binary = pathlib.Path(temp) / "entry-diagnostics"
            subprocess.run([
                compiler, "-std=c11", "-DWWHD_GAME_MODULE=1", "-DWWHD_TVOS=1",
                "-DWWHD_GAME_ENTRY_DIAGNOSTICS=1", "-I", str(ROOT / "runtime/include"),
                str(FIXTURE), str(ROOT / "runtime/src/game_module_compat.c"), "-o", str(binary),
            ], check=True)
            subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    unittest.main()
