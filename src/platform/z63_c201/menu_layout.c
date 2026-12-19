#include "menu_layout.h"
#include "item51.h"
#include "fenestra_memory.h"

static const uint64_t select_events[4] = {0x2b3u, 0x2b8u, 0x2ccu, 0x2dbu};

static FxResult copy_handler(FxNativeEvent *out,
                             const uintptr_t *stock_events,
                             uint32_t row,
                             uint64_t terminal,
                             uintptr_t action,
                             uint64_t page) {
    if (!stock_events || !stock_events[row] || !action || !page || !terminal)
        return FX_ARGUMENT;
    const FxNativeEvent *source =
        (const FxNativeEvent *)(uintptr_t)stock_events[row];
    uint32_t count = 0u;
    while (count < FX_Z63_MENU_HANDLER_EVENTS &&
           (source[count].event & 0xffffu) != terminal)
        ++count;
    if (count == FX_Z63_MENU_HANDLER_EVENTS)
        return FX_INTEGRITY;
    ++count;
    memset(out, 0, FX_Z63_MENU_HANDLER_EVENTS * sizeof(*out));
    memcpy(out, source, count * sizeof(*out));
    uint32_t hits = 0u;
    for (uint32_t i = 0u; i < count; ++i) {
        for (uint32_t k = 0u; k < 4u; ++k) {
            if ((out[i].event & 0xffffu) == select_events[k]) {
                out[i].callback = action;
                out[i].condition = 0u;
                out[i].next = page;
                ++hits;
            }
        }
    }
    return hits ? FX_OK : FX_INTEGRITY;
}

static void place_row(FxNativeRow *row, const FxNativeRow *donor,
                      uint32_t text, uint32_t id) {
    *row = *donor;
    row->word[0] = text;
    row->word[2] = 0xffffu;
    /* 0x403ba770 routes word[4] bits 0x10/0x200/0x2000 away from fx_z63_menu_text
     * (type 2) and zeroes text_id >= 300; bit 0x0d enables stock right-value slots. */
    row->word[4] = (donor->word[4] & ~UINT32_C(0x221d)) | UINT32_C(0x40);
    row->word[5] = 0xffffu;
    row->word[6] = id;
}

