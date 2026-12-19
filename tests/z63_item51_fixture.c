#define FX_Z63_DESQ_HOST 1
#include "../src/platform/z63_c201/port.h"
#include "../src/platform/z63_c201/desqueeze.h"
#include "../src/platform/z63_c201/menu_layout.h"
#include <assert.h>
#include <stdint.h>
#include <string.h>

typedef struct {
    uint64_t address;
    uint32_t bytes, flags;
    uint8_t digest[32];
} TestPreimage;

static uint8_t preimage_sample[4] = {1u, 2u, 3u, 4u};
static uint8_t raw_preimage_sample[4] = {5u, 6u, 7u, 8u};
static uint8_t wav_preimage_sample[4] = {9u, 10u, 11u, 12u};
TestPreimage fx_z63_item51_preimages[3] = {
    {(uint64_t)(uintptr_t)preimage_sample, 4u, 0u,
     {159u, 100u, 167u, 71u, 225u, 185u, 127u, 19u, 31u, 171u, 182u, 180u, 71u, 41u, 108u, 155u,
      111u, 2u, 1u, 231u, 159u, 179u, 197u, 53u, 110u, 108u, 119u, 232u, 155u, 106u, 128u, 106u}},
    {UINT64_C(0x45501514), 0x24u, 3u, {0}},
    {0u, 0u, 0u, {0}},
};
TestPreimage fx_z63_raw_precapture_preimages[2] = {
    {(uint64_t)(uintptr_t)raw_preimage_sample, 4u, 0u,
     {85u, 229u, 80u, 159u, 128u, 82u, 153u, 130u, 148u, 38u, 110u, 229u, 181u, 12u, 181u, 146u,
      147u, 129u, 145u, 251u, 93u, 103u, 247u, 60u, 172u, 46u, 96u, 176u, 39u, 107u, 27u, 221u}},
    {0u, 0u, 0u, {0}},
};
TestPreimage fx_z63_wav_shutter_preimages[2] = {
    {(uint64_t)(uintptr_t)wav_preimage_sample, 4u, 0u,
     {225u, 232u, 83u, 104u, 74u, 32u, 111u, 22u, 46u, 232u, 0u, 165u, 75u, 105u, 92u, 156u,
      193u, 168u, 209u, 213u, 84u, 164u, 127u, 203u, 19u, 254u, 81u, 34u, 156u, 23u, 119u, 63u}},
    {0u, 0u, 0u, {0}},
};
TestPreimage fx_z63_c6_preimages[2] = {
    {UINT64_C(0x4061dc30), 0x70u, 3u, {0}},
    {0u, 0u, 0u, {0}},
};
TestPreimage fx_z63_c24_preimages[2] = {
    {UINT64_C(0x45303170), 0x58u, 3u, {0}},
    {0u, 0u, 0u, {0}},
};

int fx_z63_test_preimage_mapped(uint64_t address, uint32_t bytes) {
    return bytes == 4u &&
        (address == (uint64_t)(uintptr_t)preimage_sample ||
         address == (uint64_t)(uintptr_t)raw_preimage_sample ||
         address == (uint64_t)(uintptr_t)wav_preimage_sample);
}

static FxZ63PortState host_port;
static FxZ63RecordSession host_record;
uint32_t fx_test_z63_movie_state;
static int af_calls, touch_calls, lit_calls;
static uintptr_t got_af_centre, got_af_size;
static uint16_t got_af_y, got_af_h, got_touch_y;
static uint64_t got_window_a4, got_touch_a4, got_lit_a4;

FxZ63PortState *fx_z63_port_state(void) { return &host_port; }
FxZ63RecordSession *fx_z63_record_session_state(void) { return &host_record; }
FxResult fx_card_port_preimage_check(void);
void *fx_memset(void *dst, int value, size_t bytes) { return memset(dst, value, bytes); }
void *fx_memcpy(void *dst, const void *src, size_t bytes) { return memcpy(dst, src, bytes); }
void *fx_memmove(void *dst, const void *src, size_t bytes) { return memmove(dst, src, bytes); }
int fx_memcmp(const void *left, const void *right, size_t bytes) {
    return memcmp(left, right, bytes);
}
int16_t fx_z63_desq_host_inset(uint32_t output) {
    return output == 0u ? 2 : output == 1u ? 4 : 6;
}

