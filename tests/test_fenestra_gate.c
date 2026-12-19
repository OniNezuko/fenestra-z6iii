#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../core/extension_gate/z63_feature_catalog.h"
#include "../core/extension_gate/z63_extension_gate.h"
#include "../adapters/fenestra/z63_fenestra_adapter.h"

enum log_kind {
    LOG_ARM = 1,
    LOG_ROLLBACK,
    LOG_RESET,
    LOG_REGISTER,
    LOG_SHOW,
    LOG_UNREGISTER,
    LOG_EVENT,
    LOG_SAVE
};

typedef struct log_item {
    int kind;
    uint32_t id_code;
    int value;
} log_item_t;

struct mock_host {
    int state_present;
    int saved_master;
    uint32_t saved_mask;
    int load_result;
    int save_result;
    int fail_arm_id;
    int fail_rollback_id;
    int fail_reset_id;
    int fail_show_id;
    int row_count;
    int active_rows;
    int visible_rows;
    int event_calls;
    uint32_t last_event;
    uint32_t last_value;
    int arm_calls;
    int rollback_calls;
    int reset_calls;
    int register_calls;
    int show_calls;
    int unregister_calls;
    int save_calls;
    log_item_t log[512];
    int log_count;
    z63_extension_desc_t rows[64];
    int row_active[64];
    int row_visible[64];

    uint64_t stock_ptrs[Z63_FONT_TABLE_ENTRIES];
    uint32_t stock_sizes[Z63_FONT_TABLE_ENTRIES];
    uint64_t ptrs_slot;
    uint64_t sizes_slot;
    struct z63_font_cache cache;
    uint8_t hif[160];
    int font_open;
    int font_missing;
    int font_open_count;
    int font_read_count;
    int font_alloc_count;
    int font_free_count;
    char opened_path[96];
    struct z63_font_ops font;
};

static void log_add(struct mock_host *h, int kind, uint32_t id_code, int value)
{
    assert(h->log_count < (int)(sizeof(h->log) / sizeof(h->log[0])));
    h->log[h->log_count].kind = kind;
    h->log[h->log_count].id_code = id_code;
    h->log[h->log_count].value = value;
    h->log_count++;
}

static int row_index(void *handle)
{
    uintptr_t token = (uintptr_t)handle;
    assert(token >= 0x100u && token < 0x140u);
    return (int)(token - 0x100u);
}

static int mock_feature_arm(void *ctx, const z63_extension_desc_t *desc)
{
    struct mock_host *h = (struct mock_host *)ctx;
    h->arm_calls++;
    log_add(h, LOG_ARM, desc->id_code, 0);
    return (int)desc->id_code == h->fail_arm_id ? -6 : 0;
}

static int mock_feature_rollback(void *ctx, const z63_extension_desc_t *desc)
{
    struct mock_host *h = (struct mock_host *)ctx;
    h->rollback_calls++;
    log_add(h, LOG_ROLLBACK, desc->id_code, 0);
    return (int)desc->id_code == h->fail_rollback_id ? -7 : 0;
}

static int mock_feature_reset(void *ctx, const z63_extension_desc_t *desc)
{
    struct mock_host *h = (struct mock_host *)ctx;
    h->reset_calls++;
    log_add(h, LOG_RESET, desc->id_code, 0);
    return (int)desc->id_code == h->fail_reset_id ? -7 : 0;
}

static int mock_menu_register(void *ctx, const z63_extension_desc_t *desc,
                              void **out_handle)
{
    struct mock_host *h = (struct mock_host *)ctx;
    assert(h->row_count < 64);
    int index = h->row_count++;
    h->rows[index] = *desc;
    h->row_active[index] = 1;
    h->row_visible[index] = 0;
    h->active_rows++;
    h->register_calls++;
    *out_handle = (void *)(uintptr_t)(0x100u + (uintptr_t)index);
    log_add(h, LOG_REGISTER, desc->id_code, index);
    return 0;
}

static int mock_menu_show(void *ctx, void *handle, int visible)
{
    struct mock_host *h = (struct mock_host *)ctx;
    int index = row_index(handle);
    assert(index >= 0 && index < h->row_count);
    assert(h->row_active[index] == 1);
    h->show_calls++;
    log_add(h, LOG_SHOW, h->rows[index].id_code, visible);
    if (visible && (int)h->rows[index].id_code == h->fail_show_id) {
        return -5;
    }
    if (visible && !h->row_visible[index]) {
        h->visible_rows++;
    } else if (!visible && h->row_visible[index]) {
        h->visible_rows--;
    }
    h->row_visible[index] = visible ? 1 : 0;
    return 0;
}