FxResult fx_z63_video_layout_filtered(
    FxNativeRow rows[FX_Z63_VIDEO_ROWS],
    uintptr_t events[FX_Z63_VIDEO_ROWS],
    FxNativeEvent handlers[FX_Z63_MENU_HANDLERS][FX_Z63_MENU_HANDLER_EVENTS],
    const FxNativeRow *stock_rows,
    const uintptr_t *stock_events,
    uint32_t stock_count,
    const FxZ63VideoLayout *layout,
    uint32_t enabled_features,
    uint32_t *out_count) {
    if (!rows || !events || !handlers || !stock_rows || !stock_events ||
        !layout || !out_count || stock_count != FX_Z63_VIDEO_STOCK_ROWS ||
        stock_rows[9].word[6] != FX_Z63_VIDEO_NRAW_STOCK_ROW_ID ||
        stock_rows[19].word[6] != FX_Z63_VIDEO_ISO_STOCK_ROW_ID ||
        !stock_events[9] || !stock_events[19] ||
        !layout->action || !layout->terminal ||
        !layout->nraw_page || !layout->h265_page || !layout->desq_page ||
        !layout->nraw_row || !layout->h265_row || !layout->desq_row ||
        !layout->nraw_text || !layout->h265_text || !layout->desq_text)
        return FX_ARGUMENT;
    const int do_nraw = (enabled_features & FX_Z63_VIDEO_FEATURE_NRAW) != 0u;
    const int do_h265 = (enabled_features & FX_Z63_VIDEO_FEATURE_H265) != 0u;
    const int do_desq = (enabled_features & FX_Z63_VIDEO_FEATURE_DESQ) != 0u;
    const int do_prores = layout->prores_row && layout->prores_text && layout->prores_page &&
                          (enabled_features & FX_Z63_VIDEO_FEATURE_PRORES) != 0u;
    const int do_log = layout->include_log &&
                       (enabled_features & FX_Z63_VIDEO_FEATURE_LOG) != 0u;
    const int do_nlog_nr = layout->enable_nlog_nr &&
                           (enabled_features & FX_Z63_VIDEO_FEATURE_NLOG_NR) != 0u;
    /* Portrait video: its own row after the others (any stock donor row 9). */
    const int do_orient = layout->orient_row && layout->orient_text && layout->orient_page &&
                          (enabled_features & FX_Z63_VIDEO_FEATURE_ORIENT) != 0u;
    if (do_nlog_nr && !layout->nlog_nr_page)
        return FX_ARGUMENT;
    if (do_log && (!layout->log_page || !layout->log_row || !layout->log_text))
        return FX_ARGUMENT;

    FxResult rc = FX_OK;
    if (do_nraw)
        rc = copy_handler(handlers[FX_Z63_HANDLER_NRAW], stock_events, 9u,
                          layout->terminal, layout->action, layout->nraw_page);
    if (rc == FX_OK && do_h265)
        rc = copy_handler(handlers[FX_Z63_HANDLER_H265], stock_events, 9u,
                          layout->terminal, layout->action, layout->h265_page);
    if (rc == FX_OK && do_desq)
        rc = copy_handler(handlers[FX_Z63_HANDLER_DESQ], stock_events, 9u,
                          layout->terminal, layout->action, layout->desq_page);
    if (rc == FX_OK && do_prores)
        rc = copy_handler(handlers[FX_Z63_HANDLER_PRORES], stock_events, 9u,
                          layout->terminal, layout->action, layout->prores_page);
    if (rc == FX_OK && do_log)
        rc = copy_handler(handlers[FX_Z63_HANDLER_LOG], stock_events, 9u,
                          layout->terminal, layout->action, layout->log_page);
    if (rc == FX_OK && do_orient)
        rc = copy_handler(handlers[FX_Z63_HANDLER_ORIENT], stock_events, 9u,
                          layout->terminal, layout->action, layout->orient_page);
    if (rc == FX_OK && do_nlog_nr)
        rc = copy_handler(handlers[FX_Z63_HANDLER_NLOG_NR], stock_events, 19u,
                          layout->terminal, layout->action, layout->nlog_nr_page);
    if (rc != FX_OK)
        return rc;

    memcpy(rows, stock_rows, FX_Z63_VIDEO_STOCK_ROWS * sizeof(*rows));
    memcpy(events, stock_events, FX_Z63_VIDEO_STOCK_ROWS * sizeof(*events));
    uint32_t count = FX_Z63_VIDEO_STOCK_ROWS;
    if (do_nraw) {
        place_row(&rows[9], &stock_rows[9], layout->nraw_text, layout->nraw_row);
        events[9] = (uintptr_t)handlers[FX_Z63_HANDLER_NRAW];
    }
    uint32_t at = 10u;
    if (do_h265) {
        memmove(&rows[at + 1u], &rows[at], (count - at) * sizeof(*rows));
        memmove(&events[at + 1u], &events[at], (count - at) * sizeof(*events));
        place_row(&rows[at], &stock_rows[9], layout->h265_text, layout->h265_row);
        events[at] = (uintptr_t)handlers[FX_Z63_HANDLER_H265];
        ++at;
        ++count;
    }
    if (do_desq) {
        memmove(&rows[at + 1u], &rows[at], (count - at) * sizeof(*rows));
        memmove(&events[at + 1u], &events[at], (count - at) * sizeof(*events));
        place_row(&rows[at], &stock_rows[9], layout->desq_text, layout->desq_row);
        events[at] = (uintptr_t)handlers[FX_Z63_HANDLER_DESQ];
        ++at;
        ++count;
    }
    if (do_prores) {
        memmove(&rows[at + 1u], &rows[at], (count - at) * sizeof(*rows));
        memmove(&events[at + 1u], &events[at], (count - at) * sizeof(*events));
        place_row(&rows[at], &stock_rows[9], layout->prores_text, layout->prores_row);
        events[at] = (uintptr_t)handlers[FX_Z63_HANDLER_PRORES];
        ++at;
        ++count;
    }
    if (do_log) {
        memmove(&rows[at + 1u], &rows[at], (count - at) * sizeof(*rows));
        memmove(&events[at + 1u], &events[at], (count - at) * sizeof(*events));
        place_row(&rows[at], &stock_rows[9], layout->log_text, layout->log_row);
        events[at] = (uintptr_t)handlers[FX_Z63_HANDLER_LOG];
        ++at;
        ++count;
    }
    if (do_orient) {
        memmove(&rows[at + 1u], &rows[at], (count - at) * sizeof(*rows));
        memmove(&events[at + 1u], &events[at], (count - at) * sizeof(*events));
        place_row(&rows[at], &stock_rows[9], layout->orient_text, layout->orient_row);
        events[at] = (uintptr_t)handlers[FX_Z63_HANDLER_ORIENT];
        ++count;
    }
    uint32_t inserts = count - FX_Z63_VIDEO_STOCK_ROWS;
    if (do_nlog_nr)
        events[19u + inserts] = (uintptr_t)handlers[FX_Z63_HANDLER_NLOG_NR];
    *out_count = count;
    return FX_OK;
}

