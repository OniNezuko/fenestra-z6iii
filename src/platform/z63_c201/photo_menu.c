#include "photo_menu.h"
#include "fenestra_memory.h"
#include "photo_tools.h"
#include "port.h"

extern uint32_t fx_z63_photo_ui_find(FxNativePage *, uint32_t);
extern uint32_t fx_z63_photo_ui_select(FxNativePage *, uint32_t, uint32_t);
extern uint32_t fx_z63_photo_ui_state(void);
extern uint32_t fx_z63_photo_ui_item(FxNativePage *, uint32_t);
extern uint32_t fx_z63_photo_ui_focus(FxNativePage *, uint32_t, uint32_t);
extern uint32_t fx_z63_photo_ui_stock_enter(FxNativePage *);

static int commit_event(uint32_t event) {
    return event == 0x2b3u || event == 0x2b8u || event == 0x2dbu;
}

static void clone_handlers(FxNativeEvent out[FX_Z63_PHOTO_HANDLER_EVENTS],
                           const FxNativeEvent original[FX_Z63_PHOTO_HANDLER_EVENTS],
                           uintptr_t action, uint64_t next, int set_next) {
    for (uint32_t i = 0u; i < FX_Z63_PHOTO_HANDLER_EVENTS; ++i) {
        out[i] = original[i];
        if (commit_event((uint32_t)original[i].event)) {
            out[i].callback = action;
            out[i].condition = 0u;
            if (set_next) out[i].next = next;
        }
    }
}

uint64_t fx_z63_photo_area_item(uint32_t setting) {
    switch (setting) {
    case FX_Z63_PHOTO_AREA_DX: return 0x2a28u;
    case FX_Z63_PHOTO_AREA_43: return FX_Z63_PHOTO_AREA_43_ROW_ID;
    case FX_Z63_PHOTO_AREA_239: return FX_Z63_PHOTO_AREA_239_ROW_ID;
    case FX_Z63_PHOTO_AREA_169: return 0x2ccfu;
    case FX_Z63_PHOTO_AREA_6524: return FX_Z63_PHOTO_AREA_6524_ROW_ID;
    case FX_Z63_PHOTO_AREA_11: return 0x2c5au;
    case FX_Z63_PHOTO_AREA_FX:
    default: return 0x2c5bu;
    }
}

static uint32_t area_choice(uint32_t area) {
    FxZ63PortState *port = fx_z63_port_state();
    return fx_z63_photo_tools_select_area(port, area) == FX_OK ? 1u : 0u;
}

static uint32_t photo_select_fx(void *context) {
    (void)context;
    return area_choice(FX_Z63_PHOTO_AREA_FX);
}

static uint32_t photo_select_dx(void *context) {
    (void)context;
    return area_choice(FX_Z63_PHOTO_AREA_DX);
}

static uint32_t photo_select_43(void *context) {
    (void)context;
    return area_choice(FX_Z63_PHOTO_AREA_43);
}

static uint32_t photo_select_239(void *context) {
    (void)context;
    return area_choice(FX_Z63_PHOTO_AREA_239);
}

static uint32_t photo_select_169(void *context) {
    (void)context;
    return area_choice(FX_Z63_PHOTO_AREA_169);
}

static uint32_t photo_select_6524(void *context) {
    (void)context;
    return area_choice(FX_Z63_PHOTO_AREA_6524);
}

static uint32_t photo_select_11(void *context) {
    (void)context;
    return area_choice(FX_Z63_PHOTO_AREA_11);
}

uint32_t fx_z63_photo_sdr_open(void *context) {
    (void)context;
    FxZ63PortState *port = fx_z63_port_state();
    return fx_z63_photo_tools_menu_allowed(port) ? 1u : 0u;
}

static uint32_t photo_sdr_choice(int heif) {
    FxZ63PortState *port = fx_z63_port_state();
    return fx_z63_photo_tools_select_sdr(port, heif) == FX_OK ? 1u : 0u;
}

uint32_t fx_z63_photo_select_jpeg(void *context) {
    (void)context;
    return photo_sdr_choice(0);
}

uint32_t fx_z63_photo_select_heif(void *context) {
    (void)context;
    return photo_sdr_choice(1);
}