static int mock_menu_unregister(void *ctx, void *handle)
{
    struct mock_host *h = (struct mock_host *)ctx;
    int index = row_index(handle);
    assert(index >= 0 && index < h->row_count);
    assert(h->row_active[index] == 1);
    h->unregister_calls++;
    log_add(h, LOG_UNREGISTER, h->rows[index].id_code, index);
    if (h->row_visible[index]) {
        h->visible_rows--;
        h->row_visible[index] = 0;
    }
    h->row_active[index] = 0;
    h->active_rows--;
    return 0;
}

static int mock_menu_event(void *ctx, void *handle, uint32_t event,
                           uint32_t value)
{
    struct mock_host *h = (struct mock_host *)ctx;
    int index = row_index(handle);
    h->event_calls++;
    h->last_event = event;
    h->last_value = value;
    log_add(h, LOG_EVENT, h->rows[index].id_code, (int)value);
    return 0;
}

static int mock_state_load(void *ctx, int *out_master,
                           uint32_t *out_enabled_mask)
{
    struct mock_host *h = (struct mock_host *)ctx;
    if (h->load_result < 0) {
        return h->load_result;
    }
    if (!h->state_present) {
        return 0;
    }
    *out_master = h->saved_master;
    *out_enabled_mask = h->saved_mask;
    return 1;
}

static int mock_state_save(void *ctx, int master_on, uint32_t enabled_mask)
{
    struct mock_host *h = (struct mock_host *)ctx;
    h->save_calls++;
    log_add(h, LOG_SAVE, 0u, master_on);
    if (h->save_result < 0) {
        return h->save_result;
    }
    h->state_present = 1;
    h->saved_master = master_on;
    h->saved_mask = enabled_mask;
    return 0;
}

static void build_valid_hif(uint8_t *buf)
{
    memset(buf, 0, 160u);
    buf[0] = 'h';
    buf[1] = 'i';
    buf[2] = 'f';
    buf[3] = 1u;
    buf[0x28] = 52u;
    buf[0x2c] = 68u;
    buf[0x30] = 100u;
    buf[52] = 2u;
    buf[68] = 1u;
    buf[76] = 1u;
}

static int font_open(void *ctx, const char *path)
{
    struct mock_host *h = (struct mock_host *)ctx;
    size_t i = 0u;
    assert(!h->font_open);
    h->font_open_count++;
    while (path && path[i] && i + 1u < sizeof(h->opened_path)) {
        h->opened_path[i] = path[i];
        i++;
    }
    h->opened_path[i] = '\0';
    if (h->font_missing) {
        return -1;
    }
    h->font_open = 1;
    h->font_read_count = 0;
    return 7;
}

static int64_t font_seek_end(void *ctx, int fd)
{
    struct mock_host *h = (struct mock_host *)ctx;
    assert(fd == 7 && h->font_open);
    return (int64_t)sizeof(h->hif);
}

static int font_seek_set(void *ctx, int fd, uint32_t off)
{
    struct mock_host *h = (struct mock_host *)ctx;
    assert(fd == 7 && h->font_open && off == 0u);
    return 0;
}

static int font_read(void *ctx, int fd, void *buf, uint32_t len)
{
    struct mock_host *h = (struct mock_host *)ctx;
    assert(fd == 7 && h->font_open);
    if (h->font_read_count) {
        return -1;
    }
    assert(len == sizeof(h->hif));
    memcpy(buf, h->hif, sizeof(h->hif));
    h->font_read_count++;
    return (int)sizeof(h->hif);
}

static void font_close(void *ctx, int fd)
{
    struct mock_host *h = (struct mock_host *)ctx;
    assert(fd == 7);
    h->font_open = 0;
}

static void *font_alloc(void *ctx, uint32_t bytes)
{
    struct mock_host *h = (struct mock_host *)ctx;
    h->font_alloc_count++;
    return malloc(bytes);
}

static void font_free(void *ctx, void *ptr)
{
    struct mock_host *h = (struct mock_host *)ctx;
    h->font_free_count++;
    free(ptr);
}