void *fx_z63_desq_stock_window(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3,
                               uint64_t a4, uint64_t a5, uint64_t a6, uint64_t a7) {
    (void)a0; (void)a1; (void)a2; (void)a3; (void)a5; (void)a6; (void)a7;
    got_window_a4 = a4;
    return (void *)(uintptr_t)1u;
}

void *fx_z63_desq_stock_af(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3,
                           uint64_t a4, uint64_t a5, uint64_t a6, uint64_t a7) {
    (void)a0; (void)a3; (void)a4; (void)a5; (void)a6; (void)a7;
    ++af_calls;
    got_af_centre = (uintptr_t)a1;
    got_af_size = (uintptr_t)a2;
    const volatile uint16_t *c = (const volatile uint16_t *)got_af_centre;
    const volatile uint16_t *s = (const volatile uint16_t *)got_af_size;
    got_af_y = c[1];
    got_af_h = s[1];
    return (void *)(uintptr_t)1u;
}

void *fx_z63_desq_stock_touch(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3,
                              uint64_t a4, uint64_t a5, uint64_t a6, uint64_t a7) {
    (void)a1; (void)a2; (void)a3; (void)a5; (void)a6; (void)a7;
    ++touch_calls;
    got_touch_a4 = a4;
    if (a0) got_touch_y = ((const volatile uint16_t *)(uintptr_t)a0)[1];
    return (void *)(uintptr_t)1u;
}

void *fx_z63_desq_stock_lit(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3,
                            uint64_t a4, uint64_t a5, uint64_t a6, uint64_t a7) {
    (void)a0; (void)a2; (void)a4; (void)a5; (void)a6; (void)a7;
    ++lit_calls;
    got_lit_a4 = a4;
    *(uint32_t *)(uintptr_t)a1 = 0u;
    volatile int16_t *rects = (volatile int16_t *)(uintptr_t)a3;
    rects[0] = 100; rects[1] = 100; rects[2] = 200; rects[3] = 200;
    rects[4] = 300; rects[5] = 200; rects[6] = 400; rects[7] = 300;
    return (void *)(uintptr_t)1u;
}

void *fx_z63_desq_stock_memcmp(void *a0, const void *a1, uint64_t a2) {
    (void)a0; (void)a1; (void)a2;
    return 0;
}

static uint32_t dummy_action(void *context) {
    (void)context;
    return 1u;
}

static void reset_desq_window(FxZ63DesqRect *rect) {
    rect->x0 = 0u; rect->y0 = 54u; rect->x1 = 1024u; rect->y1 = 630u;
}

