#include "pixel_shift_menu.h"
#include "pixel_shift.h"
#include "psmerge_builtin.h"
#include "port.h"
#include "fenestra_memory.h"
#include "../../card_boot_native.h"

enum {
    PIXEL_EVENT_BACK = 0x2abu,
    PIXEL_EVENT_SELECT_OK = 0x2b3u,
    PIXEL_EVENT_SELECT_ALT = 0x2b8u,
    PIXEL_EVENT_SELECT_RIGHT = 0x2ccu,
    PIXEL_EVENT_SELECT_MENU = 0x2dbu,
    PIXEL_EVENT_TERMINAL = 0x3f2u,
    PIXEL_STAY = 0x712u,
    PIXEL_BACK_HISTORY = 0x713u,
    PIXEL_RETOUCH_STOCK_ROWS = 11u
};

extern FxNativePage *fx_z63_page_original(uint32_t, uint32_t);

static uint32_t handled(void *context)
{
    (void)context;
    return 1u;
}

static uint32_t open_pixel(void *context)
{
    (void)context;
    return 1u;
}

static uint32_t cycle_size(void *context)
{
    (void)context;
    FxZ63PortState *port = fx_z63_port_state();
    if (port)
        (void)fx_z63_pixel_shift_cycle_size(port);
    return 1u;
}

static uint32_t open_frames(void *context)
{
    (void)context;
    FxZ63PortState *port = fx_z63_port_state();
    if (port && !port->pixel_shift.scanned)
        (void)fx_z63_pixel_shift_scan(port);
    return 1u;
}

static uint32_t rescan_frames(void *context)
{
    (void)context;
    FxZ63PortState *port = fx_z63_port_state();
    if (port)
        (void)fx_z63_pixel_shift_scan(port);
    return 1u;
}

static uint32_t run_merge(void *context)
{
    (void)context;
    FxZ63PortState *port = fx_z63_port_state();
    if (port)
        (void)fx_z63_pixel_shift_run_selected(port);
    return 1u;
}

/* The built-in merge engine: start (or, while one runs, cancel) a job. */
static uint32_t psm_newest(void *context)
{
    (void)context;
    fx_z63_psmerge_press(0u, 1500u);
    return 1u;
}

static uint32_t psm_all(void *context)
{
    (void)context;
    fx_z63_psmerge_press(1u, 1500u);
    return 1u;
}

#define PIXEL_TOGGLE(n) \
    static uint32_t toggle_frame_##n(void *context) { \
        (void)context; \
        FxZ63PortState *port = fx_z63_port_state(); \
        if (port) (void)fx_z63_pixel_shift_toggle(port, n##u); \
        return 1u; \
    }
PIXEL_TOGGLE(0) PIXEL_TOGGLE(1) PIXEL_TOGGLE(2) PIXEL_TOGGLE(3)
PIXEL_TOGGLE(4) PIXEL_TOGGLE(5) PIXEL_TOGGLE(6) PIXEL_TOGGLE(7)
PIXEL_TOGGLE(8) PIXEL_TOGGLE(9) PIXEL_TOGGLE(10) PIXEL_TOGGLE(11)
PIXEL_TOGGLE(12) PIXEL_TOGGLE(13) PIXEL_TOGGLE(14) PIXEL_TOGGLE(15)
PIXEL_TOGGLE(16) PIXEL_TOGGLE(17) PIXEL_TOGGLE(18) PIXEL_TOGGLE(19)
PIXEL_TOGGLE(20) PIXEL_TOGGLE(21) PIXEL_TOGGLE(22) PIXEL_TOGGLE(23)
PIXEL_TOGGLE(24) PIXEL_TOGGLE(25) PIXEL_TOGGLE(26) PIXEL_TOGGLE(27)
PIXEL_TOGGLE(28) PIXEL_TOGGLE(29) PIXEL_TOGGLE(30) PIXEL_TOGGLE(31)
#undef PIXEL_TOGGLE