uint32_t fx_z63_photo_area_enter(void *handle) {
    FxNativePage *page = (FxNativePage *)handle;
    if (!page) return 0u;
    FxZ63PortState *port = fx_z63_port_state();
    uint32_t area = FX_Z63_PHOTO_AREA_FX;
    if (!port || !fx_z63_photo_tools_menu_allowed(port) ||
        !fx_z63_photo_tools_sync_area(port, &area))
        return fx_z63_photo_ui_stock_enter(page);
    if (area == FX_Z63_PHOTO_AREA_FX || area == FX_Z63_PHOTO_AREA_DX ||
        area == FX_Z63_PHOTO_AREA_169 || area == FX_Z63_PHOTO_AREA_11)
        return fx_z63_photo_ui_stock_enter(page);
    uint32_t item = (uint32_t)fx_z63_photo_area_item(area);
    uint32_t row = fx_z63_photo_ui_find(page, FX_Z63_PHOTO_AREA_43_ROW_ID);
    (void)fx_z63_photo_ui_select(page, row, 1u);
    if (fx_z63_photo_ui_state() != 1u)
        (void)fx_z63_photo_ui_item(page, item);
    return fx_z63_photo_ui_focus(page, item, 1u);
}

FxResult fx_z63_photo_image_area_layout(
    FxZ63PhotoImageAreaMenu *out, const FxNativePage *stock_page,
    const FxNativeDescriptor *stock_desc, const FxNativeRow *stock_rows,
    const uintptr_t *stock_events, const FxNativeEvent *stock_alert_handlers,
    const uintptr_t *stock_callbacks, uint32_t raw_text, uint32_t raw_row) {
    (void)stock_callbacks;
    (void)raw_text;
    (void)raw_row;
    if (!out || !stock_page || !stock_desc || !stock_rows || !stock_events ||
        !stock_alert_handlers)
        return FX_ARGUMENT;
    if (stock_page->identity != UINT32_C(0x002b0002) ||
        stock_page->descriptor != (uintptr_t)stock_desc ||
        stock_desc->flags != UINT32_C(0x80001000) ||
        stock_desc->count != 2u || !stock_events[0] || !stock_events[1] ||
        stock_rows[0].word[6] != 0x2a27u || stock_rows[1].word[0] != 1785u ||
        stock_rows[1].word[6] != 0x2d89u)
        return FX_INTEGRITY;
    out->page = *stock_page;
    out->descriptor = *stock_desc;
    out->rows[0] = stock_rows[0];
    out->rows[1] = stock_rows[1];
    out->events[0] = stock_events[0];
    out->events[1] = stock_events[1];
    /* RAW uncropped has no native writer yet; keep the stock two-row page. */
    out->descriptor.rows = (uintptr_t)out->rows;
    out->descriptor.events = (uintptr_t)out->events;
    out->descriptor.count = 2u;
    out->page.descriptor = (uintptr_t)&out->descriptor;
    return FX_OK;
}

