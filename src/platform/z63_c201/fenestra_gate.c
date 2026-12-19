#include "fenestra_gate.h"
#include "item51.h"
#include "photo_tools.h"
#include "storage_paths.h"
#include "item51_runtime.h"
#include "nlog_nr_runtime.h"
#include "view_assist_runtime.h"
#include "prores.h"
#include "prores_writer.h"
#include "prores_writer_routes.h"
#include "wav_shutter.h"
#include "theme_builtin.h"
#include "video_orient.h"
#include "guide_builtin.h"
#include "z63_feature_catalog.h"
#include "fenestra_memory.h"
#include "../../card_boot_native.h"

extern int fx_card_port_boot_aborted(void);
extern int fx_card_port_card_mounted(void);
extern int32_t fx_z63_journal_native_open(const char *, uint32_t, uint32_t);
extern uint32_t fx_z63_journal_native_write(int32_t, const void *, uint32_t, uint32_t *, void *);
extern void fx_z63_debug_revoke(FxZ63PortState *) __attribute__((weak));
extern void fx_z63_prores_master_off(FxZ63PortState *) __attribute__((weak));
extern uint32_t fx_z63_video_native_get(uint32_t key, uint32_t *value);

#define GATE_CFG_PATH FX_Z63_CONFIG_DIR "\\GATE.CFG"
#define GATE_CFG_MAGIC "FXGT3\0\0"
#define GATE_CFG_MAGIC_V2 "FXGT2\0\0"
#define GATE_CFG_MAGIC_V1 "FXGT1\0\0"
/* FXGT2 records were written by Ports whose catalog had 25 features (bits 0-24). */
#define GATE_CFG_V2_KNOWN UINT32_C(0x01ffffff)
#define GATE_CFG_KNOWN ((UINT32_C(1) << Z63_FEATURE_CATALOG_COUNT) - 1u)
_Static_assert(Z63_FEATURE_CATALOG_COUNT < 32u, "known-feature mask");

/* v3: also records which features the saving Port knew, so a feature added
 * later starts with its catalog default (on) instead of reading as off. */
typedef struct {
    char magic[8];
    uint32_t master_on;
    uint32_t enabled_mask;
    uint32_t known_mask;
    uint32_t crc32;
} GateCfgRecord;
_Static_assert(sizeof(GateCfgRecord) == 24u, "gate cfg v3 record layout");

typedef struct {
    char magic[8];
    uint32_t master_on;
    uint32_t enabled_mask;
    uint32_t crc32;
} GateCfgRecordV2;
_Static_assert(sizeof(GateCfgRecordV2) == 20u, "gate cfg v2 record layout");

typedef struct {
    char magic[8];
    uint32_t master_on;
    uint32_t crc32;
} GateCfgRecordV1;
_Static_assert(sizeof(GateCfgRecordV1) == 16u, "gate cfg v1 record layout");

static uint32_t gate_crc32(const void *data, size_t bytes)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t crc = UINT32_C(0xffffffff);
    for (size_t i = 0u; i < bytes; ++i) {
        crc ^= p[i];
        for (uint32_t bit = 0u; bit < 8u; ++bit) {
            uint32_t mask = (uint32_t)(-(int32_t)(crc & 1u));
            crc = (crc >> 1) ^ (UINT32_C(0xedb88320) & mask);
        }
    }
    return ~crc;
}

static void sync_port_mirrors(FxZ63PortState *port)
{
    atomic_store_explicit(&port->font_active,
                          port->fenestra_adapter.font_armed ? 1u : 0u,
                          memory_order_release);
    atomic_store_explicit(&port->fenestra_master_on,
                          port->fenestra_adapter.gate.master_on ? 1u : 0u,
                          memory_order_release);
    atomic_store_explicit(&port->item51.master,
                          port->fenestra_adapter.gate.master_on ? FX_Z63_MASTER_ON : FX_Z63_MASTER_OFF,
                          memory_order_release);
    if (!port->fenestra_adapter.gate.master_on) {
        atomic_store_explicit(&port->item51.blacklevel_stills, 0u, memory_order_release);
        atomic_store_explicit(&port->item51.af_overlay, 0u, memory_order_release);
        port->af_overlay_state.master_enabled = false;
        port->af_overlay_state.custom_active = false;
        port->af_overlay_reason = AFCG_OK;
    }
}