static const uintptr_t k_toggle[FX_Z63_PIXEL_MAX_FRAMES] = {
    (uintptr_t)toggle_frame_0, (uintptr_t)toggle_frame_1,
    (uintptr_t)toggle_frame_2, (uintptr_t)toggle_frame_3,
    (uintptr_t)toggle_frame_4, (uintptr_t)toggle_frame_5,
    (uintptr_t)toggle_frame_6, (uintptr_t)toggle_frame_7,
    (uintptr_t)toggle_frame_8, (uintptr_t)toggle_frame_9,
    (uintptr_t)toggle_frame_10, (uintptr_t)toggle_frame_11,
    (uintptr_t)toggle_frame_12, (uintptr_t)toggle_frame_13,
    (uintptr_t)toggle_frame_14, (uintptr_t)toggle_frame_15,
    (uintptr_t)toggle_frame_16, (uintptr_t)toggle_frame_17,
    (uintptr_t)toggle_frame_18, (uintptr_t)toggle_frame_19,
    (uintptr_t)toggle_frame_20, (uintptr_t)toggle_frame_21,
    (uintptr_t)toggle_frame_22, (uintptr_t)toggle_frame_23,
    (uintptr_t)toggle_frame_24, (uintptr_t)toggle_frame_25,
    (uintptr_t)toggle_frame_26, (uintptr_t)toggle_frame_27,
    (uintptr_t)toggle_frame_28, (uintptr_t)toggle_frame_29,
    (uintptr_t)toggle_frame_30, (uintptr_t)toggle_frame_31
};

static int find_terminal(const FxNativeEvent *events, uint32_t *out_count)
{
    if (!events || !out_count)
        return 0;
    for (uint32_t i = 0u; i < FX_NATIVE_EVENTS; ++i) {
        if (((uint32_t)events[i].event & 0xffffu) == PIXEL_EVENT_TERMINAL) {
            *out_count = i + 1u;
            return 1;
        }
    }
    return 0;
}

static int select_event(uint32_t event)
{
    return event == PIXEL_EVENT_SELECT_OK || event == PIXEL_EVENT_SELECT_ALT ||
           event == PIXEL_EVENT_SELECT_RIGHT || event == PIXEL_EVENT_SELECT_MENU;
}

FxResult fx_z63_pixel_retouch_append(FxNativeRow rows[12u], uintptr_t events[12u],
                                     FxNativeEvent handler[FX_NATIVE_EVENTS],
                                     const FxNativeRow *stock_rows,
                                     const uintptr_t *stock_events,
                                     const FxNativeEvent *handler_source,
                                     uint32_t stock_count)
{
    if (!rows || !events || !handler || !stock_rows || !stock_events ||
        !handler_source || stock_count != PIXEL_RETOUCH_STOCK_ROWS)
        return FX_ARGUMENT;
    uint32_t count = 0u;
    if (!find_terminal(handler_source, &count))
        return FX_INTEGRITY;
    memcpy(handler, handler_source, (size_t)count * sizeof(*handler));
    uint32_t hits = 0u;
    for (uint32_t i = 0u; i + 1u < count; ++i) {
        if (select_event((uint32_t)handler[i].event & 0xffffu)) {
            handler[i].callback = (uintptr_t)open_pixel;
            handler[i].condition = 0u;
            handler[i].next = FX_Z63_PIXEL_PAGE;
            ++hits;
        }
    }
    if (hits != 4u)
        return FX_INTEGRITY;
    memcpy(rows, stock_rows, (size_t)stock_count * sizeof(*rows));
    memcpy(events, stock_events, (size_t)stock_count * sizeof(*events));
    rows[stock_count] = stock_rows[0];
    rows[stock_count].word[0] = FX_Z63_PIXEL_TEXT_ROW;
    rows[stock_count].word[2] = 65535u;
    rows[stock_count].word[4] = (rows[stock_count].word[4] & ~UINT32_C(0x221d)) | UINT32_C(0x40);
    rows[stock_count].word[5] = 0xffffu;
    rows[stock_count].word[6] = FX_Z63_PIXEL_ROW_ID;
    events[stock_count] = (uintptr_t)handler;
    return FX_OK;
}

static int copy_navigation(FxNativeEvent out[FX_NATIVE_EVENTS],
                           const FxNativeEvent *source)
{
    uint32_t count = 0u;
    if (!find_terminal(source, &count))
        return 0;
    memcpy(out, source, (size_t)count * sizeof(*out));
    return 1;
}

