"""Host regressions for core/extension_gate, adapters/fenestra, and C2.01 Port wiring."""
from pathlib import Path
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests"))
from test_native_extensions import COMMON


class Z63FenestraGateTests(unittest.TestCase):
    def compile_and_run(self, prefix, sources, *, profile_header=False):
        compiler = shutil.which("clang") or shutil.which("gcc")
        self.assertIsNotNone(compiler, "Clang or GCC is required")
        build = ROOT / "build"
        build.mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(prefix=prefix, dir=build) as temporary:
            temp_dir = Path(temporary)
            if profile_header:
                (temp_dir / "card_boot_profile.h").write_text(
                    '#define FX_BOOT_APPLICATION_SHA {0}\n'
                    '#define FX_BOOT_FIRMWARE_TAG "236BBD"\n'
                    '#define FX_BOOT_APP_READY 20u\n'
                    '#define FX_BOOT_SHUTDOWN 8u\n',
                    encoding="ascii",
                )
            binary = temp_dir / "fixture.exe"
            built = subprocess.run([
                compiler, "-std=c11", "-Wall", "-Wextra", "-Werror", "-Wconversion", "-Wshadow",
                "-I", "include", "-I", "src", "-I", "src/platform/z63_c201",
                "-I", "core/extension_gate", "-I", "adapters/fenestra",
                "-I", str(temp_dir),
                *sources, "-o", str(binary),
            ], cwd=ROOT, capture_output=True, text=True, timeout=120)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            ran = subprocess.run([str(binary)], cwd=ROOT, capture_output=True, text=True, timeout=30)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)

    def test_extension_gate_and_adapter_unit_suite(self):
        self.compile_and_run("z63-ext-gate-", [
            "core/extension_gate/z63_feature_catalog.c",
            "core/extension_gate/z63_extension_gate.c",
            "adapters/fenestra/z63_fenestra_adapter.c",
            "src/platform/z63_c201/assets/font_loader.c",
            "tests/test_fenestra_gate.c",
        ])

    def test_c201_port_fenestra_gate_and_menu_integration(self):
        self.compile_and_run("z63-port-gate-", [
            "core/extension_gate/z63_feature_catalog.c",
            "core/extension_gate/z63_extension_gate.c",
            "adapters/fenestra/z63_fenestra_adapter.c",
            "src/platform/z63_c201/fenestra_gate.c",
            "src/platform/z63_c201/item51.c",
            "src/platform/z63_c201/item51_runtime.c",
            "src/platform/z63_c201/nlog_nr_runtime.c",
            "src/platform/z63_c201/view_assist_runtime.c",
            "src/platform/z63_c201/menu_layout.c",
            "src/platform/z63_c201/wav_shutter_core.c",
            "src/platform/z63_c201/wav_shutter.c",
            "src/platform/z63_c201/sound_layout.c",
            "src/platform/z63_c201/theme_builtin.c",
            "src/platform/z63_c201/cleanup_builtin.c",
            "src/platform/z63_c201/video_orient.c",
            "src/platform/z63_c201/guide_builtin.c",
            "src/platform/z63_c201/ai_models.c",
            "src/platform/z63_c201/ai_menu.c",
            "src/platform/z63_c201/nefx_merge_core.c",
            "src/platform/z63_c201/pixel_shift.c",
            "src/platform/z63_c201/pixel_shift_file.c",
            "src/platform/z63_c201/pixel_shift_menu.c",
            "src/platform/z63_c201/photo_tools.c",
            "src/platform/z63_c201/photo_menu.c",
            "src/platform/z63_c201/menu.c",
            "src/platform/z63_c201/af_codec_gate_core.c",
            "src/platform/z63_c201/af_overlay.c",
            "src/platform/z63_c201/af_overlay_menu.c",
            "src/platform/z63_c201/port.c",
            "src/platform/z63_c201/debug_bridge.c",
            "src/platform/z63_c201/resources.c",
            "src/platform/z63_c201/sdk.c",
            "src/platform/z63_c201/assets/font_loader.c",
            "src/platform/z63_c201/assets/log_preload.c",
            "src/platform/z63_c201/assets/ipu_models.c",
            "src/ptp.c",
            "src/z63_debug_protocol.c",
            "src/native_menu.c",
            "src/native_font.c",
            "src/text_regions.c",
            "src/native_resources.c",
            "src/native_mmu_engine.c",
            "src/native_nor_cpu.c",
            "src/extensions_native.c",
            "src/capacity.c",
            "src/worker_wait.c",
            "src/slot_pool.c",
            "src/hooks.c",
            "src/module_bus.c",
            "src/machine.c",
            *COMMON,
            "tests/z63_fenestra_port_fixture.c",
        ], profile_header=True)

    def test_off_mode_zh_strings_supported_by_stock_font(self):
        menu_src = (ROOT / "src" / "platform" / "z63_c201" / "menu.c").read_text(encoding="utf-8")
        # Extract Simplified Chinese OFF-mode literals from menu.c (index 0 rows).
        patterns = {
            "switch_off": r'u"(Fenestra 总开关: 关闭)"',
            "switch_on": r'u"(Fenestra 总开关: 开启)"',
            "status_off_ok": r'u"(状态: 已关闭 \([^"]+\))"',
            "status_off_err": r'u"(状态: 已关闭 \(回滚[^"]+\))"',
            "restore": r'u"(恢复[^"]+设置)"',
            "back": r'u"(返回)"',
            "stock_font": r'u"( / 默认字体)"',
        }
        literals = []
        for name, pat in patterns.items():
            m = re.search(pat, menu_src)
            self.assertIsNotNone(m, f"missing Simplified Chinese literal {name} in menu.c")
            lit = m.group(1)
            self.assertNotIn("厂", lit, f"stock font missing glyph '厂' in {name}: {lit}")
            literals.append((name, lit))

        fw_path = os.environ.get("FENESTRA_Z63_ORIGINAL") or os.environ.get("Z63_STOCK_EG_201")
        if not fw_path:
            self.skipTest("set FENESTRA_Z63_ORIGINAL or Z63_STOCK_EG_201 to verify stock fid=2 glyphs")
        fw = Path(fw_path).read_bytes()
        base = 0x40160000
        ptrs = struct.unpack_from("<24Q", fw, 0x42E99C88 - base)
        sizes = struct.unpack_from("<24I", fw, 0x42E99D48 - base)
        fid2 = fw[ptrs[2] - base : ptrs[2] - base + sizes[2]]
        self.assertEqual(fid2[:4], b"hif\x01")
        n0 = struct.unpack_from("<I", fid2, 0x50)[0]
        sub0 = set()
        for i in range(n0 - 1):
            cp, _gid, cnt = struct.unpack_from("<HHH", fid2, 0x58 + i * 6)
            sub0.update(range(cp, cp + cnt))
        for name, lit in literals:
            missing = [ch for ch in lit if ord(ch) >= 0x80 and ord(ch) not in sub0]
            self.assertEqual(missing, [], f"stock fid=2 missing glyph(s) for {name}: {lit}")


if __name__ == "__main__":
    unittest.main()