static void test_desqueeze(void) {
    FxZ63PortState *p = &host_port;
    memset(p, 0, sizeof(*p));
    memset(&host_record, 0, sizeof(host_record));
    fx_test_z63_movie_state = 0u;
    fx_z63_item51_init(&p->item51);
    atomic_store_explicit(&p->item51.master, FX_Z63_MASTER_ON, memory_order_release);
    assert(fx_z63_item51_select_desqueeze(p, FX_Z63_DESQ_200) == 1);

    FxZ63DesqRect rect;
    reset_desq_window(&rect);
    assert(fx_z63_desq_window(0u, 1u, 0u, (uint64_t)(uintptr_t)&rect, 0x44u,
                              0u, 0u, 0u) == (void *)(uintptr_t)1u);
    assert(got_window_a4 == 0x44u);
    assert(rect.y0 == 198u && rect.y1 == 486u);
    assert(fx_z63_desq_mask_bits(0u) == 5u);
    assert(fx_z63_desq_mask_bits(0u) == 0u);

    uint16_t centre[4] = {500u, 342u, 0u, 0u};
    uint16_t size[4] = {100u, 100u, 0u, 0u};
    af_calls = 0;
    assert(fx_z63_desq_af((uint64_t)(uintptr_t)&rect, (uint64_t)(uintptr_t)centre,
                          (uint64_t)(uintptr_t)size, 0u, 0u, 0u, 0u, 0u) ==
           (void *)(uintptr_t)1u);
    assert(af_calls == 1 && got_af_centre != (uintptr_t)centre);
    assert(got_af_y == 342u && got_af_h == 200u);
    assert(centre[1] == 342u && size[1] == 100u);

    uint16_t point[2] = {500u, 342u};
    touch_calls = 0;
    assert(fx_z63_desq_touch((uint64_t)(uintptr_t)point, 0u, 0u, 0u,
                             0x55u, 0u, 0u, 0u) == (void *)(uintptr_t)1u);
    assert(touch_calls == 1);
    assert(got_touch_y == 342u && got_touch_a4 == 0x55u);
    assert(point[0] == 500u && point[1] == 342u);

    int16_t points[8];
    memset(points, 0, sizeof(points));
    uint32_t record = 0u;
    lit_calls = 0;
    assert(fx_z63_desq_lit(1u, (uint64_t)(uintptr_t)&record, 2u,
                           (uint64_t)(uintptr_t)points, 0x66u, 0u, 0u, 0u) ==
           (void *)(uintptr_t)1u);
    assert(lit_calls == 1 && got_lit_a4 == 0x66u);
    assert(points[1] == 51 && points[3] == 100);
    assert(points[5] == 101 && points[7] == 150);

    FxZ63DesqRect photo = {0u, 0u, 1024u, 682u};
    reset_desq_window(&rect);
    assert(fx_z63_desq_window(0u, 0u, 0u, (uint64_t)(uintptr_t)&photo, 0u,
                              0u, 0u, 0u) == (void *)(uintptr_t)1u);
    assert(photo.y0 == 0u && photo.y1 == 682u);
    assert(atomic_load_explicit(&p->item51.window_rows, memory_order_acquire) == 0u);

    reset_desq_window(&rect);
    assert(fx_z63_desq_window(0u, 1u, 0u, (uint64_t)(uintptr_t)&rect, 0u,
                              0u, 0u, 0u) == (void *)(uintptr_t)1u);
    assert(rect.y0 == 198u && rect.y1 == 486u);
    atomic_store_explicit(&p->item51.master, FX_Z63_MASTER_OFF, memory_order_release);
    reset_desq_window(&rect);
    assert(fx_z63_desq_window(0u, 1u, 0u, (uint64_t)(uintptr_t)&rect, 0u,
                              0u, 0u, 0u) == (void *)(uintptr_t)1u);
    assert(rect.y0 == 54u && rect.y1 == 630u);
    assert(fx_z63_desq_mask_bits(0u) == 5u);
    assert(fx_z63_desq_mask_bits(0u) == 0u);
    af_calls = 0;
    got_af_centre = got_af_size = 0u;
    assert(fx_z63_desq_af((uint64_t)(uintptr_t)&rect, (uint64_t)(uintptr_t)centre,
                          (uint64_t)(uintptr_t)size, 0u, 0u, 0u, 0u, 0u) ==
           (void *)(uintptr_t)1u);
    assert(af_calls == 1 && got_af_centre == (uintptr_t)centre &&
           got_af_size == (uintptr_t)size);
    assert(fx_z63_desq_touch((uint64_t)(uintptr_t)point, 0u, 0u, 0u,
                             0u, 0u, 0u, 0u) == (void *)(uintptr_t)1u);

    assert(fx_z63_item51_toggle_master(p) == 1);
    assert(fx_z63_item51_master(&p->item51) == 1);
    assert(fx_z63_desq_mask_bits(0u) == 5u);
    reset_desq_window(&rect);
    assert(fx_z63_desq_window(0u, 1u, 0u, (uint64_t)(uintptr_t)&rect, 0u,
                              0u, 0u, 0u) == (void *)(uintptr_t)1u);
    assert(rect.y0 == 198u && rect.y1 == 486u);

    atomic_store_explicit(&host_record.phase, FX_Z63_RECORD_ACTIVE, memory_order_release);
    assert(fx_z63_item51_toggle_master(p) == 0);
    assert(fx_z63_item51_select_desqueeze(p, FX_Z63_DESQ_125) == 0);
    assert(fx_z63_item51_select_h265(p, Z63_H265_TIER_60) == 0);
    assert(fx_z63_item51_select_nraw(p, FX_Z63_NRAW_BASIC) == 0);
    atomic_store_explicit(&host_record.phase, FX_Z63_RECORD_IDLE, memory_order_release);
}