static uint32_t feature_bit(uint32_t id_code)
{
    return id_code < 32u ? (UINT32_C(1) << id_code) : 0u;
}

static int host_feature_arm(void *ctx, const z63_extension_desc_t *desc)
{
    FxZ63PortState *port = (FxZ63PortState *)ctx;
    if (!port || !desc)
        return Z63_GATE_ERR_INVALID;
    if (desc->id_code == Z63_FEATURE_PHOTO_TOOLS) {
        fx_z63_photo_tools_arm(port);
    }
    if (desc->id_code == Z63_FEATURE_THEME)
        fx_z63_theme_arm(port);
    if (desc->id_code == Z63_FEATURE_VIDEO_ORIENT)
        fx_z63_video_orient_arm(port);
    if (desc->id_code == Z63_FEATURE_HANDHELD_GUIDE)
        fx_z63_guide_arm(port);
    if (desc->id_code == Z63_FEATURE_WAV_SHUTTER)
        fx_z63_wav_shutter_arm(port);
    if (desc->id_code == Z63_FEATURE_PRO_RES_CTRL) {
#if FX_Z63_PRO_RES_WRITER
        fx_z63_prores_writer_probe(port);
#endif
    }
    switch (desc->id_code) {
    case Z63_FEATURE_NLOG_NR:
        atomic_fetch_or_explicit(&port->item51.allowed, FX_Z63_ITEM51_ALLOW_NLOG_NR,
                                 memory_order_release);
        break;
    case Z63_FEATURE_LOG_TYPE:
        atomic_fetch_or_explicit(&port->item51.allowed, FX_Z63_ITEM51_ALLOW_LOG_TYPE,
                                 memory_order_release);
        break;
    case Z63_FEATURE_VIEW_ASSIST:
        {
        uint32_t native = 0u;
        if (fx_z63_video_native_get(FX_Z63_VIEW_ASSIST_KEY, &native) == 1u) {
            atomic_store_explicit(&port->item51.view_assist,
                                  native == 1u ? FX_Z63_VIEW_ASSIST_ON : FX_Z63_VIEW_ASSIST_OFF,
                                  memory_order_release);
            atomic_store_explicit(&port->item51.view_assist_selected, 1u,
                                  memory_order_release);
        }
        atomic_fetch_or_explicit(&port->item51.allowed, FX_Z63_ITEM51_ALLOW_VIEW_ASSIST,
                                 memory_order_release);
        }
        break;
    default:
        break;
    }
    port->fenestra_armed_mask |= feature_bit(desc->id_code);
    return Z63_GATE_OK;
}

static void reset_item51_extension(FxZ63PortState *port, uint32_t feature)
{
    switch (feature) {
    case FX_Z63_ITEM51_ALLOW_NLOG_NR:
        atomic_store_explicit(&port->item51.nlog_nr, FX_Z63_NLOG_NR_OFF, memory_order_release);
        atomic_store_explicit(&port->item51.nlog_nr_selected, 0u, memory_order_release);
        break;
    case FX_Z63_ITEM51_ALLOW_LOG_TYPE:
        atomic_store_explicit(&port->item51.log_type, FX_Z63_LOG_NLOG, memory_order_release);
        atomic_store_explicit(&port->item51.log_type_selected, 0u, memory_order_release);
        break;
    case FX_Z63_ITEM51_ALLOW_VIEW_ASSIST:
        atomic_store_explicit(&port->item51.view_assist, FX_Z63_VIEW_ASSIST_OFF,
                              memory_order_release);
        atomic_store_explicit(&port->item51.view_assist_selected, 0u, memory_order_release);
        break;
    default:
        break;
    }
}

