"""Host regressions for the Item 51 C4 card-WAV shutter-sound slice."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "host"))
import z63_wav_shutter_preimages as preimages  # noqa: E402


class WavShutterTests(unittest.TestCase):
    def test_core_state_playback_fallback_and_sound_layout(self):
        compiler = shutil.which("clang") or shutil.which("gcc")
        self.assertIsNotNone(compiler, "Clang or GCC is required")
        build = ROOT / "build"
        build.mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="z63-wav-", dir=build) as temporary:
            binary = Path(temporary) / "fixture.exe"
            command = [
                compiler, "-std=c11", "-Wall", "-Wextra", "-Werror", "-Wconversion",
                "-Wshadow", "-I", "include", "-I", "src/platform/z63_c201",
                "src/platform/z63_c201/wav_shutter_core.c",
                "src/platform/z63_c201/wav_shutter.c",
                "src/platform/z63_c201/sound_layout.c",
                "src/native_menu.c",
                "tests/z63_wav_shutter_fixture.c",
                "-o", str(binary),
            ]
            built = subprocess.run(command, cwd=ROOT, capture_output=True,
                                   text=True, timeout=120)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            ran = subprocess.run([str(binary)], cwd=ROOT, capture_output=True,
                                 text=True, timeout=30)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)

    def test_shutter_sound_handlers(self):
        compiler = shutil.which("clang") or shutil.which("gcc")
        self.assertIsNotNone(compiler, "Clang or GCC is required")
        build = ROOT / "build"
        build.mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="z63-shs-", dir=build) as temporary:
            binary = Path(temporary) / "shs.exe"
            built = subprocess.run(
                [compiler, "-std=c11", "-Wall", "-Wextra", "-Werror", "-DSHS_HOST_TEST",
                 "-I", "src/platform/z63_c201/shutter_sound", "tests/z63_shs_handler_host.c",
                 "src/platform/z63_c201/shutter_sound/shs_handler.c", "-o", str(binary)],
                cwd=ROOT, capture_output=True, text=True, timeout=120)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            ran = subprocess.run([str(binary)], cwd=ROOT, capture_output=True, text=True, timeout=30)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
            self.assertIn("0 failed", ran.stdout)

    def test_preimage_audit_and_deferred_page(self):
        audit = preimages.audit_ranges()
        deferred_names = {entry["name"] for entry in audit["windows_deferred"]}
        expected_deferred = {
            name for name, address, size, _digest in preimages.WINDOWS
            if not ((preimages.STAGE6_SAFE_BEGIN <= address and
                     address + size <= preimages.STAGE6_SAFE_END) or
                    (preimages.STAGE6_DDR_BEGIN <= address and
                     address + size <= preimages.STAGE6_DDR_END))
        }
        self.assertEqual(deferred_names, expected_deferred)
        self.assertEqual(len(audit["windows_deferred"]), 12)
        rows = [(name, address, size, bytes.fromhex(digest))
                for name, address, size, digest in preimages.WINDOWS]
        asm = "\n".join(preimages.assembly_rows(rows))
        self.assertIn(".quad 0x453014f0\n.word 0x60,0x3", asm)
        self.assertIn(".quad 0x40384700\n.word 0xb0,0x3", asm)
        self.assertIn(".quad 0x40fc8d24", "\n".join(
            f".quad {site:#x} {name}" for name, site, *_rest in preimages.SITES))

    @unittest.skipUnless(
        os.environ.get("FENESTRA_Z63_ORIGINAL") or os.environ.get("Z63_STOCK_EG_201"),
        "set FENESTRA_Z63_ORIGINAL or Z63_STOCK_EG_201 to a C2.01 EG image",
    )
    def test_original_image_preimages(self):
        original = os.environ.get("FENESTRA_Z63_ORIGINAL") or os.environ["Z63_STOCK_EG_201"]
        report = ROOT / "build" / "z63-wav-shutter-preimages.json"
        report.parent.mkdir(exist_ok=True)
        result = subprocess.run(
            [sys.executable, "tests/verify_z63_wav_shutter_preimages.py",
             "--original", original, "--json", str(report)],
            cwd=ROOT, capture_output=True, text=True, timeout=120,
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('"passed": true', report.read_text(encoding="utf-8"))


if __name__ == "__main__":
    unittest.main()