static void test_feature_state(void) {
    FxZ63PortState *p = &host_port;
    memset(p, 0, sizeof(*p));
    memset(&host_record, 0, sizeof(host_record));
    fx_test_z63_movie_state = 0u;
    fx_z63_item51_init(&p->item51);
    atomic_store_explicit(&p->item51.master, FX_Z63_MASTER_ON, memory_order_release);
    uint32_t value = 0u;
    assert(fx_z63_item51_select_nlog_nr(p, FX_Z63_NLOG_NR_NORMAL) == 0);
    assert(fx_z63_item51_select_log_type(p, FX_Z63_LOG_SLOG3) == 0);
    assert(fx_z63_item51_select_view_assist(p, FX_Z63_VIEW_ASSIST_ON) == 0);
    atomic_store_explicit(&p->item51.allowed, FX_Z63_ITEM51_ALLOW_LOG_ALL,
                          memory_order_release);
    assert(fx_z63_item51_select_nlog_nr(p, FX_Z63_NLOG_NR_NORMAL) == 1);
    assert(fx_z63_item51_nlog_nr(p, &value) == 1 && value == FX_Z63_NLOG_NR_NORMAL);
    assert(fx_z63_item51_select_log_type(p, FX_Z63_LOG_LOG3G10) == 1);
    assert(fx_z63_item51_log_type(p, &value) == 1 && value == FX_Z63_LOG_LOG3G10);
    assert(fx_z63_item51_select_view_assist(p, FX_Z63_VIEW_ASSIST_ON) == 1);
    assert(fx_z63_item51_view_assist(p, &value) == 1 && value == FX_Z63_VIEW_ASSIST_ON);
    assert(fx_z63_item51_select_nlog_nr(p, FX_Z63_NLOG_NR_COUNT) == 0);
    assert(fx_z63_item51_select_log_type(p, FX_Z63_LOG_COUNT) == 0);
    assert(fx_z63_item51_select_view_assist(p, FX_Z63_VIEW_ASSIST_COUNT) == 0);
    atomic_store_explicit(&p->item51.allowed,
                          FX_Z63_ITEM51_ALLOW_LOG_ALL & ~FX_Z63_ITEM51_ALLOW_LOG_TYPE,
                          memory_order_release);
    assert(fx_z63_item51_log_type(p, &value) == 0);
    assert(fx_z63_item51_select_log_type(p, FX_Z63_LOG_SLOG3) == 0);
    atomic_store_explicit(&p->item51.allowed, FX_Z63_ITEM51_ALLOW_LOG_ALL,
                          memory_order_release);
    atomic_store_explicit(&host_record.phase, FX_Z63_RECORD_ACTIVE, memory_order_release);
    assert(fx_z63_item51_select_nlog_nr(p, FX_Z63_NLOG_NR_HIGH) == 0);
    assert(fx_z63_item51_select_log_type(p, FX_Z63_LOG_SLOG3) == 0);
    assert(fx_z63_item51_select_view_assist(p, FX_Z63_VIEW_ASSIST_OFF) == 0);
    atomic_store_explicit(&host_record.phase, FX_Z63_RECORD_IDLE, memory_order_release);
    atomic_store_explicit(&p->item51.master, FX_Z63_MASTER_OFF, memory_order_release);
    assert(fx_z63_item51_nlog_nr(p, &value) == 0);
    assert(fx_z63_item51_log_type(p, &value) == 0);
    assert(fx_z63_item51_view_assist(p, &value) == 0);
}