static int host_feature_rollback(void *ctx, const z63_extension_desc_t *desc)
{
    FxZ63PortState *port = (FxZ63PortState *)ctx;
    if (!port || !desc)
        return Z63_GATE_ERR_INVALID;
    switch (desc->id_code) {
    case Z63_FEATURE_NRAW_TIER:
        atomic_store_explicit(&port->nraw.bound, 0u, memory_order_release);
        atomic_store_explicit(&port->nraw.phase, FX_Z63_NRAW_IDLE, memory_order_release);
        break;
    case Z63_FEATURE_H265_QUALITY:
#ifdef FX_Z63_H265_QUALITY
        atomic_store_explicit(&port->h265.state, 0u, memory_order_release);
#endif
        break;
    case Z63_FEATURE_PRO_RES_CTRL:
        (void)fx_z63_prores_restore(port, 0u);
#if FX_Z63_PRO_RES_WRITER
        fx_z63_prores_writer_restore(port);
#endif
        break;
    case Z63_FEATURE_DESQUEEZE:
        atomic_store_explicit(&port->item51.desqueeze, FX_Z63_DESQ_OFF, memory_order_release);
        atomic_store_explicit(&port->item51.last_mask_ratio, FX_Z63_DESQ_OFF, memory_order_release);
        atomic_store_explicit(&port->item51.window_rows, 0u, memory_order_release);
        break;
    case Z63_FEATURE_PAIRED_HDR:
        if (atomic_load_explicit(&port->record.phase, memory_order_acquire) == FX_Z63_RECORD_ARMED)
            atomic_store_explicit(&port->record.phase, FX_Z63_RECORD_IDLE, memory_order_release);
        atomic_store_explicit(&port->record.bound, 0u, memory_order_release);
        break;
    case Z63_FEATURE_VIDEO_COLOR_LUT:
        if (fx_z63_assets_log_rollback(port) < 0)
            return Z63_GATE_ERR_ROLLBACK;
        break;
    case Z63_FEATURE_AI_MODEL_SWITCH:
        if (fx_z63_assets_models_rollback(port) < 0)
            return Z63_GATE_ERR_ROLLBACK;
        fx_z63_ai_reset(port);
        break;
    case Z63_FEATURE_AF_SUBJECT_OVERLAY:
        atomic_store_explicit(&port->item51.af_overlay, 0u, memory_order_release);
        port->af_overlay_state.master_enabled = false;
        port->af_overlay_state.custom_active = false;
        port->af_overlay_reason = AFCG_OK;
        break;
    case Z63_FEATURE_PIXEL_SHIFT:
        fx_z63_pixel_shift_reset(port);
        break;
    case Z63_FEATURE_DEBUG_BRIDGE:
        if (fx_z63_debug_revoke)
            fx_z63_debug_revoke(port);
        break;
    case Z63_FEATURE_WAV_SHUTTER:
        fx_z63_wav_shutter_rollback(port);
        break;
    case Z63_FEATURE_HANDHELD_GUIDE:
        fx_z63_guide_rollback(port);
        break;
    case Z63_FEATURE_VIDEO_ORIENT:
        fx_z63_video_orient_rollback(port);
        break;
    case Z63_FEATURE_THEME:
        fx_z63_theme_rollback(port);
        break;
    case Z63_FEATURE_NLOG_NR:
        {
        int restored = fx_z63_nlog_nr_restore(port);
        atomic_fetch_and_explicit(&port->item51.allowed, ~FX_Z63_ITEM51_ALLOW_NLOG_NR,
                                  memory_order_release);
        reset_item51_extension(port, FX_Z63_ITEM51_ALLOW_NLOG_NR);
        if (restored < 0)
            return Z63_GATE_ERR_ROLLBACK;
        }
        break;
    case Z63_FEATURE_LOG_TYPE:
        {
        int restored = fx_z63_item51_log_restore(port);
        atomic_fetch_and_explicit(&port->item51.allowed, ~FX_Z63_ITEM51_ALLOW_LOG_TYPE,
                                  memory_order_release);
        reset_item51_extension(port, FX_Z63_ITEM51_ALLOW_LOG_TYPE);
        if (restored < 0)
            return Z63_GATE_ERR_ROLLBACK;
        }
        break;
    case Z63_FEATURE_VIEW_ASSIST:
        {
        int restored = fx_z63_view_assist_restore(port);
        atomic_fetch_and_explicit(&port->item51.allowed, ~FX_Z63_ITEM51_ALLOW_VIEW_ASSIST,
                                  memory_order_release);
        reset_item51_extension(port, FX_Z63_ITEM51_ALLOW_VIEW_ASSIST);
        if (restored < 0)
            return Z63_GATE_ERR_ROLLBACK;
        }
        break;
    case Z63_FEATURE_PHOTO_TOOLS:
        if (fx_z63_photo_tools_rollback(port) != FX_OK)
            return Z63_GATE_ERR_ROLLBACK;
        break;
    default:
        break;
    }
    port->fenestra_armed_mask &= ~feature_bit(desc->id_code);
    return Z63_GATE_OK;
}