static void init_mock(struct mock_host *h, z63_fenestra_host_t *host)
{
    memset(h, 0, sizeof(*h));
    h->load_result = 0;
    h->save_result = 0;
    h->saved_mask = (UINT32_C(1) << Z63_FEATURE_CATALOG_COUNT) - 1u;
    for (uint32_t i = 0u; i < Z63_FONT_TABLE_ENTRIES; ++i) {
        h->stock_ptrs[i] = UINT64_C(0x100000) + (uint64_t)i * 0x1000u;
        h->stock_sizes[i] = 0x800u + i;
    }
    h->ptrs_slot = (uint64_t)(uintptr_t)h->stock_ptrs;
    h->sizes_slot = (uint64_t)(uintptr_t)h->stock_sizes;
    h->cache.count = 1u;
    h->cache.entries[0].handle = UINT64_C(0x200000);
    h->cache.entries[0].fid = Z63_FONT_FID_ZH_CN;
    h->cache.entries[0].font_ptr = h->stock_ptrs[Z63_FONT_FID_ZH_CN];
    h->cache.entries[0].font_size = h->stock_sizes[Z63_FONT_FID_ZH_CN];
    build_valid_hif(h->hif);
    h->font.ptrs_slot = &h->ptrs_slot;
    h->font.sizes_slot = &h->sizes_slot;
    h->font.stock_ptrs_va = (uint64_t)(uintptr_t)h->stock_ptrs;
    h->font.stock_sizes_va = (uint64_t)(uintptr_t)h->stock_sizes;
    h->font.cache = &h->cache;
    h->font.fs_open = font_open;
    h->font.fs_seek_end = font_seek_end;
    h->font.fs_seek_set = font_seek_set;
    h->font.fs_read = font_read;
    h->font.fs_close = font_close;
    h->font.alloc_persist = font_alloc;
    h->font.free_persist = font_free;
    h->font.ctx = h;

    host->ctx = h;
    host->feature_arm = mock_feature_arm;
    host->feature_rollback = mock_feature_rollback;
    host->feature_reset = mock_feature_reset;
    host->menu_register = mock_menu_register;
    host->menu_show = mock_menu_show;
    host->menu_unregister = mock_menu_unregister;
    host->menu_event = mock_menu_event;
    host->state_load = mock_state_load;
    host->state_save = mock_state_save;
}

static int host_has_active_row(const struct mock_host *h, const char *id)
{
    for (int i = 0; i < h->row_count; ++i) {
        if (strcmp(h->rows[i].id, id) == 0) {
            return h->row_active[i] && h->row_visible[i];
        }
    }
    return 0;
}

static int host_find_row(const struct mock_host *h, const char *id)
{
    for (int i = 0; i < h->row_count; ++i) {
        if (h->row_active[i] && strcmp(h->rows[i].id, id) == 0) {
            return i;
        }
    }
    return -1;
}

static uint32_t catalog_mask(int hidden)
{
    size_t count = 0u;
    const z63_extension_desc_t *catalog = z63_feature_catalog(&count);
    uint32_t mask = 0u;
    for (size_t i = 0u; i < count && i < 32u; ++i) {
        int is_hidden = (catalog[i].flags & Z63_EXT_FLAG_HIDDEN) != 0u;
        if (is_hidden == (hidden != 0)) {
            mask |= UINT32_C(1) << i;
        }
    }
    return mask;
}