static void test_layout(void) {
    FxNativeRow stock_rows[FX_Z63_VIDEO_STOCK_ROWS];
    uintptr_t stock_events[FX_Z63_VIDEO_STOCK_ROWS];
    FxNativeRow rows[FX_Z63_VIDEO_ROWS];
    uintptr_t events[FX_Z63_VIDEO_ROWS];
    FxNativeEvent handlers[FX_Z63_MENU_HANDLERS][FX_Z63_MENU_HANDLER_EVENTS];
    FxNativeEvent source[FX_Z63_MENU_HANDLER_EVENTS];
    FxNativeEvent iso_source[FX_Z63_MENU_HANDLER_EVENTS];
    memset(stock_rows, 0, sizeof(stock_rows));
    memset(stock_events, 0, sizeof(stock_events));
    memset(source, 0, sizeof(source));
    memset(iso_source, 0, sizeof(iso_source));
    stock_rows[9].word[4] = 0x10104du;
    stock_rows[9].word[6] = FX_Z63_VIDEO_NRAW_STOCK_ROW_ID;
    stock_rows[10].word[0] = 0x123u;
    stock_rows[19].word[6] = FX_Z63_VIDEO_ISO_STOCK_ROW_ID;
    source[0].event = 0x2b3u;
    source[FX_Z63_MENU_HANDLER_EVENTS - 2u].event = 0x3f2u;
    iso_source[0].event = 0x2b3u;
    iso_source[1].event = 0x2b8u;
    iso_source[2].event = 0x2ccu;
    iso_source[3].event = 0x2dbu;
    iso_source[FX_Z63_MENU_HANDLER_EVENTS - 1u].event = 0x3f2u;
    stock_events[9] = (uintptr_t)source;
    stock_events[19] = (uintptr_t)iso_source;
    stock_events[10] = 0xabcdu;
    FxZ63VideoLayout layout = {
        .nraw_row = 0x7f40u, .h265_row = 0x7f41u, .desq_row = 0x7f42u,
        .prores_row = 0x7f43u,
        .log_row = 0x7f44u, .orient_row = 0x7f45u,
        .nraw_text = 1000u, .h265_text = 1001u, .desq_text = 1002u,
        .prores_text = 1004u,
        .log_text = 1003u, .orient_text = 1005u,
        .terminal = 0x3f2u, .nraw_page = 0x7005u,
        .h265_page = 0x7004u, .desq_page = 0x7006u,
        .prores_page = 0x7007u,
        .log_page = 0x700au, .nlog_nr_page = 0x7009u, .orient_page = 0x700eu,
        .action = (uintptr_t)dummy_action,
        .include_log = 1, .enable_nlog_nr = 1,
    };
    uint32_t count = 0u;
    assert(fx_z63_video_layout(rows, events, handlers, stock_rows, stock_events,
                               FX_Z63_VIDEO_STOCK_ROWS, &layout, &count) == FX_OK);
    assert(count == FX_Z63_VIDEO_ROWS);
    assert(rows[9].word[0] == 1000u && rows[9].word[6] == 0x7f40u);
    assert(rows[10].word[0] == 1001u && rows[11].word[0] == 1002u &&
           rows[12].word[0] == 1004u && rows[12].word[6] == 0x7f43u &&
           rows[13].word[0] == 1003u && rows[13].word[6] == 0x7f44u &&
           rows[14].word[0] == 1005u && rows[14].word[6] == 0x7f45u);
    for (uint32_t r = 9u; r <= 14u; ++r) {
        assert((rows[r].word[4] & UINT32_C(0x221d)) == 0u);
        assert((rows[r].word[4] & UINT32_C(0x40)) == UINT32_C(0x40));
        assert(rows[r].word[4] == UINT32_C(0x00101040));
        assert(rows[r].word[5] == 0xffffu);
    }
    assert(rows[15].word[0] == stock_rows[10].word[0]);
    assert(events[9] == (uintptr_t)handlers[FX_Z63_HANDLER_NRAW]);
    assert(events[10] == (uintptr_t)handlers[FX_Z63_HANDLER_H265]);
    assert(events[11] == (uintptr_t)handlers[FX_Z63_HANDLER_DESQ]);
    assert(events[12] == (uintptr_t)handlers[FX_Z63_HANDLER_PRORES]);
    assert(events[13] == (uintptr_t)handlers[FX_Z63_HANDLER_LOG]);
    assert(events[14] == (uintptr_t)handlers[FX_Z63_HANDLER_ORIENT]);
    assert(events[15] == stock_events[10]);
    assert(events[24] == (uintptr_t)handlers[FX_Z63_HANDLER_NLOG_NR]);
    assert(handlers[0][0].callback == (uintptr_t)dummy_action);
    assert(handlers[0][0].next == 0x7005u);
    assert(handlers[1][0].next == 0x7004u);
    assert(handlers[2][0].next == 0x7006u);
    assert(handlers[FX_Z63_HANDLER_PRORES][0].next == 0x7007u);
    assert(handlers[FX_Z63_HANDLER_LOG][0].next == 0x700au);
    assert(handlers[FX_Z63_HANDLER_NLOG_NR][3].next == 0x7009u);
    assert(handlers[FX_Z63_HANDLER_ORIENT][0].next == 0x700eu);
    {
        uint32_t fcount = 0u;
        assert(fx_z63_video_layout_filtered(
            rows, events, handlers, stock_rows, stock_events,
            FX_Z63_VIDEO_STOCK_ROWS, &layout, 0u, &fcount) == FX_OK);
        assert(fcount == FX_Z63_VIDEO_STOCK_ROWS);
        assert(rows[9].word[6] == FX_Z63_VIDEO_NRAW_STOCK_ROW_ID);
        assert(events[9] == stock_events[9]);
        assert(fx_z63_video_layout_filtered(
            rows, events, handlers, stock_rows, stock_events,
            FX_Z63_VIDEO_STOCK_ROWS, &layout,
            FX_Z63_VIDEO_FEATURE_H265, &fcount) == FX_OK);
        assert(fcount == FX_Z63_VIDEO_STOCK_ROWS + 1u);
        assert(rows[9].word[6] == FX_Z63_VIDEO_NRAW_STOCK_ROW_ID);
        assert(rows[10].word[0] == 1001u && rows[10].word[6] == 0x7f41u);
        assert(rows[11].word[0] == stock_rows[10].word[0]);
    }
    layout.include_log = 0;
    layout.enable_nlog_nr = 0;
    layout.prores_row = 0u;
    layout.orient_row = 0u;
    assert(fx_z63_video_layout(rows, events, handlers, stock_rows, stock_events,
                               FX_Z63_VIDEO_STOCK_ROWS, &layout, &count) == FX_OK);
    assert(count == FX_Z63_VIDEO_STOCK_ROWS + 2u);
    assert(events[11] == (uintptr_t)handlers[2]);
    assert(events[21] == stock_events[19]);
    layout.prores_row = 0x7f43u;
    layout.orient_row = 0x7f45u;
    layout.include_log = 1;
    layout.enable_nlog_nr = 1;
    iso_source[FX_Z63_MENU_HANDLER_EVENTS - 1u].event = 0u;
    assert(fx_z63_video_layout(rows, events, handlers, stock_rows, stock_events,
                               FX_Z63_VIDEO_STOCK_ROWS, &layout, &count) == FX_INTEGRITY);
    assert(fx_z63_video_layout(rows, events, handlers, stock_rows, stock_events,
                               44u, &layout, &count) == FX_ARGUMENT);

    uintptr_t monitor_stock[FX_Z63_MONITOR_STOCK_ROWS];
    uintptr_t monitor_events[FX_Z63_MONITOR_STOCK_ROWS];
    FxNativeEvent monitor_source[FX_Z63_MENU_HANDLER_EVENTS];
    FxNativeEvent monitor_handler[FX_Z63_MENU_HANDLER_EVENTS];
    memset(monitor_stock, 0, sizeof(monitor_stock));
    memset(monitor_source, 0, sizeof(monitor_source));
    monitor_source[0].event = 0x2ccu;
    monitor_source[21].event = 0x3f2u;
    monitor_stock[88] = (uintptr_t)monitor_source;
    monitor_stock[1] = 0x1234u;
    FxZ63MonitorLayout monitor_layout = {
        .row = FX_Z63_MONITOR_VIEW_ASSIST_ROW,
        .terminal = 0x3f2u, .page = 0x7009u,
        .action = (uintptr_t)dummy_action, .enabled = 1,
    };
    assert(fx_z63_monitor_layout(monitor_events, monitor_handler, monitor_stock,
                                 &monitor_layout) == FX_OK);
    assert(monitor_events[88] == (uintptr_t)monitor_handler);
    assert(monitor_events[1] == 0x1234u);
    assert(monitor_handler[0].callback == (uintptr_t)dummy_action);
    assert(monitor_handler[0].condition == 0u);
    assert(monitor_handler[0].next == 0x7009u);
    monitor_layout.enabled = 0;
    assert(fx_z63_monitor_layout(monitor_events, monitor_handler, monitor_stock,
                                 &monitor_layout) == FX_OK);
    assert(monitor_events[88] == (uintptr_t)monitor_source);
}