static int host_feature_reset(void *ctx, const z63_extension_desc_t *desc)
{
    FxZ63PortState *port = (FxZ63PortState *)ctx;
    if (!port || !desc)
        return Z63_GATE_ERR_INVALID;
    switch (desc->id_code) {
    case Z63_FEATURE_NRAW_TIER:
        atomic_store_explicit(&port->nraw.tier, FX_Z63_NRAW_NONE, memory_order_release);
        atomic_store_explicit(&port->item51.nraw_selected, 0u, memory_order_release);
        atomic_store_explicit(&port->item51.nraw_tier, 3u, memory_order_release);
        break;
    case Z63_FEATURE_H265_QUALITY:
#ifdef FX_Z63_H265_QUALITY
        atomic_store_explicit(&port->h265.state, 0u, memory_order_release);
#endif
        atomic_store_explicit(&port->item51.h265_selected, 0u, memory_order_release);
        atomic_store_explicit(&port->item51.h265_tier, 0u, memory_order_release);
        break;
    case Z63_FEATURE_PRO_RES_CTRL:
        port->prores_grade = 0u;
        port->prores_captured = 0u;
        port->prores_pending = 0u;
        atomic_store_explicit(&port->prores_deferred, 0u, memory_order_release);
        break;
    case Z63_FEATURE_DESQUEEZE:
        atomic_store_explicit(&port->item51.desqueeze, FX_Z63_DESQ_OFF, memory_order_release);
        atomic_store_explicit(&port->item51.last_mask_ratio, FX_Z63_DESQ_OFF, memory_order_release);
        atomic_store_explicit(&port->item51.window_rows, 0u, memory_order_release);
        break;
    case Z63_FEATURE_PAIRED_HDR:
        port->record.cfg_lo = 0u;
        port->record.cfg_hi = 0u;
        break;
    case Z63_FEATURE_PIXEL_SHIFT:
        fx_z63_pixel_shift_reset(port);
        break;
    case Z63_FEATURE_PHOTO_TOOLS:
        fx_z63_photo_tools_reset(port);
        break;
    default:
        break;
    }
    return Z63_GATE_OK;
}

static int host_state_load(void *ctx, int *out_master_on,
                           uint32_t *out_enabled_mask)
{
    (void)ctx;
    if (!out_master_on || !out_enabled_mask)
        return Z63_GATE_ERR_INVALID;
    if (fx_card_port_boot_aborted() || !fx_card_port_card_mounted())
        return Z63_GATE_ERR_STATE;
    int32_t fd = fx_card_boot_open(0, GATE_CFG_PATH, FX_TEXT_READ);
    if (fd < 0)
        return 0; /* Absent on first boot: adapter defaults master switch ON. */
    uint8_t raw[sizeof(GateCfgRecord)];
    memset(raw, 0, sizeof(raw));
    uint32_t total = 0u;
    while (total < sizeof(raw)) {
        uint32_t chunk = 0u;
        uint32_t rc = fx_card_boot_read_native(0, fd, raw + total,
                                               (uint32_t)sizeof(raw) - total, &chunk);
        if (rc != 0u || chunk == 0u)
            break;
        total += chunk;
    }
    (void)fx_card_boot_close(0, fd);
    if (total == sizeof(GateCfgRecord)) {
        GateCfgRecord rec;
        memcpy(&rec, raw, sizeof(rec));
        if (memcmp(rec.magic, GATE_CFG_MAGIC, sizeof(rec.magic)) != 0)
            return Z63_GATE_ERR_STATE;
        uint32_t expected_crc = gate_crc32(&rec, offsetof(GateCfgRecord, crc32));
        if (rec.crc32 != expected_crc)
            return Z63_GATE_ERR_STATE;
        *out_master_on = rec.master_on != 0u ? 1 : 0;
        *out_enabled_mask = rec.enabled_mask | ~rec.known_mask;
        return 1;
    }
    if (total == sizeof(GateCfgRecordV2)) {
        GateCfgRecordV2 rec;
        memcpy(&rec, raw, sizeof(rec));
        if (memcmp(rec.magic, GATE_CFG_MAGIC_V2, sizeof(rec.magic)) != 0)
            return Z63_GATE_ERR_STATE;
        uint32_t expected_crc = gate_crc32(&rec, offsetof(GateCfgRecordV2, crc32));
        if (rec.crc32 != expected_crc)
            return Z63_GATE_ERR_STATE;
        *out_master_on = rec.master_on != 0u ? 1 : 0;
        *out_enabled_mask = rec.enabled_mask | ~GATE_CFG_V2_KNOWN;
        return 1;
    }
    if (total == sizeof(GateCfgRecordV1)) {
        GateCfgRecordV1 rec;
        memcpy(&rec, raw, sizeof(rec));
        if (memcmp(rec.magic, GATE_CFG_MAGIC_V1, sizeof(rec.magic)) != 0)
            return Z63_GATE_ERR_STATE;
        uint32_t expected_crc = gate_crc32(&rec, offsetof(GateCfgRecordV1, crc32));
        if (rec.crc32 != expected_crc)
            return Z63_GATE_ERR_STATE;
        *out_master_on = rec.master_on != 0u ? 1 : 0;
        *out_enabled_mask = UINT32_MAX;
        return 1;
    }
    return Z63_GATE_ERR_STATE;
}