static void test_catalog(void)
{
    static const char *const expected[15] = {
        "battery_guard", "cfgmenu", "compose", "false_color",
        "gyro_gcsv", "h265_quality", "ai_model_switch", "nraw_tier",
        "paired_hdr", "photo_presets", "prores_ctrl", "r3d_ne",
        "raw_quality", "video_color_lut", "af_subject_overlay"
    };
    size_t count = 0u;
    const z63_extension_desc_t *catalog = z63_feature_catalog(&count);
    assert(catalog != NULL && count == Z63_FEATURE_CATALOG_COUNT);
    for (size_t i = 0u; i < 15u; ++i) {
        int found = 0;
        for (size_t j = 0u; j < count; ++j) {
            if (strcmp(catalog[j].id, expected[i]) == 0) {
                assert((catalog[j].flags & Z63_EXT_FLAG_UI_ROW) != 0u);
                assert(catalog[j].native_location != NULL);
                found = 1;
            }
        }
        assert(found);
    }
    for (size_t i = 0u; i < count; ++i) {
        assert(catalog[i].id_code != 0u);
        assert(catalog[i].id != NULL && catalog[i].id[0] != '\0');
        assert(catalog[i].category >= Z63_CATEGORY_PHOTO &&
               catalog[i].category <= Z63_CATEGORY_SYSTEM);
        for (size_t j = i + 1u; j < count; ++j) {
            assert(strcmp(catalog[i].id, catalog[j].id) != 0);
            assert(catalog[i].id_code != catalog[j].id_code);
            if ((catalog[i].flags & Z63_EXT_FLAG_UI_ROW) &&
                (catalog[j].flags & Z63_EXT_FLAG_UI_ROW) &&
                catalog[i].native_area == catalog[j].native_area &&
                catalog[i].native_page == catalog[j].native_page) {
                assert(catalog[i].native_order != catalog[j].native_order);
                assert(catalog[i].row_id != catalog[j].row_id);
                assert(catalog[i].control_id != catalog[j].control_id);
            }
        }
        if (catalog[i].id_code == Z63_FEATURE_ZH_FONT) {
            assert(catalog[i].kind == Z63_EXT_KIND_FONT);
            assert((catalog[i].flags & Z63_EXT_FLAG_DEFAULT_ON) != 0u);
            assert((catalog[i].flags & Z63_EXT_FLAG_UI_ROW) == 0u);
        }
        if (catalog[i].id_code == Z63_FEATURE_RAW_PRECAPTURE) {
            assert(catalog[i].kind == Z63_EXT_KIND_PROVIDER);
            assert(catalog[i].category == Z63_CATEGORY_PHOTO);
            assert((catalog[i].flags & Z63_EXT_FLAG_UI_ROW) == 0u);
            assert(catalog[i].native_location != NULL);
            assert(strcmp(catalog[i].id, "raw_precapture") == 0);
        }
        if (catalog[i].id_code == Z63_FEATURE_WAV_SHUTTER) {
            assert(catalog[i].kind == Z63_EXT_KIND_PROVIDER);
            assert(catalog[i].category == Z63_CATEGORY_SYSTEM);
            assert((catalog[i].flags & Z63_EXT_FLAG_UI_ROW) == 0u);
            assert((catalog[i].flags & Z63_EXT_FLAG_HIDDEN) == 0u);
            assert(strcmp(catalog[i].id, "wav_shutter") == 0);
            assert(catalog[i].native_location != NULL);
        }
        if (catalog[i].id_code == Z63_FEATURE_DESQUEEZE) {
            assert(catalog[i].category == Z63_CATEGORY_VIDEO);
            assert((catalog[i].flags & Z63_EXT_FLAG_UI_ROW) != 0u);
        }
        if (catalog[i].id_code == Z63_FEATURE_DEBUG_BRIDGE) {
            assert(catalog[i].category == Z63_CATEGORY_SYSTEM);
            assert((catalog[i].flags & Z63_EXT_FLAG_UI_ROW) == 0u);
        }
    }
    int pixel_shift = 0;
    for (size_t i = 0u; i < count; ++i) {
        if (strcmp(catalog[i].id, "pixel_shift_merge") == 0) {
            assert(catalog[i].id_code == Z63_FEATURE_PIXEL_SHIFT);
            assert((catalog[i].flags & Z63_EXT_FLAG_UI_ROW) == 0u);
            assert((catalog[i].flags & Z63_EXT_FLAG_HIDDEN) == 0u);
            assert(strcmp(catalog[i].provider, "camera.photo.pixel_shift") == 0);
            pixel_shift = 1;
        }
    }
    assert(pixel_shift);
    static const char *const hidden_ids[] = {
        "battery_guard", "cfgmenu", "compose", "false_color", "gyro_gcsv",
        "paired_hdr", "photo_presets", "r3d_ne", "raw_quality", "video_color_lut",
        "af_subject_overlay"
    };
    for (size_t k = 0u; k < sizeof(hidden_ids) / sizeof(hidden_ids[0]); ++k) {
        int found = 0;
        for (size_t i = 0u; i < count; ++i) {
            if (strcmp(catalog[i].id, hidden_ids[k]) == 0) {
                assert((catalog[i].flags & Z63_EXT_FLAG_HIDDEN) != 0u);
                found = 1;
            }
        }
        assert(found);
    }
    static const char *const visible_ids[] = {
        "h265_quality", "ai_model_switch", "nraw_tier", "prores_ctrl",
        "zh_font", "raw_precapture", "item51.nlog_nr", "item51.log_type",
        "item51.view_assist", "desqueeze", "debug_bridge", "photo_tools",
        "wav_shutter", "theme", "card_cleanup", "video_orient", "handheld_guide",
        "pixel_shift_merge"
    };
    for (size_t k = 0u; k < sizeof(visible_ids) / sizeof(visible_ids[0]); ++k) {
        int found = 0;
        for (size_t i = 0u; i < count; ++i) {
            if (strcmp(catalog[i].id, visible_ids[k]) == 0) {
                assert((catalog[i].flags & Z63_EXT_FLAG_HIDDEN) == 0u);
                found = 1;
            }
        }
        assert(found);
    }
    assert(catalog_mask(0) == UINT32_C(0x1fbfc4e0));  /* + pixel_shift_merge (23), theme (25), card_cleanup (26), video_orient (27), handheld_guide (28) */
    assert(catalog_mask(1) == UINT32_C(0x403b1f));
    printf("PASS catalog: stable IDs, hidden shells and confirmed menu entries\n");
}