static void test_preimage(void) {
    preimage_sample[0] = 1u;
    fx_z63_item51_preimages[1].flags = 3u;
    assert(fx_card_port_preimage_check() == FX_OK);
    /* Deferred without host-verified bit must fail closed without dereferencing. */
    fx_z63_item51_preimages[1].flags = 1u;
    assert(fx_card_port_preimage_check() == FX_INTEGRITY);
    /* Unmarked out-of-stage6 / unmapped address must fail closed without faulting. */
    fx_z63_item51_preimages[1].flags = 0u;
    assert(fx_card_port_preimage_check() == FX_INTEGRITY);
    fx_z63_item51_preimages[1].flags = 3u;
    preimage_sample[0] = 0u;
    assert(fx_card_port_preimage_check() == FX_INTEGRITY);
    preimage_sample[0] = 1u;
    assert(fx_card_port_preimage_check() == FX_OK);
    raw_preimage_sample[0] = 0u;
    assert(fx_card_port_preimage_check() == FX_INTEGRITY);
    raw_preimage_sample[0] = 5u;
    fx_z63_raw_precapture_preimages[0].flags = 1u;
    assert(fx_card_port_preimage_check() == FX_INTEGRITY);
    fx_z63_raw_precapture_preimages[0].flags = 0u;
    assert(fx_card_port_preimage_check() == FX_OK);
    wav_preimage_sample[0] = 0u;
    assert(fx_card_port_preimage_check() == FX_INTEGRITY);
    wav_preimage_sample[0] = 9u;
    fx_z63_wav_shutter_preimages[0].flags = 1u;
    assert(fx_card_port_preimage_check() == FX_INTEGRITY);
    fx_z63_wav_shutter_preimages[0].flags = 0u;
    assert(fx_card_port_preimage_check() == FX_OK);
    fx_z63_c6_preimages[0].flags = 1u;
    assert(fx_card_port_preimage_check() == FX_INTEGRITY);
    fx_z63_c6_preimages[0].flags = 3u;
    assert(fx_card_port_preimage_check() == FX_OK);
    fx_z63_c24_preimages[0].flags = 1u;
    assert(fx_card_port_preimage_check() == FX_INTEGRITY);
    fx_z63_c24_preimages[0].flags = 3u;
    assert(fx_card_port_preimage_check() == FX_OK);
}