static int build_retouch(FxZ63PixelShiftMenu *menu,
                         const FxNativePage *stock)
{
    if (!menu || !stock)
        return 0;
#if defined(__aarch64__)
    if ((uint64_t)(uintptr_t)stock != UINT64_C(0xa02916170) ||
        stock->descriptor != UINT64_C(0xa028c65e0) ||
        stock->callbacks != UINT64_C(0xa028fae00))
        return 0;
#endif
    const FxNativeDescriptor *descriptor =
        (const FxNativeDescriptor *)(uintptr_t)stock->descriptor;
#if defined(__aarch64__)
    if ((uint64_t)(uintptr_t)descriptor != UINT64_C(0xa028c65e0) ||
        descriptor->header != UINT64_C(0x43c2f168) ||
        descriptor->rows != UINT64_C(0x43c2f1f0) ||
        descriptor->events != UINT64_C(0x43c2f3d8))
        return 0;
#endif
    if (!descriptor || descriptor->count != PIXEL_RETOUCH_STOCK_ROWS ||
        descriptor->flags != UINT32_C(0x1002) || !descriptor->rows ||
        !descriptor->events)
        return 0;
    const FxNativeRow *stock_rows = (const FxNativeRow *)(uintptr_t)descriptor->rows;
    const uintptr_t *stock_events = (const uintptr_t *)(uintptr_t)descriptor->events;
    if (!stock_rows || !stock_events[0])
        return 0;
    menu->retouch_page = *stock;
    menu->retouch_descriptor = *descriptor;
    menu->row_donor = stock_rows[0];
    if (!copy_navigation(menu->navigation,
                         (const FxNativeEvent *)(uintptr_t)stock_events[0]) ||
        fx_z63_pixel_retouch_append(menu->retouch_rows, menu->retouch_events,
                                    menu->retouch_handlers, stock_rows, stock_events,
                                    (const FxNativeEvent *)(uintptr_t)stock_events[0],
                                    PIXEL_RETOUCH_STOCK_ROWS) != FX_OK)
        return 0;
    menu->retouch_descriptor.rows = (uintptr_t)menu->retouch_rows;
    menu->retouch_descriptor.events = (uintptr_t)menu->retouch_events;
    menu->retouch_descriptor.count = (uint16_t)(PIXEL_RETOUCH_STOCK_ROWS + 1u);
    menu->retouch_page.descriptor = (uintptr_t)&menu->retouch_descriptor;
    return 1;
}

