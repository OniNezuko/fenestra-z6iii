"""Host regressions for the Z6III EL0 worker prerequisites."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class Z63WorkerTests(unittest.TestCase):
    def test_worker_rejects_missing_guard_and_retains_uncertain_task(self):
        cc = shutil.which('clang') or shutil.which('gcc')
        self.assertIsNotNone(cc)
        (ROOT/'build').mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(dir=ROOT/'build', prefix='z63-worker-') as tmp:
            exe = Path(tmp)/'fixture.exe'
            subprocess.run([cc, '-std=c11', '-Wall', '-Wextra', '-Werror', '-Wconversion', '-Wshadow',
                '-DFX_Z63_TEST_PARK', '-I', 'include', '-I', 'src/platform/z63_c201', 'src/platform/z63_c201/module_worker.c',
                'src/memory.c', 'tests/z63_worker_fixture.c', '-o', str(exe)], cwd=ROOT, check=True, timeout=60)
            subprocess.run([str(exe)], check=True, timeout=10)

    def test_private_page_descriptors_match_the_pr24_core(self):
        cc = shutil.which('clang') or shutil.which('gcc')
        self.assertIsNotNone(cc)
        # The fixture stores its host table addresses in 39-bit guest PTEs.
        if os.name == 'nt':
            triple = subprocess.check_output([cc, '-dumpmachine'], text=True).strip()
            flags = ['-Wl,--image-base,0x10000000,--disable-dynamicbase'] if 'gnu' in triple or 'mingw' in triple else [
                '-Wl,/base:0x10000000,/dynamicbase:no']
        else:
            flags = ['-no-pie']
        (ROOT/'build').mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(dir=ROOT/'build', prefix='z63-private-') as tmp:
            exe = Path(tmp)/'fixture.exe'
            subprocess.run([cc, *flags, '-std=c11', '-Wall', '-Wextra', '-Werror', '-Wconversion', '-Wshadow',
                '-I', 'include', '-I', 'src/platform/z63_c201', 'src/platform/z63_c201/address_space.c',
                'src/memory.c', 'tests/z63_address_space_fixture.c', '-o', str(exe)],
                cwd=ROOT, check=True, timeout=60)
            subprocess.run([str(exe)], check=True, timeout=10)
