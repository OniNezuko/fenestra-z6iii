"""Host regressions for all 15 C2.01 WLMs: manifest capabilities & sdk.c binding coverage."""
from pathlib import Path
import json
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "host"))

import module_header  # noqa: E402

CARD_DIR = ROOT / "build" / "c201-integrated" / "card" / "FENESTRA"

CAP_FLAGS = {
    "FX_SDK_QUERY": 1 << 16,
    "FX_SDK_MEMORY": 1 << 17,
    "FX_SDK_FILES": 1 << 18,
    "FX_SDK_NATIVE": 1 << 19,
    "FX_SDK_MENU": 1 << 20,
    "FX_SDK_BINDING": 1 << 21,
}
FX_Z63_SDK_CAPS = (
    CAP_FLAGS["FX_SDK_QUERY"]
    | CAP_FLAGS["FX_SDK_MEMORY"]
    | CAP_FLAGS["FX_SDK_FILES"]
    | CAP_FLAGS["FX_SDK_MENU"]
    | CAP_FLAGS["FX_SDK_BINDING"]
)

WLM_SOURCES = {
    "ai_model_switch": ROOT / "wlm-src" / "ai_model_switch.c",
    "battery_guard": ROOT / "wlm-src" / "battery_guard" / "module.c",
    "cfgmenu": ROOT / "wlm-src" / "cfgmenu" / "module.c",
    "compose": ROOT / "wlm-src" / "compose" / "module.c",
    "false_color": ROOT / "wlm-src" / "false_color.c",
    "gyro_gcsv": ROOT / "wlm-src" / "gyro_gcsv.c",
    "h265_quality": ROOT / "wlm-src" / "h265_quality.c",
    "nraw_tier": ROOT / "wlm-src" / "nraw_tier.c",
    "paired_hdr": ROOT / "wlm-src" / "paired_hdr.c",
    "photo_presets": ROOT / "wlm-src" / "photo_presets.c",
    "prores_ctrl": ROOT / "wlm-src" / "prores_ctrl.c",
    "r3d_ne": ROOT / "wlm-src" / "r3d_ne.c",
    "raw_quality": ROOT / "wlm-src" / "raw_quality.c",
    "video_color_lut": ROOT / "wlm-src" / "video_color_lut.c",
    "debug_bridge": ROOT / "modules" / "debug_bridge" / "module.c",
}

EXPECTED_BINDINGS = {
    "ai_model_switch": [("camera.ai.model", 1)],
    "battery_guard": [],
    "cfgmenu": [("card.files", 1)],
    "compose": [("camera.display.scene", 1)],
    "false_color": [("camera.video.preview_frame", 1)],
    "gyro_gcsv": [("camera.motion.gyro", 1), ("card.files", 1)],
    "h265_quality": [("camera.video.quality", 1), ("card.files", 1)],
    "nraw_tier": [("camera.video.codec_nraw", 1), ("camera.sensor.window", 1), ("card.files", 1)],
    "paired_hdr": [("camera.video.paired_exposure", 1), ("card.files", 1)],
    "photo_presets": [("camera.photo.color", 1), ("card.files", 1)],
    "prores_ctrl": [
        ("camera.video.controls", 1),
        ("camera.video.codec_prores", 1),
        ("camera.video.record_session", 1),
        ("card.files", 1),
    ],
    "r3d_ne": [("camera.video.r3d_ne", 1), ("card.files", 1)],
    "raw_quality": [("camera.photo.raw_quality", 1), ("card.files", 1)],
    "video_color_lut": [
        ("camera.video.color", 1),
        ("camera.video.monitor_lut", 1),
        ("camera.video.desqueeze", 1),
        ("camera.video.noise", 1),
        ("camera.sensor.black_level", 1),
        ("card.files", 1),
    ],
    "debug_bridge": [("z63.debug.bridge", 1)],
}


def _parse_source_required_caps(mod_id: str, text: str) -> int:
    m = re.search(r"required\s*=\s*([^;]+);", text)
    if m is None:
        if mod_id == "battery_guard":
            return CAP_FLAGS["FX_SDK_MENU"]
        if mod_id == "compose":
            return CAP_FLAGS["FX_SDK_MENU"] | CAP_FLAGS["FX_SDK_BINDING"]
        raise AssertionError(f"{mod_id}: could not locate required capability bitmask in source")
    mask = 0
    for token in re.findall(r"FX_SDK_[A-Z_]+", m.group(1)):
        mask |= CAP_FLAGS[token]
    if "b_cfg_start_load" in text:
        mask |= CAP_FLAGS["FX_SDK_FILES"]
    return mask


