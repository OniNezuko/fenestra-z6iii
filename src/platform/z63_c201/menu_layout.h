#ifndef FENESTRA_Z63_MENU_LAYOUT_H
#define FENESTRA_Z63_MENU_LAYOUT_H

#include "fenestra_native_menu.h"
#include <stdint.h>

#define FX_Z63_VIDEO_STOCK_ROWS 45u
#define FX_Z63_VIDEO_ROWS 50u
#define FX_Z63_FRAME_ROWS 127u
#define FX_Z63_MONITOR_STOCK_ROWS 97u
#define FX_Z63_MENU_HANDLER_EVENTS 45u
#define FX_Z63_MENU_HANDLERS 8u
#define FX_Z63_VIDEO_NRAW_STOCK_ROW_ID 0x31B5u
#define FX_Z63_VIDEO_ISO_STOCK_ROW_ID 0x3006u
#define FX_Z63_MONITOR_VIEW_ASSIST_ROW 88u
#define FX_Z63_MONITOR_VIEW_ASSIST_ROW_ID 0x33D1u
#define FX_Z63_VIDEO_FEATURE_NRAW 1u
#define FX_Z63_VIDEO_FEATURE_H265 2u
#define FX_Z63_VIDEO_FEATURE_DESQ 4u
#define FX_Z63_VIDEO_FEATURE_LOG 8u
#define FX_Z63_VIDEO_FEATURE_NLOG_NR 16u
#define FX_Z63_VIDEO_FEATURE_PRORES 32u
#define FX_Z63_VIDEO_FEATURE_ORIENT 64u
#define FX_Z63_VIDEO_FEATURE_ALL \
    (FX_Z63_VIDEO_FEATURE_NRAW | FX_Z63_VIDEO_FEATURE_H265 | \
     FX_Z63_VIDEO_FEATURE_DESQ | FX_Z63_VIDEO_FEATURE_PRORES | \
     FX_Z63_VIDEO_FEATURE_LOG | FX_Z63_VIDEO_FEATURE_NLOG_NR | \
     FX_Z63_VIDEO_FEATURE_ORIENT)

enum {
    FX_Z63_HANDLER_NRAW = 0u,
    FX_Z63_HANDLER_H265 = 1u,
    FX_Z63_HANDLER_DESQ = 2u,
    FX_Z63_HANDLER_PRORES = 3u,
    FX_Z63_HANDLER_LOG = 4u,
    FX_Z63_HANDLER_NLOG_NR = 5u,
    FX_Z63_HANDLER_VIEW_ASSIST = 6u,
    FX_Z63_HANDLER_ORIENT = 7u,
};

typedef struct {
    uint32_t nraw_row, h265_row, desq_row, prores_row, log_row, orient_row;
    uint32_t nraw_text, h265_text, desq_text, prores_text, log_text, orient_text;
    uint64_t terminal, nraw_page, h265_page, desq_page, prores_page, log_page, nlog_nr_page,
        orient_page;
    uintptr_t action;
    int include_log;
    int enable_nlog_nr;
} FxZ63VideoLayout;

typedef struct {
    uint32_t row;
    uint64_t terminal, page;
    uintptr_t action;
    int enabled;
} FxZ63MonitorLayout;

FxResult fx_z63_video_layout(
    FxNativeRow rows[FX_Z63_VIDEO_ROWS],
    uintptr_t events[FX_Z63_VIDEO_ROWS],
    FxNativeEvent handlers[FX_Z63_MENU_HANDLERS][FX_Z63_MENU_HANDLER_EVENTS],
    const FxNativeRow *stock_rows,
    const uintptr_t *stock_events,
    uint32_t stock_count,
    const FxZ63VideoLayout *layout,
    uint32_t *out_count);

FxResult fx_z63_video_layout_filtered(
    FxNativeRow rows[FX_Z63_VIDEO_ROWS],
    uintptr_t events[FX_Z63_VIDEO_ROWS],
    FxNativeEvent handlers[FX_Z63_MENU_HANDLERS][FX_Z63_MENU_HANDLER_EVENTS],
    const FxNativeRow *stock_rows,
    const uintptr_t *stock_events,
    uint32_t stock_count,
    const FxZ63VideoLayout *layout,
    uint32_t enabled_features,
    uint32_t *out_count);

FxResult fx_z63_monitor_layout(
    uintptr_t events[FX_Z63_MONITOR_STOCK_ROWS],
    FxNativeEvent handler[FX_Z63_MENU_HANDLER_EVENTS],
    const uintptr_t *stock_events,
    const FxZ63MonitorLayout *layout);

FxResult fx_z63_frame_layout_prepare(FxNativeRow rows[FX_Z63_FRAME_ROWS]);

#endif
