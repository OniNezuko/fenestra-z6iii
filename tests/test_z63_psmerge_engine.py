"""The pixel-shift merge engine builds for the camera without warnings and uses only its interface."""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
ENGINE = ROOT / "src/platform/z63_c201/psmerge"
ALLOWED = re.compile(r"^(fxh_\w+|psm_host_\w+|fxd_\w+|memcpy|memset|memmove|memcmp)$")


class PsmergeEngineTests(unittest.TestCase):
    def test_engine_builds_for_aarch64_and_imports_only_its_interface(self):
        clang = shutil.which("clang")
        nm = shutil.which("llvm-nm")
        if not clang or not nm:
            self.skipTest("clang and llvm-nm are required")
        sources = sorted(ENGINE.glob("psm_*.c"))
        self.assertGreaterEqual(len(sources), 5)
        build = ROOT / "build"
        build.mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="z63-psm-", dir=build) as temporary:
            undefined, defined = set(), set()
            for source in sources:
                obj = Path(temporary) / (source.stem + ".o")
                built = subprocess.run([
                    clang, "--target=aarch64-none-elf", "-std=c11", "-O2", "-ffreestanding",
                    "-fno-builtin", "-mstrict-align", "-mgeneral-regs-only", "-fpie",
                    "-ffunction-sections", "-fdata-sections", "-fno-stack-protector",
                    "-Wall", "-Wextra", "-Werror", "-I", str(ENGINE), "-c", str(source), "-o", str(obj),
                ], capture_output=True, text=True, timeout=120)
                self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
                listed = subprocess.run([nm, str(obj)], capture_output=True, text=True, timeout=30)
                for line in listed.stdout.splitlines():
                    parts = line.split()
                    if len(parts) == 2 and parts[0] == "U":
                        undefined.add(parts[1])
                    elif len(parts) == 3 and parts[1] in "TtDdBbRr":
                        defined.add(parts[2])
            foreign = sorted(name for name in undefined - defined if not ALLOWED.match(name))
            self.assertEqual(foreign, [])
            for entry in ("psm_core_init", "psm_core_supported", "psm_core_run", "psm_core_run_frames"):
                self.assertIn(entry, defined)


if __name__ == "__main__":
    unittest.main()