static int host_state_save(void *ctx, int master_on, uint32_t enabled_mask)
{
    (void)ctx;
    if (fx_card_port_boot_aborted() || !fx_card_port_card_mounted())
        return Z63_GATE_ERR_STORE;
    /* 0x301 = write, create, truncate. 0x101 (no truncate) does not open an
     * existing file, so once GATE.CFG existed no switch was ever saved. */
    int32_t fd = fx_z63_journal_native_open(GATE_CFG_PATH, 0x301u, 0u);
    if (fd < 0)
        return Z63_GATE_ERR_STORE;
    GateCfgRecord rec;
    memcpy(rec.magic, GATE_CFG_MAGIC, sizeof(rec.magic));
    rec.master_on = master_on ? 1u : 0u;
    rec.enabled_mask = enabled_mask;
    rec.known_mask = GATE_CFG_KNOWN;
    rec.crc32 = gate_crc32(&rec, offsetof(GateCfgRecord, crc32));
    uint32_t written = 0u;
    uint32_t rc = fx_z63_journal_native_write(fd, &rec, (uint32_t)sizeof(rec), &written, 0);
    (void)fx_card_boot_close(0, fd);
    return (rc == 0u && written == sizeof(rec)) ? Z63_GATE_OK : Z63_GATE_ERR_STORE;
}

int fx_z63_fenestra_gate_boot(FxZ63PortState *port)
{
    if (!port)
        return Z63_GATE_ERR_INVALID;
    if (atomic_load_explicit(&port->fenestra_booted, memory_order_acquire)) {
        if (port->fenestra_adapter.gate.master_on &&
            !port->fenestra_adapter.font_armed &&
            fx_z63_fenestra_gate_feature_enabled(port, Z63_FEATURE_ZH_FONT)) {
            int font_rc = z63_font_enable(port->fenestra_adapter.font,
                                          port->fenestra_adapter.font_path);
            port->fenestra_adapter.font_last_result = font_rc;
            if (font_rc >= 0) {
                port->fenestra_adapter.font_armed = 1;
                for (uint32_t i = 0u; i < port->fenestra_adapter.gate.count; ++i) {
                    if (port->fenestra_adapter.gate.entries[i].desc.kind == Z63_EXT_KIND_FONT) {
                        port->fenestra_adapter.gate.entries[i].armed = 1u;
                        port->fenestra_adapter.gate.entries[i].last_arm_result = 0;
                        port->fenestra_adapter.gate.armed_mask |= (UINT32_C(1) << i);
                        port->fenestra_adapter.gate.failed_arm_mask &= ~(UINT32_C(1) << i);
                    }
                }
            }
            sync_port_mirrors(port);
            fx_z63_menu_sync_projection(port);
        }
        return Z63_GATE_OK;
    }
    z63_assets_backend_t *backend = fx_z63_assets_backend(port);
    if (!backend)
        return Z63_GATE_ERR_INVALID;
    z63_fenestra_host_t host = {
        .ctx = port,
        .feature_arm = host_feature_arm,
        .feature_rollback = host_feature_rollback,
        .feature_reset = host_feature_reset,
        .menu_register = fx_z63_menu_ext_register,
        .menu_show = fx_z63_menu_ext_show,
        .menu_unregister = fx_z63_menu_ext_unregister,
        .menu_event = fx_z63_menu_ext_event,
        .state_load = host_state_load,
        .state_save = host_state_save,
    };
    port->fenestra_allowed_fn = z63_fenestra_adapter_feature_allowed;
    atomic_store_explicit(&port->fenestra_gate_enforced, 1u, memory_order_release);
    int rc = z63_fenestra_adapter_init(&port->fenestra_adapter, &host,
                                       &backend->font, Z63_FENESTRA_FONT_PATH);
    if (rc < 0)
        return rc;
    rc = z63_fenestra_adapter_boot(&port->fenestra_adapter);
    atomic_store_explicit(&port->fenestra_booted, 1u, memory_order_release);
    sync_port_mirrors(port);
    fx_z63_menu_sync_projection(port);
    return rc;
}