static void test_first_boot_and_gate(void)
{
    struct mock_host h;
    z63_fenestra_host_t host;
    z63_fenestra_adapter_t adapter;
    init_mock(&h, &host);
    assert(z63_fenestra_adapter_init(&adapter, &host, &h.font, NULL) == 0);
    assert(z63_fenestra_adapter_boot(&adapter) == 0);

    assert(adapter.gate.master_on == 1);
    assert(adapter.font_armed == 1);
    assert(adapter.font_last_result == Z63_FONT_OK);
    assert(h.ptrs_slot != (uint64_t)(uintptr_t)h.stock_ptrs);
    assert(h.opened_path[0] == 'A');
    assert(strcmp(h.opened_path, Z63_FENESTRA_FONT_PATH) == 0);
    assert(adapter.gate.count == Z63_FEATURE_CATALOG_COUNT);
    const uint32_t all_mask =
        (UINT32_C(1) << Z63_FEATURE_CATALOG_COUNT) - 1u;
    const uint32_t visible_mask = catalog_mask(0);
    assert(adapter.gate.enabled_mask == all_mask);
    assert(adapter.gate.armed_mask == visible_mask);
    assert(h.active_rows == 9 && h.visible_rows == 9);
    assert(host_has_active_row(&h, "h265_quality"));
    assert(host_has_active_row(&h, "ai_model_switch"));
    assert(!host_has_active_row(&h, "raw_quality"));
    assert(!host_has_active_row(&h, "false_color"));
    assert(!host_has_active_row(&h, "battery_guard"));
    assert(h.saved_master == 1 && h.save_calls >= 1);
    assert(z63_fenestra_adapter_feature_allowed(&adapter, "h265_quality"));
    assert(z63_fenestra_adapter_feature_allowed(&adapter, "raw_precapture"));
    assert(z63_fenestra_adapter_feature_allowed(&adapter, "wav_shutter"));
    assert(!z63_fenestra_adapter_feature_allowed(&adapter, "raw_quality"));
    assert(!z63_fenestra_adapter_feature_allowed(&adapter, "r3d_ne"));
    assert(!z63_fenestra_adapter_feature_enabled(&adapter, Z63_FEATURE_RAW_QUALITY));
    assert(z63_fenestra_adapter_set_feature(&adapter, Z63_FEATURE_RAW_QUALITY, 1) ==
           Z63_GATE_ERR_GATED);
    assert(adapter.gate.enabled_mask == all_mask);

    int h265_row = host_find_row(&h, "h265_quality");
    assert(h265_row >= 0);
    int h265 = -1;
    for (uint32_t i = 0u; i < adapter.gate.count; ++i) {
        if (strcmp(adapter.gate.entries[i].desc.id, "h265_quality") == 0) {
            h265 = (int)i;
        }
    }
    assert(h265 >= 0);
    assert(adapter.gate.entries[h265].desc.native_area == Z63_MENU_AREA_VIDEO);
    assert(adapter.gate.entries[h265].desc.native_page == 0u);
    assert(strcmp(adapter.gate.entries[h265].desc.native_location,
                  "video.record.quality.h265") == 0);
    assert(z63_fenestra_adapter_dispatch(&adapter,
                                         (void *)(uintptr_t)(0x100u + (uintptr_t)h265_row),
                                         0x51u, 4u) == 0);
    assert(h.event_calls == 1 && h.last_event == 0x51u && h.last_value == 4u);

    int slice = h.log_count;
    assert(z63_fenestra_adapter_set_master(&adapter, 0) == 0);
    assert(adapter.gate.master_on == 0 && adapter.font_armed == 0);
    assert(h.ptrs_slot == (uint64_t)(uintptr_t)h.stock_ptrs);
    assert(h.sizes_slot == (uint64_t)(uintptr_t)h.stock_sizes);
    assert(h.active_rows == 0 && h.visible_rows == 0);
    assert(h.saved_master == 0);
    assert(h.saved_mask == all_mask);
    int first_rollback = -1;
    int last_row_op = -1;
    for (int i = slice; i < h.log_count; ++i) {
        if (h.log[i].kind == LOG_SHOW && h.log[i].value == 0) {
            last_row_op = i;
        }
        if (h.log[i].kind == LOG_UNREGISTER) {
            last_row_op = i;
        }
        if (h.log[i].kind == LOG_ROLLBACK && first_rollback < 0) {
            first_rollback = i;
        }
    }
    assert(first_rollback > last_row_op && last_row_op >= slice);
    uint32_t events_before = (uint32_t)h.event_calls;
    assert(z63_fenestra_adapter_dispatch(&adapter,
                                         (void *)(uintptr_t)(0x100u + (uintptr_t)h265_row),
                                         0x51u, 5u) == Z63_GATE_ERR_GATED);
    assert((uint32_t)h.event_calls == events_before);
    assert(!z63_fenestra_adapter_feature_allowed(&adapter, "h265_quality"));
    assert(!z63_fenestra_adapter_feature_allowed(&adapter, "raw_precapture"));
    assert(!z63_fenestra_adapter_feature_allowed(&adapter, "wav_shutter"));

    assert(z63_fenestra_adapter_set_master(&adapter, 1) == 0);
    assert(adapter.gate.master_on == 1 && adapter.font_armed == 1);
    assert(h.ptrs_slot != (uint64_t)(uintptr_t)h.stock_ptrs);
    assert(h.active_rows == 9 && h.visible_rows == 9);
    assert(h.font_open_count == 2);

    int resets_before = h.reset_calls;
    int rollbacks_before = h.rollback_calls;
    assert(z63_fenestra_adapter_restore_factory(&adapter) == 0);
    assert(adapter.gate.master_on == 0 && adapter.font_armed == 0);
    assert(h.active_rows == 0 && h.visible_rows == 0);
    assert(h.ptrs_slot == (uint64_t)(uintptr_t)h.stock_ptrs);
    assert(h.reset_calls == resets_before + (int)(Z63_FEATURE_CATALOG_COUNT - 1u));
    assert(h.rollback_calls == rollbacks_before + (int)(Z63_FEATURE_CATALOG_COUNT - 1u));
    assert(h.saved_master == 0);
    printf("PASS gate: unregister rows -> rollback stock -> hide font, dispatch gated\n");
}