static void test_opengate_state(void) {
    FxZ63PortState *p = &host_port;
    memset(p, 0, sizeof(*p));
    memset(&host_record, 0, sizeof(host_record));
    fx_test_z63_movie_state = 0u;
    fx_z63_item51_init(&p->item51);
    atomic_store_explicit(&p->item51.master, FX_Z63_MASTER_ON, memory_order_release);

    assert(fx_z63_item51_opengate_row_allowed(p, 6u, 0x3192u));
    assert(!fx_z63_item51_opengate_row_allowed(p, 6u, 0x3190u));
    assert(!fx_z63_item51_opengate_row_allowed(p, 6u, 0x3191u));
    assert(!fx_z63_item51_opengate_row_allowed(p, 2u, 0x3192u));
    assert(fx_z63_item51_qualify_opengate_50p(p, 1));
    assert(fx_z63_item51_opengate_row_allowed(p, 6u, 0x3191u));
    assert(fx_z63_item51_opengate_row_allowed(p, 6u, 0x3198u));
    assert(!fx_z63_item51_opengate_row_allowed(p, 6u, 0x3190u));

    assert(fx_z63_item51_choose_opengate_row(p, 6u, 0x3192u));
    uint32_t kind = 0u, rate = 0u;
    assert(fx_z63_item51_opengate(p, 6u, &kind, &rate) && kind == 6u && rate == 6u);
    assert(fx_z63_item51_opengate_row_id(kind, rate) == 0x3192u);
    assert(fx_z63_item51_opengate_imenu_slot(kind, rate) == 0u);
    assert(fx_z63_item51_choose_opengate_row(p, 6u, 0x3193u));
    assert(fx_z63_item51_opengate_imenu_slot(6u, 7u) == 1u);
    assert(fx_z63_item51_choose_opengate_row(p, 6u, 0x3203u));
    assert(!fx_z63_item51_opengate(p, 6u, &kind, &rate));

    assert(fx_z63_item51_choose_opengate_row(p, 6u, 0x3198u));
    assert(fx_z63_item51_qualify_opengate_50p(p, 0));
    assert(!fx_z63_item51_opengate(p, 6u, &kind, &rate));
    assert(fx_z63_item51_qualify_opengate_50p(p, 1));
    assert(fx_z63_item51_select_opengate(p, 4u, 5u));
    assert(fx_z63_item51_opengate(p, 6u, &kind, &rate) && kind == 4u && rate == 5u);
    atomic_store_explicit(&p->item51.master, FX_Z63_MASTER_OFF, memory_order_release);
    assert(!fx_z63_item51_opengate(p, 6u, &kind, &rate));
    atomic_store_explicit(&p->item51.master, FX_Z63_MASTER_ON, memory_order_release);
    assert(fx_z63_item51_qualify_opengate_50p(p, 0));
    assert(fx_z63_item51_select_opengate(p, 6u, 6u));

    uint16_t icons_high[FX_Z63_IMENU_STOCK], icons_normal[FX_Z63_IMENU_STOCK];
    uint32_t conditions[FX_Z63_IMENU_STOCK], labels[FX_Z63_IMENU_STOCK];
    for (uint32_t i = 0u; i < FX_Z63_IMENU_STOCK; ++i) {
        icons_high[i] = (uint16_t)(0x1800u + i);
        icons_normal[i] = (uint16_t)(0x1700u + i);
        conditions[i] = 10u + i;
        labels[i] = 2238u + i;
    }
    assert(fx_z63_imenu_build(&p->item51, icons_high, icons_normal,
                              conditions, labels));
    assert(p->item51.imenu_count == 23u &&
           p->item51.imenu_labels[17] == 2240u &&
           p->item51.imenu_labels[20] == 2245u &&
           p->item51.imenu_labels[22] == 2247u);
    assert(fx_z63_item51_qualify_opengate_50p(p, 1));
    assert(p->item51.imenu_count == 25u &&
           p->item51.imenu_labels[23] == 2239u &&
           p->item51.imenu_labels[24] == 2244u);

    atomic_store_explicit(&host_record.phase, FX_Z63_RECORD_ACTIVE, memory_order_release);
    assert(!fx_z63_item51_choose_opengate_row(p, 6u, 0x3192u));
}

