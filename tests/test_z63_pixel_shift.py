"""Host regressions for the Item 51 pixel-shift merge foundation."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class PixelShiftTests(unittest.TestCase):
    def test_chunked_merge_cancel_rollback_and_menu_fixture(self):
        compiler = shutil.which("clang") or shutil.which("gcc")
        self.assertIsNotNone(compiler, "Clang or GCC is required")
        build = ROOT / "build"
        build.mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="z63-pixel-", dir=build) as temporary:
            binary = Path(temporary) / "fixture.exe"
            sources = [
                "src/platform/z63_c201/nefx_merge_core.c",
                "src/platform/z63_c201/pixel_shift.c",
                "src/platform/z63_c201/pixel_shift_file.c",
                "src/platform/z63_c201/pixel_shift_menu.c",
                "src/platform/z63_c201/psmerge_builtin.c",
                "src/platform/z63_c201/item51.c",
                "src/native_menu.c",
                "tests/z63_pixel_shift_fixture.c",
            ]
            built = subprocess.run([
                compiler, "-std=c11", "-Wall", "-Wextra", "-Werror",
                "-Wconversion", "-Wshadow", "-I", "include", "-I", "src",
                "-I", "src/platform/z63_c201", *sources, "-o", str(binary),
            ], cwd=ROOT, capture_output=True, text=True, timeout=120)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            ran = subprocess.run([str(binary)], cwd=ROOT, capture_output=True,
                                 text=True, timeout=30)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
            self.assertIn("PASS", ran.stdout)


if __name__ == "__main__":
    unittest.main()