FxResult fx_z63_video_layout(
    FxNativeRow rows[FX_Z63_VIDEO_ROWS],
    uintptr_t events[FX_Z63_VIDEO_ROWS],
    FxNativeEvent handlers[FX_Z63_MENU_HANDLERS][FX_Z63_MENU_HANDLER_EVENTS],
    const FxNativeRow *stock_rows,
    const uintptr_t *stock_events,
    uint32_t stock_count,
    const FxZ63VideoLayout *layout,
    uint32_t *out_count) {
    return fx_z63_video_layout_filtered(
        rows, events, handlers, stock_rows, stock_events, stock_count,
        layout, FX_Z63_VIDEO_FEATURE_ALL, out_count);
}

FxResult fx_z63_monitor_layout(
    uintptr_t events[FX_Z63_MONITOR_STOCK_ROWS],
    FxNativeEvent handler[FX_Z63_MENU_HANDLER_EVENTS],
    const uintptr_t *stock_events,
    const FxZ63MonitorLayout *layout) {
    if (!events || !handler || !stock_events || !layout ||
        layout->row != FX_Z63_MONITOR_VIEW_ASSIST_ROW)
        return FX_ARGUMENT;
    memcpy(events, stock_events,
           FX_Z63_MONITOR_STOCK_ROWS * sizeof(*events));
    if (!layout->enabled)
        return FX_OK;
    if (!layout->action || !layout->terminal || !layout->page)
        return FX_ARGUMENT;
    FxResult rc = copy_handler(handler, stock_events, layout->row,
                               layout->terminal, layout->action, layout->page);
    if (rc != FX_OK)
        return rc;
    events[layout->row] = (uintptr_t)handler;
    return FX_OK;
}

FxResult fx_z63_frame_layout_prepare(FxNativeRow rows[FX_Z63_FRAME_ROWS]) {
    static const uint32_t hidden[FX_Z63_ITEM51_OG_TEXT_COUNT] = {
        0x3192u, 0x3193u, 0x3194u, 0x3199u, 0x319au, 0x319bu, 0x3191u, 0x3198u,
    };
    static const uint32_t index[FX_Z63_ITEM51_OG_TEXT_COUNT] = {
        70u, 71u, 72u, 82u, 83u, 84u, 69u, 81u,
    };
    static const uint32_t twin[FX_Z63_ITEM51_OG_TEXT_COUNT] = {
        75u, 76u, 77u, 87u, 88u, 89u, 74u, 86u,
    };
    static const uint32_t twin_id[FX_Z63_ITEM51_OG_TEXT_COUNT] = {
        0x3203u, 0x3204u, 0x3205u, 0x3208u, 0x3209u, 0x320au,
        0x3202u, 0x3207u,
    };
    if (!rows) return FX_ARGUMENT;
    for (uint32_t i = 0u; i < FX_Z63_ITEM51_OG_TEXT_COUNT; ++i) {
        if (index[i] >= FX_Z63_FRAME_ROWS || twin[i] >= FX_Z63_FRAME_ROWS ||
            rows[index[i]].word[6] != hidden[i] ||
            rows[twin[i]].word[6] != twin_id[i])
            return FX_INTEGRITY;
    }
    if (rows[68u].word[6] != 0x3190u || rows[80u].word[6] != 0x3197u)
        return FX_INTEGRITY;
    for (uint32_t i = 0u; i < FX_Z63_ITEM51_OG_TEXT_COUNT; ++i) {
        rows[index[i]].word[0] = FX_Z63_ITEM51_OG_TEXT_BASE + i;
        rows[index[i]].word[5] = rows[twin[i]].word[5];
    }
    return FX_OK;
}