static void test_saved_off_and_missing_font(void)
{
    struct mock_host h;
    z63_fenestra_host_t host;
    z63_fenestra_adapter_t adapter;

    init_mock(&h, &host);
    h.state_present = 1;
    h.saved_master = 0;
    assert(z63_fenestra_adapter_init(&adapter, &host, &h.font, NULL) == 0);
    assert(z63_fenestra_adapter_boot(&adapter) == 0);
    assert(adapter.gate.master_on == 0);
    assert(adapter.font_armed == 0);
    assert(h.ptrs_slot == (uint64_t)(uintptr_t)h.stock_ptrs);
    assert(h.active_rows == 0 && h.visible_rows == 0);
    assert(h.arm_calls == 0 && h.font_open_count == 0);

    init_mock(&h, &host);
    h.font_missing = 1;
    assert(z63_fenestra_adapter_init(&adapter, &host, &h.font, NULL) == 0);
    assert(z63_fenestra_adapter_boot(&adapter) == 0);
    assert(adapter.gate.master_on == 1);
    assert(adapter.font_armed == 0);
    assert(adapter.font_last_result == Z63_FONT_ERR_OPEN);
    assert(adapter.gate.failed_arm_mask ==
           (UINT32_C(1) << (Z63_FEATURE_ZH_FONT - 1u)));
    assert((adapter.gate.armed_mask &
            (UINT32_C(1) << (Z63_FEATURE_ZH_FONT - 1u))) == 0u);
    assert(h.ptrs_slot == (uint64_t)(uintptr_t)h.stock_ptrs);
    assert(h.active_rows == 9 && h.visible_rows == 9);
    assert(host_has_active_row(&h, "h265_quality"));
    assert(z63_fenestra_adapter_set_master(&adapter, 0) == 0);
    assert(adapter.gate.failed_rollback_mask == 0u);

    init_mock(&h, &host);
    h.load_result = -10;
    assert(z63_fenestra_adapter_init(&adapter, &host, &h.font, NULL) == 0);
    assert(z63_fenestra_adapter_boot(&adapter) == 0);
    assert(adapter.gate.master_on == 0);
    assert(adapter.font_armed == 0);
    assert(h.active_rows == 0 && h.visible_rows == 0);
    assert(h.ptrs_slot == (uint64_t)(uintptr_t)h.stock_ptrs);
    assert(h.saved_master == 0);
    assert(adapter.last_result == Z63_GATE_ERR_STATE);
    printf("PASS policy: saved off stays stock; missing HIF never blocks native rows\n");
}

static void test_feature_toggle_and_persistence(void)
{
    struct mock_host h;
    z63_fenestra_host_t host;
    z63_fenestra_adapter_t adapter;
    const uint32_t all = (UINT32_C(1) << Z63_FEATURE_CATALOG_COUNT) - 1u;
    const uint32_t h265 = UINT32_C(1) << (Z63_FEATURE_H265_QUALITY - 1u);

    init_mock(&h, &host);
    assert(z63_fenestra_adapter_init(&adapter, &host, &h.font, NULL) == 0);
    assert(z63_fenestra_adapter_boot(&adapter) == 0);
    assert(z63_fenestra_adapter_feature_enabled(&adapter, Z63_FEATURE_H265_QUALITY));
    assert(z63_fenestra_adapter_set_feature(&adapter, Z63_FEATURE_H265_QUALITY, 0) == 0);
    assert(!z63_fenestra_adapter_feature_enabled(&adapter, Z63_FEATURE_H265_QUALITY));
    assert(!z63_fenestra_adapter_feature_allowed(&adapter, "h265_quality"));
    assert(h.saved_mask == (all & ~h265));
    assert(h.active_rows == 8 && h.visible_rows == 8);

    assert(z63_fenestra_adapter_set_master(&adapter, 0) == 0);
    assert(h.saved_mask == (all & ~h265));
    assert(z63_fenestra_adapter_set_feature(&adapter, Z63_FEATURE_H265_QUALITY, 1) ==
           Z63_GATE_ERR_GATED);
    assert(h.saved_mask == (all & ~h265));

    struct mock_host h2;
    z63_fenestra_host_t host2;
    init_mock(&h2, &host2);
    h2.state_present = 1;
    h2.saved_master = 0;
    h2.saved_mask = all & ~h265;
    assert(z63_fenestra_adapter_init(&adapter, &host2, &h2.font, NULL) == 0);
    assert(z63_fenestra_adapter_boot(&adapter) == 0);
    assert(adapter.gate.master_on == 0);
    assert(h2.active_rows == 0);
    assert(z63_fenestra_adapter_set_master(&adapter, 1) == 0);
    assert(adapter.gate.master_on == 1);
    assert(!z63_fenestra_adapter_feature_enabled(&adapter, Z63_FEATURE_H265_QUALITY));
    assert(h2.active_rows == 8 && h2.visible_rows == 8);
    assert(adapter.gate.armed_mask == (catalog_mask(0) & ~h265));
    assert(z63_fenestra_adapter_set_feature(&adapter, Z63_FEATURE_H265_QUALITY, 1) == 0);
    assert(z63_fenestra_adapter_feature_allowed(&adapter, "h265_quality"));
    assert(h2.saved_mask == all);
    assert(h2.active_rows == 9 && h2.visible_rows == 9);
    printf("PASS features: independent switches arm/unregister/rollback and persist mask\n");
}