static void test_frame_layout_prepare(void) {
    FxNativeRow rows[FX_Z63_FRAME_ROWS];
    memset(rows, 0, sizeof(rows));
    const uint32_t idx[10] = {68u, 69u, 70u, 71u, 72u, 80u, 81u, 82u, 83u, 84u};
    const uint32_t ids[10] = {
        0x3190u, 0x3191u, 0x3192u, 0x3193u, 0x3194u,
        0x3197u, 0x3198u, 0x3199u, 0x319au, 0x319bu,
    };
    for (uint32_t i = 0u; i < 10u; ++i) {
        rows[idx[i]].word[6] = ids[i];
        rows[idx[i]].word[0] = 0x448u;
        rows[idx[i]].word[5] = 0x1600u + i;
        rows[idx[i] + 5u].word[6] = 0x3201u + i;
        rows[idx[i] + 5u].word[5] = 0x1800u + i;
    }
    assert(fx_z63_frame_layout_prepare(rows) == FX_OK);
    assert(rows[68u].word[0] == 0x448u && rows[80u].word[0] == 0x448u);
    assert(rows[70u].word[0] == FX_Z63_ITEM51_OG_TEXT_BASE);
    assert(rows[84u].word[0] == FX_Z63_ITEM51_OG_TEXT_BASE + 5u);
    assert(rows[69u].word[0] == FX_Z63_ITEM51_OG_TEXT_BASE + 6u);
    assert(rows[81u].word[0] == FX_Z63_ITEM51_OG_TEXT_BASE + 7u);
    assert(rows[70u].word[5] == rows[75u].word[5]);
    rows[70u].word[6] = 0u;
    assert(fx_z63_frame_layout_prepare(rows) == FX_INTEGRITY);
}

int main(void) {
    test_desqueeze();
    test_feature_state();
    test_layout();
    test_preimage();
    test_opengate_state();
    test_frame_layout_prepare();
    return 0;
}