def _parse_opened_bindings(text: str, extra_macros: dict[str, str]) -> set[tuple[str, int]]:
    macros = dict(extra_macros)
    for m in re.finditer(r'#define\s+([A-Za-z_][A-Za-z0-9_]*)\s+"([^"]+)"', text):
        macros[m.group(1)] = m.group(2)
    for m in re.finditer(r'#define\s+([A-Za-z_][A-Za-z0-9_]*)\s+(\d+)u?', text):
        macros[m.group(1)] = m.group(2)

    found: set[tuple[str, int]] = set()
    for arr_m in re.finditer(r'service_names\[\d*\]\s*=\s*\{([^}]+)\}', text):
        for s in re.findall(r'"([^"]+)"', arr_m.group(1)):
            found.add((s, 1))

    for m in re.finditer(r'fx_sdk_open\s*\([^,]+,[^,]+,\s*([^,]+?)\s*,\s*([^)]+?)\s*\)', text):
        raw_name, raw_ver = m.group(1).strip(), m.group(2).strip()
        if raw_name.startswith('"') and raw_name.endswith('"'):
            name = raw_name[1:-1]
        elif raw_name in macros:
            name = macros[raw_name]
        elif re.match(r'^service_names\[', raw_name):
            continue
        else:
            raise AssertionError(f"unrecognized binding expression: {raw_name}")
        ver_str = macros.get(raw_ver, raw_ver).rstrip("uUlL")
        found.add((name, int(ver_str, 0)))

    if "b_cfg_start_load" in text or '"card.files"' in text:
        found.add(("card.files", 1))
    return found