struct core_mock {
    int arm_fail_code;
    int rollback_fail_code;
    int arm_calls;
    int rollback_calls;
    int register_calls;
    int show_calls;
    int unregister_calls;
    int save_calls;
    int saved_master;
    uint32_t saved_mask;
    int rollback_seen[8];
    int rollback_count;
    int active_rows;
    int visible_rows;
};

static int core_arm(void *ctx, const z63_extension_desc_t *desc)
{
    struct core_mock *m = (struct core_mock *)ctx;
    m->arm_calls++;
    return (int)desc->id_code == m->arm_fail_code ? -6 : 0;
}

static int core_rollback(void *ctx, const z63_extension_desc_t *desc)
{
    struct core_mock *m = (struct core_mock *)ctx;
    m->rollback_calls++;
    if (m->rollback_count < 8) {
        m->rollback_seen[m->rollback_count] = (int)desc->id_code;
    }
    m->rollback_count++;
    return (int)desc->id_code == m->rollback_fail_code ? -7 : 0;
}

static int core_register(void *ctx, const z63_extension_desc_t *desc,
                         void **out)
{
    struct core_mock *m = (struct core_mock *)ctx;
    m->register_calls++;
    m->active_rows++;
    *out = (void *)(uintptr_t)(0x200u + (uintptr_t)desc->id_code);
    return 0;
}

static int core_show(void *ctx, void *handle, int visible)
{
    struct core_mock *m = (struct core_mock *)ctx;
    (void)handle;
    m->show_calls++;
    if (visible) {
        m->visible_rows++;
    } else if (m->visible_rows > 0) {
        m->visible_rows--;
    }
    return 0;
}

static int core_unregister(void *ctx, void *handle)
{
    struct core_mock *m = (struct core_mock *)ctx;
    (void)handle;
    m->unregister_calls++;
    if (m->active_rows > 0) {
        m->active_rows--;
    }
    return 0;
}

static int core_save(void *ctx, int master_on, uint32_t enabled_mask)
{
    struct core_mock *m = (struct core_mock *)ctx;
    m->save_calls++;
    m->saved_master = master_on;
    m->saved_mask = enabled_mask;
    return 0;
}

static z63_extension_port_ops_t core_ops(struct core_mock *m)
{
    z63_extension_port_ops_t ops;
    memset(&ops, 0, sizeof(ops));
    ops.ctx = m;
    ops.feature_arm = core_arm;
    ops.feature_rollback = core_rollback;
    ops.menu_register = core_register;
    ops.menu_show = core_show;
    ops.menu_unregister = core_unregister;
    ops.state_save = core_save;
    return ops;
}

static z63_extension_desc_t core_desc(uint32_t code, const char *id,
                                      int32_t order)
{
    z63_extension_desc_t d;
    memset(&d, 0, sizeof(d));
    d.id_code = code;
    d.id = id;
    d.provider = "mock.provider";
    d.native_location = "mock.menu";
    d.kind = Z63_EXT_KIND_PROVIDER;
    d.flags = Z63_EXT_FLAG_UI_ROW;
    d.native_area = Z63_MENU_AREA_VIDEO;
    d.native_page = 42u;
    d.native_order = order;
    d.row_id = 100u + code;
    d.control_id = 200u + code;
    return d;
}