int fx_z63_fenestra_gate_set_master(FxZ63PortState *port, int on)
{
    if (!port || !atomic_load_explicit(&port->fenestra_booted, memory_order_acquire))
        return Z63_GATE_ERR_INVALID;
    int rc = z63_fenestra_adapter_set_master(&port->fenestra_adapter, on);
    sync_port_mirrors(port);
    fx_z63_menu_sync_projection(port);
    if (!on) {
        fx_z63_item51_clear_opengate(port);
        if (fx_z63_prores_master_off)
            fx_z63_prores_master_off(port);
    }
    if (!on && fx_z63_debug_revoke)
        fx_z63_debug_revoke(port);
    return rc;
}

int fx_z63_fenestra_gate_set_feature(FxZ63PortState *port, uint32_t id_code, int on)
{
    if (!port || !atomic_load_explicit(&port->fenestra_booted, memory_order_acquire))
        return Z63_GATE_ERR_INVALID;
    int rc = z63_fenestra_adapter_set_feature(&port->fenestra_adapter, id_code, on);
    sync_port_mirrors(port);
    fx_z63_menu_sync_projection(port);
    return rc;
}

int fx_z63_fenestra_gate_feature_enabled(const FxZ63PortState *port, uint32_t id_code)
{
    if (!port)
        return 0;
    return z63_fenestra_adapter_feature_enabled(&port->fenestra_adapter, id_code);
}

int fx_z63_fenestra_gate_restore_factory(FxZ63PortState *port)
{
    if (!port || !atomic_load_explicit(&port->fenestra_booted, memory_order_acquire))
        return Z63_GATE_ERR_INVALID;
    int rc = z63_fenestra_adapter_restore_factory(&port->fenestra_adapter);
    fx_z63_item51_clear_opengate(port);
    if (fx_z63_prores_master_off)
        fx_z63_prores_master_off(port);
    atomic_store_explicit(&port->item51.desqueeze, FX_Z63_DESQ_OFF, memory_order_release);
    atomic_store_explicit(&port->item51.last_mask_ratio, FX_Z63_DESQ_OFF, memory_order_release);
    atomic_store_explicit(&port->item51.window_rows, 0u, memory_order_release);
    atomic_store_explicit(&port->item51.blacklevel_stills, 0u, memory_order_release);
    atomic_store_explicit(&port->item51.af_overlay, 0u, memory_order_release);
    port->af_overlay_state.master_enabled = false;
    port->af_overlay_state.custom_active = false;
    port->af_overlay_reason = AFCG_OK;
    sync_port_mirrors(port);
    fx_z63_menu_sync_projection(port);
    if (fx_z63_debug_revoke)
        fx_z63_debug_revoke(port);
    return rc;
}

int fx_z63_fenestra_gate_dispatch(FxZ63PortState *port, void *row_handle,
                                  uint32_t event, uint32_t value)
{
    if (!port || !atomic_load_explicit(&port->fenestra_booted, memory_order_acquire))
        return Z63_GATE_ERR_INVALID;
    return z63_fenestra_adapter_dispatch(&port->fenestra_adapter, row_handle,
                                         event, value);
}

int fx_z63_fenestra_feature_allowed(const FxZ63PortState *port, const char *id)
{
    if (!port)
        return 0;
    if (!atomic_load_explicit(&port->fenestra_gate_enforced, memory_order_acquire))
        return 1;
    return z63_fenestra_adapter_feature_allowed(&port->fenestra_adapter, id);
}