@unittest.skipUnless(CARD_DIR.is_dir(), "requires built C2.01 card payload")
class Z63WlmMatrixTests(unittest.TestCase):
    def test_all_15_wlm_manifests_and_headers_match_sources(self):
        self.assertEqual(len(WLM_SOURCES), 15)
        for mod_id, src_path in WLM_SOURCES.items():
            src_text = src_path.read_text(encoding="utf-8")
            src_req = _parse_source_required_caps(mod_id, src_text)

            wlm_path = CARD_DIR / f"{mod_id}.wlm"
            manifest_path = CARD_DIR / f"{mod_id}.manifest.json"
            self.assertTrue(wlm_path.is_file(), f"missing {wlm_path}")
            self.assertTrue(manifest_path.is_file(), f"missing {manifest_path}")

            wlm_bytes = wlm_path.read_bytes()
            module_header.validate_package(
                wlm_bytes, module_header.PORTABLE_IDENTITY, capabilities=FX_Z63_SDK_CAPS
            )
            wlm_req = struct.unpack_from("<Q", wlm_bytes, 108)[0]
            manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
            man_req = manifest["required_capabilities"]

            self.assertEqual(wlm_req, man_req, f"{mod_id}: header required != manifest")
            self.assertEqual(
                man_req & src_req,
                src_req,
                f"{mod_id}: manifest required {man_req:#x} missing source bits {src_req:#x}",
            )
            if mod_id == "debug_bridge":
                self.assertEqual(man_req, 0x310000)
            else:
                self.assertEqual(man_req, FX_Z63_SDK_CAPS, f"{mod_id}: expected 0x370000")

    def test_all_15_wlm_bindings_present_and_gate_aligned_in_sdk(self):
        dbg_hdr = (ROOT / "include" / "z63_debug_bridge.h").read_text(encoding="utf-8")
        hdr_macros: dict[str, str] = {}
        for m in re.finditer(r'#define\s+([A-Za-z_][A-Za-z0-9_]*)\s+"([^"]+)"', dbg_hdr):
            hdr_macros[m.group(1)] = m.group(2)
        for m in re.finditer(r'#define\s+([A-Za-z_][A-Za-z0-9_]*)\s+(\d+)u?', dbg_hdr):
            hdr_macros[m.group(1)] = m.group(2)

        all_bindings: dict[tuple[str, int], int] = {}
        for mod_id, src_path in WLM_SOURCES.items():
            opened = _parse_opened_bindings(src_path.read_text(encoding="utf-8"), hdr_macros)
            self.assertEqual(
                opened,
                set(EXPECTED_BINDINGS[mod_id]),
                f"{mod_id}: source bindings drifted from expected matrix",
            )
            manifest = json.loads((CARD_DIR / f"{mod_id}.manifest.json").read_text(encoding="utf-8"))
            mod_caps = manifest["required_capabilities"]
            for name, ver in opened:
                key = (name, ver)
                # Ensure sdk.c binding capability bits fit inside every opener's granted caps.
                all_bindings[key] = all_bindings.get(key, FX_Z63_SDK_CAPS) & mod_caps

        entries_c = "\n".join(
            f'    {{"{name}", {ver}u, 0x{caps:x}u}},'
            for (name, ver), caps in sorted(all_bindings.items())
        )
        compat_bindings = [
            "z63.video.controls",
            "z63.record.session",
            "z63.nraw.tier",
            "z63.h265.quality",
            "z63.c201.assets",
        ]
        compat_c = "\n".join(f'    "{name}",' for name in compat_bindings)

        fixture_c = f"""\
#include "port.h"
#include "sdk.h"
#include "fenestra_services.h"
#include "fenestra_hooks.h"
#include "z63_extension_gate.h"
#include "z63_fenestra_adapter.h"
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static FxZ63PortState g_state;
static int g_admitted = 1;

int fx_card_port_boot_aborted(void) {{ return 0; }}
int fx_card_port_card_mounted(void) {{ return 1; }}
int fx_z63_port_admits_modules(void) {{ return g_admitted; }}
void *fx_card_boot_allocate(void *c, uint32_t b) {{ (void)c; return calloc(1u, b ? b : 1u); }}
void fx_card_boot_release(void *c, void *p) {{ (void)c; free(p); }}
int32_t fx_card_boot_open(void *c, const char *p, uint32_t m) {{ (void)c; (void)p; (void)m; return -1; }}
uint32_t fx_card_boot_read_native(void *c, int32_t f, void *d, uint32_t b, uint32_t *a) {{
    (void)c; (void)f; (void)d; (void)b; (void)a; return 1u;
}}
uint32_t fx_card_boot_close(void *c, int32_t f) {{ (void)c; (void)f; return 0u; }}
FxZ63PortState *fx_z63_port_state(void) {{ return &g_state; }}

uint32_t fx_z63_raw_setting_get(uint32_t k) {{ (void)k; return 0u; }}
uint32_t fx_z63_raw_index_get(void) {{ return 0u; }}
void fx_z63_raw_index_set(uint32_t v) {{ (void)v; }}
int fx_z63_raw_preimage(int w) {{ (void)w; return 1; }}

FxResult fx_z63_video_resource(uint32_t op, FxPlatformOwner *o, uint64_t t, uint64_t *c,
                               const FxServiceRequest *q, FxServiceReply *a) {{
    (void)o; (void)t; (void)c; (void)q; (void)a;
    return (op == FX_RESOURCE_ATTACH || op == FX_RESOURCE_DETACH || op == FX_RESOURCE_PANIC) ? FX_OK : FX_CAPABILITY;
}}
FxResult fx_z63_photo_color(uint32_t op, const FxServiceRequest *q, FxServiceReply *a) {{
    (void)q; (void)a;
    return (op == FX_RESOURCE_ATTACH || op == FX_RESOURCE_DETACH || op == FX_RESOURCE_PANIC) ? FX_OK : FX_CAPABILITY;
}}
FxResult fx_z63_record_resource(uint32_t op, FxPlatformOwner *o, uint64_t t, uint64_t *c,
                                const FxServiceRequest *q, FxServiceReply *a) {{
    (void)o; (void)t; (void)c; (void)q; (void)a;
    return (op == FX_RESOURCE_ATTACH || op == FX_RESOURCE_DETACH || op == FX_RESOURCE_PANIC) ? FX_OK : FX_CAPABILITY;
}}
FxResult fx_z63_nraw_resource(uint32_t op, FxPlatformOwner *o, uint64_t t, uint64_t *c,
                              const FxServiceRequest *q, FxServiceReply *a) {{
    (void)o; (void)t; (void)c; (void)q; (void)a;
    return (op == FX_RESOURCE_ATTACH || op == FX_RESOURCE_DETACH || op == FX_RESOURCE_PANIC) ? FX_OK : FX_CAPABILITY;
}}
FxResult fx_z63_h265_quality_resource(uint32_t op, FxPlatformOwner *o, uint64_t t, uint64_t *c,
                                      const FxServiceRequest *q, FxServiceReply *a) {{
    (void)o; (void)t; (void)c; (void)q; (void)a;
    return (op == FX_RESOURCE_ATTACH || op == FX_RESOURCE_DETACH || op == FX_RESOURCE_PANIC) ? FX_OK : FX_CAPABILITY;
}}
FxResult fx_z63_assets_resource(uint32_t op, const FxServiceRequest *q, FxServiceReply *a) {{
    (void)op; (void)q; (void)a; return FX_OK;
}}
FxResult fx_z63_debug_resource(FxZ63PortState *p, uint32_t op, FxPlatformOwner *o, uint64_t t,
                               uint64_t *c, const FxServiceRequest *q, FxServiceReply *a) {{
    (void)p; (void)o; (void)t; (void)c; (void)q; (void)a;
    return (op == FX_RESOURCE_ATTACH || op == FX_RESOURCE_DETACH || op == FX_RESOURCE_PANIC) ? FX_OK : FX_CAPABILITY;
}}
FxResult fx_native_resource(void *c, uint32_t op, const FxNamedBinding *b, FxPlatformOwner *o,
                            uint64_t t, uint64_t *ck, const FxServiceRequest *q, FxServiceReply *a) {{
    (void)c; (void)b; (void)o; (void)t; (void)ck; (void)q; (void)a;
    return (op == FX_RESOURCE_ATTACH || op == FX_RESOURCE_DETACH || op == FX_RESOURCE_PANIC) ? FX_OK : FX_CAPABILITY;
}}
FxResult fx_native_scene_resource(void *ctx, uint32_t op, const FxNamedBinding *b, FxPlatformOwner *o,
                                  uint64_t t, uint64_t *c, const FxServiceRequest *q, FxServiceReply *a) {{
    (void)ctx; (void)b; (void)o; (void)t; (void)c; (void)q; (void)a;
    return (op == FX_RESOURCE_ATTACH || op == FX_RESOURCE_DETACH || op == FX_RESOURCE_PANIC) ? FX_OK : FX_CAPABILITY;
}}

static int stub_feature_ok(void *ctx, const z63_extension_desc_t *desc) {{
    (void)ctx; (void)desc; return Z63_GATE_OK;
}}
static int stub_menu_reg(void *ctx, const z63_extension_desc_t *desc, void **out_handle) {{
    (void)ctx; (void)desc; if (out_handle) *out_handle = (void *)1u; return Z63_GATE_OK;
}}
static int stub_menu_show(void *ctx, void *handle, int visible) {{
    (void)ctx; (void)handle; (void)visible; return Z63_GATE_OK;
}}
static int stub_menu_unreg(void *ctx, void *handle) {{
    (void)ctx; (void)handle; return Z63_GATE_OK;
}}
static int stub_state_save(void *ctx, int master_on, uint32_t enabled_mask) {{
    (void)ctx; (void)master_on; (void)enabled_mask; return Z63_GATE_OK;
}}

static int adapter_allowed(const z63_fenestra_adapter_t *a, const char *id) {{
    return z63_fenestra_adapter_feature_allowed(a, id);
}}

static const FxNamedBinding *find_binding(const FxPlatform *p, const char *name) {{
    for (uint32_t i = 0u; i < p->count; ++i) {{
        if (strcmp(p->bindings[i].name, name) == 0) return &p->bindings[i];
    }}
    return NULL;
}}

static int ready_binding(const char *name) {{
    static const char *const ready[] = {{
        "camera.ai.model", "card.files", "camera.video.quality",
        "camera.video.codec_nraw", "camera.sensor.window",
        "camera.video.controls", "camera.video.codec_prores",
        "camera.video.record_session", "camera.video.paired_exposure",
        "camera.video.desqueeze",
        "z63.debug.bridge"
    }};
    for (size_t i = 0u; i < sizeof(ready) / sizeof(ready[0]); ++i) {{
        if (strcmp(name, ready[i]) == 0) return 1;
    }}
    return 0;
}}

int main(void) {{
    static const struct {{
        const char *name;
        uint32_t version;
        uint32_t module_caps;
    }} expected[] = {{
{entries_c}
    }};
    static const char *const compat[] = {{
{compat_c}
    }};

    memset(&g_state, 0, sizeof(g_state));
    z63_fenestra_host_t host;
    memset(&host, 0, sizeof(host));
    host.feature_arm = stub_feature_ok;
    host.feature_rollback = stub_feature_ok;
    host.menu_register = stub_menu_reg;
    host.menu_show = stub_menu_show;
    host.menu_unregister = stub_menu_unreg;
    host.state_save = stub_state_save;
    assert(z63_fenestra_adapter_init(&g_state.fenestra_adapter, &host, NULL, NULL) == Z63_GATE_OK);
    assert(z63_fenestra_adapter_boot(&g_state.fenestra_adapter) == Z63_GATE_OK);
    g_state.fenestra_allowed_fn = adapter_allowed;
    atomic_store(&g_state.fenestra_gate_enforced, 1u);

    const FxPlatform *p = fx_z63_sdk_platform();
    assert(p && p->bindings && p->io.resource);

    FxPlatformOwner owner;
    memset(&owner, 0, sizeof(owner));
    owner.owner = 1u;
    uint64_t cookie = 0u;

    /* 1. Boot defaults master ON -> only confirmed bindings attach; hidden shells fail closed. */
    assert(g_state.fenestra_adapter.gate.master_on == 1);
    for (size_t i = 0u; i < sizeof(expected) / sizeof(expected[0]); ++i) {{
        const FxNamedBinding *b = find_binding(p, expected[i].name);
        assert(b != NULL);
        assert(b->kind == FX_BIND_DEVICE && b->abi == FX_CALL_DEVICE);
        assert(b->version == expected[i].version);
        assert((b->capabilities & ~expected[i].module_caps) == 0u);
        assert(p->io.resource(p->io.context, FX_RESOURCE_ATTACH, b, &owner, (uint64_t)(i + 1u), &cookie, NULL, NULL) ==
               (ready_binding(b->name) ? FX_OK : FX_CAPABILITY));
        assert(p->io.resource(p->io.context, FX_RESOURCE_DETACH, b, &owner, (uint64_t)(i + 1u), &cookie, NULL, NULL) == FX_OK);
    }}
    for (size_t i = 0u; i < sizeof(compat) / sizeof(compat[0]); ++i) {{
        assert(find_binding(p, compat[i]) != NULL);
    }}

    /* 2. Master switch OFF -> extension/debug bindings fail closed on ATTACH; card.files CALL fails closed. */
    assert(z63_fenestra_adapter_set_master(&g_state.fenestra_adapter, 0) == Z63_GATE_OK);
    for (size_t i = 0u; i < sizeof(expected) / sizeof(expected[0]); ++i) {{
        const FxNamedBinding *b = find_binding(p, expected[i].name);
        assert(b != NULL);
        FxResult res = p->io.resource(p->io.context, FX_RESOURCE_ATTACH, b, &owner, (uint64_t)(i + 100u), &cookie, NULL, NULL);
        if (strcmp(expected[i].name, "card.files") == 0) {{
            assert(res == FX_OK);
            FxServiceRequest cq = {{0}};
            FxServiceReply ca = {{0}};
            assert(p->io.resource(p->io.context, FX_RESOURCE_CALL, b, &owner, (uint64_t)(i + 100u), &cookie, &cq, &ca) == FX_CAPABILITY);
        }} else {{
            assert(res == FX_CAPABILITY);
        }}
        assert(p->io.resource(p->io.context, FX_RESOURCE_DETACH, b, &owner, (uint64_t)(i + 100u), &cookie, NULL, NULL) == FX_OK);
    }}
    return 0;
}}
"""
        compiler = shutil.which("clang") or shutil.which("gcc")
        self.assertIsNotNone(compiler, "Clang or GCC is required")
        build = ROOT / "build"
        build.mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="z63-wlm-matrix-", dir=build) as temporary:
            folder = Path(temporary)
            (folder / "card_boot_profile.h").write_text(
                "#define FX_BOOT_APPLICATION_SHA {0}\n", encoding="ascii"
            )
            fixture = folder / "fixture.c"
            fixture.write_text(fixture_c, encoding="utf-8")
            binary = folder / "fixture.exe"
            sources = [
                "core/extension_gate/z63_feature_catalog.c",
                "core/extension_gate/z63_extension_gate.c",
                "adapters/fenestra/z63_fenestra_adapter.c",
                "src/platform/z63_c201/sdk.c",
                "src/platform/z63_c201/assets/font_loader.c",
                "src/memory.c",
                str(fixture),
            ]
            built = subprocess.run(
                [
                    compiler,
                    "-std=c11",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    "-Wconversion",
                    "-Wshadow",
                    "-DFX_Z63_H265_QUALITY=1",
                    "-I", "include",
                    "-I", "src",
                    "-I", "src/platform/z63_c201",
                    "-I", "core/extension_gate",
                    "-I", "adapters/fenestra",
                    "-I", str(folder),
                    *sources,
                    "-o", str(binary),
                ],
                cwd=ROOT,
                capture_output=True,
                text=True,
                timeout=120,
            )
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            ran = subprocess.run([str(binary)], cwd=ROOT, capture_output=True, text=True, timeout=30)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)


if __name__ == "__main__":
    unittest.main()