static void test_core_conflicts_and_failures(void)
{
    struct core_mock m;
    z63_extension_gate_t gate;
    z63_extension_port_ops_t ops;
    memset(&m, 0, sizeof(m));
    ops = core_ops(&m);
    assert(z63_extension_gate_init(&gate, &ops, 0) == 0);
    z63_extension_desc_t a = core_desc(1u, "a", 10);
    z63_extension_desc_t b = core_desc(2u, "b", 20);
    z63_extension_desc_t c = core_desc(3u, "c", 30);
    assert(z63_extension_gate_register(&gate, &a) == 0);
    z63_extension_desc_t dup_id = core_desc(4u, "a", 40);
    assert(z63_extension_gate_register(&gate, &dup_id) ==
           Z63_GATE_ERR_DUPLICATE);
    z63_extension_desc_t dup_order = core_desc(5u, "d", 10);
    assert(z63_extension_gate_register(&gate, &dup_order) ==
           Z63_GATE_ERR_DUPLICATE);
    z63_extension_desc_t dup_control = core_desc(6u, "e", 50);
    dup_control.control_id = a.control_id;
    assert(z63_extension_gate_register(&gate, &dup_control) ==
           Z63_GATE_ERR_DUPLICATE);
    assert(gate.count == 1u);
    assert(z63_extension_gate_register(&gate, &b) == 1);
    assert(z63_extension_gate_register(&gate, &c) == 2);

    m.rollback_fail_code = 1;
    assert(z63_extension_gate_set_master(&gate, 1) == 0);
    assert(m.active_rows == 3 && m.visible_rows == 3);
    assert(z63_extension_gate_set_master(&gate, 0) == Z63_GATE_ERR_ROLLBACK);
    assert(gate.master_on == 0);
    assert(m.active_rows == 0 && m.visible_rows == 0);
    assert(m.rollback_count == 3);
    assert(m.rollback_seen[0] == 3 && m.rollback_seen[1] == 2 &&
           m.rollback_seen[2] == 1);
    assert(gate.failed_rollback_mask == 1u);
    assert(m.saved_master == 0);

    memset(&m, 0, sizeof(m));
    ops = core_ops(&m);
    assert(z63_extension_gate_init(&gate, &ops, 0) == 0);
    assert(z63_extension_gate_register(&gate, &a) == 0);
    assert(z63_extension_gate_register(&gate, &b) == 1);
    m.arm_fail_code = 1;
    assert(z63_extension_gate_set_master(&gate, 1) == Z63_GATE_ERR_ARM);
    assert(m.rollback_calls == 1);
    assert(gate.master_on == 1);
    assert((gate.armed_mask & 1u) == 0u);
    assert((gate.armed_mask & 2u) == 2u);
    assert(gate.failed_arm_mask == 1u);
    assert(m.active_rows == 1 && m.visible_rows == 1);
    m.arm_fail_code = 0;
    assert(z63_extension_gate_set_master(&gate, 1) == 0);
    assert(gate.failed_arm_mask == 0u);
    assert(gate.armed_mask == 3u);
    assert(m.active_rows == 2 && m.visible_rows == 2);

    memset(&m, 0, sizeof(m));
    ops = core_ops(&m);
    assert(z63_extension_gate_init(&gate, &ops, 1) == 0);
    assert(z63_extension_gate_boot(&gate) == 0);
    assert(z63_extension_gate_register(&gate, &a) == 0);
    assert(gate.master_on == 1 && m.arm_calls == 1);
    assert(m.active_rows == 1 && m.visible_rows == 1);
    assert(m.save_calls == 2 && m.saved_master == 1);

    memset(&m, 0, sizeof(m));
    ops = core_ops(&m);
    assert(z63_extension_gate_init(&gate, &ops, 1) == 0);
    assert(z63_extension_gate_register(&gate, &a) == 0);
    assert(z63_extension_gate_register(&gate, &b) == 1);
    assert(z63_extension_gate_boot(&gate) == 0);
    assert(m.active_rows == 2 && m.visible_rows == 2);
    assert(z63_extension_gate_set_feature(&gate, 1u, 0) == 0);
    assert(!z63_extension_gate_feature_enabled(&gate, 1u));
    assert(!z63_extension_gate_feature_allowed(&gate, "a"));
    assert((gate.enabled_mask & 1u) == 0u);
    assert(m.active_rows == 1 && m.visible_rows == 1);
    assert(z63_extension_gate_set_master(&gate, 0) == 0);
    assert(z63_extension_gate_set_feature(&gate, 1u, 1) == Z63_GATE_ERR_GATED);
    assert((gate.enabled_mask & 1u) == 0u);
    printf("PASS core: conflict fail-closed, rollback continues, failed arm stays hidden\n");
}

int main(void)
{
    test_catalog();
    test_first_boot_and_gate();
    test_saved_off_and_missing_font();
    test_feature_toggle_and_persistence();
    test_core_conflicts_and_failures();
    printf("ALL FENESTRA GATE HOST TESTS PASSED!\n");
    return 0;
}