static int build_pages(FxZ63PixelShiftMenu *menu)
{
    const uintptr_t callbacks[5] = {
        (uintptr_t)handled, (uintptr_t)handled, (uintptr_t)0x403c32c8u,
        (uintptr_t)handled, (uintptr_t)handled
    };
    const FxNativeMenuProfile profile = {
        &menu->retouch_page, &menu->row_donor, menu->navigation,
        PIXEL_EVENT_TERMINAL, PIXEL_EVENT_BACK,
        { PIXEL_EVENT_SELECT_OK, PIXEL_EVENT_SELECT_ALT,
          PIXEL_EVENT_SELECT_RIGHT, PIXEL_EVENT_SELECT_MENU },
        PIXEL_STAY, PIXEL_BACK_HISTORY
    };
    const FxNativeEntry group_entries[] = {
        { FX_Z63_PIXEL_TEXT_PSM_NEWEST, FX_Z63_PIXEL_GROUP_ROW_BASE + 6u, 0u, 0u,
          (uintptr_t)psm_newest, FX_Z63_PIXEL_PAGE },
        { FX_Z63_PIXEL_TEXT_PSM_ALL, FX_Z63_PIXEL_GROUP_ROW_BASE + 7u, 0u, 0u,
          (uintptr_t)psm_all, FX_Z63_PIXEL_PAGE },
        { FX_Z63_PIXEL_TEXT_SIZE, FX_Z63_PIXEL_GROUP_ROW_BASE + 0u, 0u, 0u,
          (uintptr_t)cycle_size, FX_Z63_PIXEL_PAGE },
        { FX_Z63_PIXEL_TEXT_SELECT, FX_Z63_PIXEL_GROUP_ROW_BASE + 1u, 0u, 0u,
          (uintptr_t)open_frames, FX_Z63_PIXEL_FRAMES_PAGE },
        { FX_Z63_PIXEL_TEXT_RESCAN, FX_Z63_PIXEL_GROUP_ROW_BASE + 2u, 0u, 0u,
          (uintptr_t)rescan_frames, FX_Z63_PIXEL_PAGE },
        { FX_Z63_PIXEL_TEXT_MERGE, FX_Z63_PIXEL_GROUP_ROW_BASE + 3u, 0u, 0u,
          (uintptr_t)run_merge, FX_Z63_PIXEL_PAGE },
        { FX_Z63_PIXEL_TEXT_STATUS, FX_Z63_PIXEL_GROUP_ROW_BASE + 4u, 0u, 0u,
          (uintptr_t)handled, FX_Z63_PIXEL_PAGE },
        { FX_Z63_PIXEL_TEXT_BACK, FX_Z63_PIXEL_GROUP_ROW_BASE + 5u, 0u, 0u,
          (uintptr_t)handled, PIXEL_BACK_HISTORY },
    };
    FxNativeEntry frame_entries[FX_Z63_PIXEL_MAX_FRAMES + 1u];
    for (uint32_t i = 0u; i < FX_Z63_PIXEL_MAX_FRAMES; ++i) {
        frame_entries[i].text = FX_Z63_PIXEL_TEXT_FRAME_BASE + i;
        frame_entries[i].row = FX_Z63_PIXEL_FRAME_ROW_BASE + i;
        frame_entries[i].submenu = 0u;
        frame_entries[i].value = 0u;
        frame_entries[i].action = k_toggle[i];
        frame_entries[i].next = FX_Z63_PIXEL_FRAMES_PAGE;
    }
    frame_entries[FX_Z63_PIXEL_MAX_FRAMES].text = FX_Z63_PIXEL_TEXT_BACK;
    frame_entries[FX_Z63_PIXEL_MAX_FRAMES].row = FX_Z63_PIXEL_FRAME_ROW_BASE + 32u;
    frame_entries[FX_Z63_PIXEL_MAX_FRAMES].submenu = 0u;
    frame_entries[FX_Z63_PIXEL_MAX_FRAMES].value = 0u;
    frame_entries[FX_Z63_PIXEL_MAX_FRAMES].action = (uintptr_t)handled;
    frame_entries[FX_Z63_PIXEL_MAX_FRAMES].next = PIXEL_BACK_HISTORY;
    /* Without the built-in engine (psmerge.wlm on the card) the page keeps its own rows only. */
    uint32_t skip = fx_z63_psmerge_available() ? 0u : 2u;
    if (fx_native_menu_build(&menu->group, &profile, FX_Z63_PIXEL_PAGE,
                             FX_Z63_PIXEL_TEXT_TITLE,
                             group_entries + skip,
                             (uint32_t)(sizeof(group_entries) / sizeof(group_entries[0])) - skip,
                             callbacks) != FX_OK ||
        fx_native_menu_build(&menu->frames, &profile, FX_Z63_PIXEL_FRAMES_PAGE,
                             FX_Z63_PIXEL_TEXT_TITLE, frame_entries,
                             (uint32_t)(sizeof(frame_entries) / sizeof(frame_entries[0])),
                             callbacks) != FX_OK)
        return 0;
    return 1;
}

FxNativePage *fx_z63_pixel_menu_page(FxZ63PixelShiftMenu **slot,
                                     FxZ63PortState *owner,
                                     uint32_t page_id)
{
    if (!slot || !owner || !fx_z63_pixel_shift_allowed(owner) ||
        (page_id != FX_Z63_PIXEL_RETOUCH_PAGE && page_id != FX_Z63_PIXEL_PAGE &&
         page_id != FX_Z63_PIXEL_FRAMES_PAGE))
        return 0;
    if (!*slot) {
        FxZ63PixelShiftMenu *allocated =
            (FxZ63PixelShiftMenu *)fx_card_boot_allocate(0, (uint32_t)sizeof(**slot));
        if (!allocated)
            return 0;
        memset(allocated, 0, sizeof(*allocated));
        *slot = allocated;
    }
    FxZ63PixelShiftMenu *menu = *slot;
    if (!menu->built) {
        FxNativePage *stock = fx_z63_page_original(2u, FX_Z63_PIXEL_RETOUCH_PAGE);
        if (!build_retouch(menu, stock) || !build_pages(menu)) {
            memset(menu, 0, sizeof(*menu));
            return 0;
        }
        menu->built = 1u;
    }
    if (page_id == FX_Z63_PIXEL_RETOUCH_PAGE)
        return &menu->retouch_page;
    if (page_id == FX_Z63_PIXEL_PAGE)
        return &menu->group.page;
    return &menu->frames.page;
}