FxResult fx_z63_photo_area_layout(
    FxZ63PhotoAreaMenu *out, const FxNativePage *stock_page,
    const FxNativeDescriptor *stock_desc, const FxNativeRow *stock_rows,
    const uintptr_t *stock_events, const FxNativeEvent *stock_handlers,
    const uintptr_t *stock_callbacks, uint32_t text_43, uint32_t text_239,
    uint32_t text_xpan) {
    if (!out || !stock_page || !stock_desc || !stock_rows || !stock_events ||
        !stock_handlers || !stock_callbacks || !text_43 || !text_239 || !text_xpan)
        return FX_ARGUMENT;
    static const uint32_t items[5] = {0x2c5bu, 0x2a28u, 0x2c59u, 0x2c5au, 0x2ccfu};
    if (stock_page->identity != UINT32_C(0x002c0002) ||
        stock_page->descriptor != (uintptr_t)stock_desc ||
        stock_desc->flags != UINT32_C(0x80001008) ||
        stock_desc->count != 5u || stock_rows[2].word[0] != 1096u ||
        stock_rows[2].word[4] != UINT32_C(0x101000) || !stock_callbacks[2])
        return FX_INTEGRITY;
    for (uint32_t i = 0u; i < 5u; ++i)
        if (stock_rows[i].word[6] != items[i] || !stock_events[i])
            return FX_INTEGRITY;
    out->page = *stock_page;
    out->descriptor = *stock_desc;
    memcpy(out->callbacks, stock_callbacks, sizeof(out->callbacks));
    out->callbacks[0] = (uintptr_t)fx_z63_photo_area_enter;
    out->page.callbacks = (uintptr_t)out->callbacks;
    const uintptr_t actions[5] = {
        (uintptr_t)photo_select_fx, (uintptr_t)photo_select_dx,
        (uintptr_t)photo_select_43, (uintptr_t)photo_select_11,
        (uintptr_t)photo_select_169,
    };
    for (uint32_t i = 0u; i < 5u; ++i) {
        out->rows[i] = stock_rows[i];
        clone_handlers(out->handlers[i], stock_handlers + i * FX_Z63_PHOTO_HANDLER_EVENTS,
                       actions[i], 0u, 0);
        out->events[i] = (uintptr_t)out->handlers[i];
    }
    out->rows[2].word[0] = text_43;
    out->rows[2].word[4] = UINT32_C(0x101001);
    out->rows[2].word[5] = 0xffffu;
    out->rows[2].word[6] = FX_Z63_PHOTO_AREA_43_ROW_ID;
    const uint32_t extra_text[2] = {text_239, text_xpan};
    const uint32_t extra_row[2] = {FX_Z63_PHOTO_AREA_239_ROW_ID, FX_Z63_PHOTO_AREA_6524_ROW_ID};
    const uintptr_t extra_action[2] = {(uintptr_t)photo_select_239, (uintptr_t)photo_select_6524};
    for (uint32_t k = 0u; k < 2u; ++k) {
        uint32_t i = 5u + k;
        out->rows[i] = stock_rows[4];
        out->rows[i].word[0] = extra_text[k];
        out->rows[i].word[2] = 0xffffu;
        out->rows[i].word[4] = UINT32_C(0x101001);
        out->rows[i].word[5] = 0xffffu;
        out->rows[i].word[6] = extra_row[k];
        clone_handlers(out->handlers[i], stock_handlers + 4u * FX_Z63_PHOTO_HANDLER_EVENTS,
                       extra_action[k], 0u, 0);
        out->events[i] = (uintptr_t)out->handlers[i];
    }
    out->descriptor.rows = (uintptr_t)out->rows;
    out->descriptor.events = (uintptr_t)out->events;
    out->descriptor.count = 7u;
    out->page.descriptor = (uintptr_t)&out->descriptor;
    return FX_OK;
}

FxResult fx_z63_photo_tone_layout(
    FxZ63PhotoToneMenu *out, const FxNativePage *stock_page,
    const FxNativeDescriptor *stock_desc, const FxNativeRow *stock_rows,
    const uintptr_t *stock_events, const FxNativeEvent *stock_sdr_handlers,
    uint32_t sdr_text, uint32_t sdr_page) {
    (void)stock_sdr_handlers;
    (void)sdr_text;
    (void)sdr_page;
    if (!out || !stock_page || !stock_desc || !stock_rows || !stock_events ||
        !stock_sdr_handlers)
        return FX_ARGUMENT;
    if (stock_page->identity != UINT32_C(0x002d0002) ||
        stock_page->descriptor != (uintptr_t)stock_desc ||
        stock_desc->flags != UINT32_C(0x80001008) ||
        stock_desc->count != 2u || stock_rows[0].word[6] != 0x2e18u ||
        stock_rows[1].word[6] != 0x2e19u || !stock_events[0] || !stock_events[1])
        return FX_INTEGRITY;
    out->page = *stock_page;
    out->descriptor = *stock_desc;
    out->rows[0] = stock_rows[0];
    out->rows[1] = stock_rows[1];
    /* SDR HEIF has no encoder/file-route write; keep the stock tone page. */
    out->events[0] = stock_events[0];
    out->events[1] = stock_events[1];
    out->descriptor.rows = (uintptr_t)out->rows;
    out->descriptor.events = (uintptr_t)out->events;
    out->descriptor.count = 2u;
    out->page.descriptor = (uintptr_t)&out->descriptor;
    return FX_OK;
}
