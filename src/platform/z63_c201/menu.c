/* Setup page, Fenestra gate control page, and Item 51 native video menus for C2.01. */
#include "fenestra_memory.h"
#include "fenestra_native_font.h"
#include "fenestra_native_menu.h"
#include "fenestra_gate.h"
#include "port.h"
#include "menu_layout.h"
#include "photo_menu.h"
#include "photo_tools.h"
#include "nraw.h"
#include "h265_quality.h"
#include "wav_shutter.h"
#include "theme_builtin.h"
#include "cleanup_builtin.h"
#include "video_orient.h"
#include "guide_builtin.h"
#include "sound_layout.h"
#include "item51_runtime.h"
#include "nlog_nr_runtime.h"
#include "view_assist_runtime.h"
#include "ai_menu.h"
#include "pixel_shift.h"
#include "pixel_shift_menu.h"
#include "prores.h"
#include "imenu.h"
#include "z63_feature_catalog.h"
#include "zh_font_loader.h"
#include "af_overlay.h"
#include "af_overlay_menu.h"
#include "../../card_boot_native.h"
#include "module_api.h"

enum {
    SETUP_PAGE = 690u,
    VIDEO_PAGE = 0x10Au,
    MONITOR_PAGE = 0x193u,
    FENESTRA_PAGE = 0x7000u,
    H265_OPTION_PAGE = 0x7004u,
    NRAW_OPTION_PAGE = 0x7005u,
    DESQ_OPTION_PAGE = 0x7006u,
    PHOTO_CATEGORY_PAGE = 0x7014u,
    VIDEO_CATEGORY_PAGE = 0x7015u,
    FOCUS_CATEGORY_PAGE = 0x7016u,
    SYSTEM_CATEGORY_PAGE = 0x7017u,
    MODULES_PAGE = 0x7018u,            /* Fenestra > External modules: one row per module */
    MODULE_PAGE_BASE = 0x7019u,        /* + k: module k's own rows (k < FX_Z63_MODULE_ROW_OWNERS) */
    WAV_OPTION_PAGE = 0x7008u,
    NLONR_OPTION_PAGE = 0x7009u,
    LOG_OPTION_PAGE = 0x700Au,
    VA_OPTION_PAGE = 0x700Bu,
    BL_OPTION_PAGE = 0x700Cu,
    PRORES_OPTION_PAGE = 0x7007u,
    THEME_PAGE = 0x7012u,              /* Setup > 界面风格: the themes on the card */
    CLEANUP_PAGE = 0x7013u,            /* Setup > 清理存储卡 */
    ORIENT_OPTION_PAGE = 0x700Eu,      /* Video > 竖拍视频 */
    GUIDE_PAGE = 0x700Fu,              /* Setup > 手持引导 */
    STOCK_ROWS = 50u,
    MONITOR_STOCK_ROWS = FX_Z63_MONITOR_STOCK_ROWS,
    MONITOR_BL_ROW = 29u,
    MONITOR_BL_ROW_ID = 0x3487u,
    BL_EVENT_COUNT = 23u,
    MONITOR_VIEW_ASSIST_ROW = FX_Z63_MONITOR_VIEW_ASSIST_ROW,
    DONOR_ROW = 47u,
    NRAW_DONOR_ROW = 9u,
    FENESTRA_TEXT = 3285u,
    MASTER_SWITCH_TEXT,
    MASTER_STATUS_TEXT,
    RESTORE_FACTORY_TEXT,
    BACK_TEXT,
    H265_ROW_TEXT,
    NRAW_ROW_TEXT,
    DESQ_ROW_TEXT,
    PRORES_ROW_TEXT,
    H265_TITLE_TEXT,
    NRAW_TITLE_TEXT,
    DESQ_TITLE_TEXT,
    PRORES_TITLE_TEXT,
    H265_OPT_TEXT,
    PRORES_OPT_TEXT = H265_OPT_TEXT + 5u,
    NRAW_OPT_TEXT = PRORES_OPT_TEXT + 4u,
    DESQ_OPT_TEXT = NRAW_OPT_TEXT + 4u,
    OG_OPT_TEXT = FX_Z63_ITEM51_OG_TEXT_BASE,
    WAV_TITLE_TEXT = 3327u,
    WAV_ROW_TEXT,
    WAV_OPT_TEXT,
    BL_ROW_TEXT = 3334u,
    BL_TITLE_TEXT,
    BL_OFF_TEXT,
    BL_ON_TEXT,
    LOG_ROW_TEXT = 3338u,
    LOG_TITLE_TEXT,
    NLONR_TITLE_TEXT,
    VA_TITLE_TEXT,
    LOG_OPT_TEXT,
    NLONR_OPT_TEXT = LOG_OPT_TEXT + FX_Z63_LOG_COUNT,
    VA_OPT_TEXT = NLONR_OPT_TEXT + FX_Z63_NLOG_NR_COUNT,
    SDR_MODE_TEXT = 3351u,
    SDR_TITLE_TEXT,
    SDR_OPT_TEXT,
    AREA_43_TEXT = SDR_OPT_TEXT + 2u,
    AREA_239_TEXT,
    AREA_XPAN_TEXT,
    RAW_UNCROP_ROW_TEXT,
    EXT_TEXT_BASE = 3368u,
    EXT_TEXT_END = EXT_TEXT_BASE + 56u,
    CAT_PHOTO_TEXT = EXT_TEXT_END + 5u,
    CAT_VIDEO_TEXT,
    CAT_FOCUS_TEXT,
    CAT_SYSTEM_TEXT,
    CAT_PHOTO_TITLE_TEXT,
    CAT_VIDEO_TITLE_TEXT,
    CAT_FOCUS_TITLE_TEXT,
    CAT_SYSTEM_TITLE_TEXT,
    CAT_ROW_TEXT_BASE,
    CAT_ROW_TEXT_END = CAT_ROW_TEXT_BASE + Z63_GATE_MAX_FEATURES,
    MODULES_ROW_TEXT = CAT_ROW_TEXT_END,
    MODULE_ROW_TEXT_BASE,
    MODULE_ROW_TEXT_END = MODULE_ROW_TEXT_BASE + FX_Z63_MODULE_ROWS_TOTAL,
    CAT_MODULES_TEXT = MODULE_ROW_TEXT_END,
    MODULES_TITLE_TEXT,
    MODULE_TITLE_TEXT_BASE,
    MODULE_TITLE_TEXT_END = MODULE_TITLE_TEXT_BASE + FX_Z63_MODULE_ROW_OWNERS,
    VIDEO_HELP = MODULE_TITLE_TEXT_END,
    VIDEO_HELP_END = VIDEO_HELP + 5u,
    THEME_TITLE_TEXT = 3500u,
    THEME_ROW_TEXT,                       /* + k: theme k (FX_Z63_THEME_MAX) */
    THEME_ORIG_TEXT = THEME_ROW_TEXT + FX_Z63_THEME_MAX,
    THEME_RELOAD_TEXT,
    THEME_STATUS_TEXT,
    THEME_TEXT_END,
    CLEANUP_TITLE_TEXT = THEME_TEXT_END,
    CLEANUP_TARGET_TEXT,
    CLEANUP_COUNT_TEXT,
    CLEANUP_DELETE_TEXT,
    CLEANUP_KEEP_TEXT,
    CLEANUP_TEXT_END,
    ORIENT_ROW_TEXT = CLEANUP_TEXT_END,
    ORIENT_TITLE_TEXT,
    ORIENT_OPT_TEXT,
    ORIENT_TEXT_END = ORIENT_OPT_TEXT + FX_Z63_VO_COUNT,
    GUIDE_TITLE_TEXT = ORIENT_TEXT_END,
    GUIDE_ONOFF_TEXT,
    GUIDE_PS_TEXT,
    GUIDE_SAVE_TEXT,
    GUIDE_STATUS_TEXT,
    GUIDE_TEXT_END,
    TEXT_BANK_END = 3660u,
};
_Static_assert(VIDEO_HELP_END <= FX_Z63_PIXEL_TEXT_BASE, "module row and video help text IDs are free");
_Static_assert(VIDEO_HELP_END <= THEME_TITLE_TEXT && GUIDE_TEXT_END <= FX_Z63_PIXEL_TEXT_BASE,
               "theme text IDs are free");
_Static_assert(MODULE_PAGE_BASE + FX_Z63_MODULE_ROW_OWNERS <= 0x7020u, "module page IDs are free");
_Static_assert(OG_OPT_TEXT == DESQ_OPT_TEXT + 8u, "Open Gate text IDs follow Desqueeze");
_Static_assert(OG_OPT_TEXT + FX_Z63_ITEM51_OG_TEXT_COUNT == WAV_TITLE_TEXT,
               "Open Gate text IDs fit before WAV title");
_Static_assert(RAW_UNCROP_ROW_TEXT + 1u == FX_Z63_AI_TEXT_ROW,
               "photo text IDs fit before AI text IDs");
_Static_assert(EXT_TEXT_END == FX_Z63_AF_OVERLAY_TEXT_BASE,
               "AF overlay text IDs follow the extension rows");
_Static_assert(FX_Z63_AF_OVERLAY_TEXT_BASE + FX_Z63_AF_OVERLAY_TEXT_COUNT == CAT_PHOTO_TEXT,
               "category text IDs follow AF overlay text IDs");

#include "video_native_menu.h"

#define CATEGORY_BUF_CHARS 48u

#define SETUP_ADDRESS UINT64_C(0xa02912e10)
#define SETUP_DESCRIPTOR UINT64_C(0xa028d5590)
#define VIDEO_PAGE_ADDRESS UINT64_C(0xa02908f10)
#define VIDEO_DESCRIPTOR UINT64_C(0xa028cae10)
#define VIDEO_CALLBACKS UINT64_C(0xa028f55e0)
#define SOUND_DESCRIPTOR UINT64_C(0xa028d68a0)
#define MONITOR_PAGE_ADDRESS UINT64_C(0xa0290c270)
#define MONITOR_DESCRIPTOR UINT64_C(0xa028c1f40)
#define MONITOR_HEADER UINT64_C(0x43b48558)
#define MONITOR_ROWS_ADDRESS UINT64_C(0x43b486f0)
#define MONITOR_EVENTS_ADDRESS UINT64_C(0x43b497a0)
#define MONITOR_CALLBACKS UINT64_C(0xa028f6cb0)
#define MONITOR_ROW29_EVENTS UINT64_C(0x43b827e8)
#define FRAME_PAGE_ADDRESS UINT64_C(0xa02909450)
#define FRAME_DESCRIPTOR UINT64_C(0xa028cb270)
#define FRAME_HEADER UINT64_C(0x43cb6138)
#define FRAME_ROWS_ADDRESS UINT64_C(0x43cb628c)
#define FRAME_EVENTS_ADDRESS UINT64_C(0x43cb7860)
#define FRAME_CALLBACKS UINT64_C(0xa028f5900)
#define FRAME_PAGE_ID 0x118u
#define FONT_ROOT UINT64_C(0xa0305f980)
#define ATTRIBUTE_ROOT UINT64_C(0xa0305f990)
#define NRAW_FILE_TYPE_ADDRESS UINT64_C(0xa03f0eee0)

typedef struct {
    FxNativeDescriptor descriptor;
    FxNativeRow rows[STOCK_ROWS + 1u + Z63_GATE_MAX_FEATURES];
    uintptr_t events[STOCK_ROWS + 1u + Z63_GATE_MAX_FEATURES];
    FxNativeEvent entry[FX_NATIVE_EVENTS], navigation[FX_NATIVE_EVENTS];
    FxNativeEvent ext_events[Z63_GATE_MAX_FEATURES][FX_NATIVE_EVENTS];
    FxZ63NativeExtRow *ext_handles[Z63_GATE_MAX_FEATURES];
    uint32_t ext_count;
    FxNativeMenu menu;
    FxNativePage video_page;
    FxNativeDescriptor video_descriptor;
    FxNativeRow video_rows[FX_Z63_VIDEO_ROWS];
    uintptr_t video_events[FX_Z63_VIDEO_ROWS];
    FxNativeEvent row_handlers[FX_Z63_MENU_HANDLERS][FX_Z63_MENU_HANDLER_EVENTS];
    const FxNativeRow *stock_video_rows;
    const FxNativeRow *stock_video_donor;
    const uintptr_t *stock_video_events;
    FxNativePage monitor_page;
    FxNativeDescriptor monitor_descriptor;
    FxNativeRow monitor_rows[MONITOR_STOCK_ROWS];
    uintptr_t monitor_events[MONITOR_STOCK_ROWS];
    const FxNativeRow *stock_monitor_rows;
    const uintptr_t *stock_monitor_events;
    FxNativeEvent bl_handlers[BL_EVENT_COUNT];
    FxNativeMenu h265_menu, nraw_menu, desq_menu, nlonr_menu, va_menu, bl_menu;
    FxNativeMenu orient_menu;
    FxNativeMenu photo_menu, video_category_menu, focus_menu, system_menu, system_spare;
    /* The System page is rebuilt when module rows come or go. The page the
     * firmware was last given is never rebuilt in place: the new one is
     * built into the other buffer and handed out from the next lookup on. */
    FxNativeMenu *system_current, *system_returned;
    uint32_t system_rows_generation;
    /* External modules: the list page and the page of one module, each in
     * two buffers for the same reason as the System page. */
    FxNativeMenu modules_menu[2], module_menu[2];
    FxNativeMenu *modules_returned, *module_returned;
    uint32_t modules_built[2], module_built[2];   /* generation + 1 of the build, 0 never */
    uint32_t module_page[2];
    /* Setup > 界面风格, rebuilt the same way when the theme list changes. */
    FxNativeMenu theme_menu[2];
    FxNativeMenu *theme_returned;
    uint32_t theme_built[2];                      /* theme generation + 1, 0 never */
    uint16_t theme_text[FX_Z63_THEME_MAX + 2u][56];
    /* Setup > 清理存储卡: fixed rows, built once; the texts follow the worker. */
    FxNativeMenu cleanup_menu;
    uint32_t cleanup_built;
    uint16_t cleanup_text[3][56];
    /* Setup > 手持引导: fixed rows, built once; the texts follow the worker. */
    FxNativeMenu guide_menu;
    uint32_t guide_built;
    uint16_t guide_text[2][72];
    uintptr_t page_callbacks[5];
    uint32_t video_installed, monitor_installed, bl_installed;
    uint32_t video_feature_mask, monitor_feature_mask;
    uint32_t layout_mask, video_row_count;
    _Atomic uint32_t ready;
    FxNativePage sound_page;
    FxNativeDescriptor sound_descriptor;
    FxNativeRow sound_rows[FX_Z63_SOUND_ROWS];
    uintptr_t sound_events[FX_Z63_SOUND_ROWS];
    FxNativeEvent sound_extra[FX_NATIVE_EVENTS];
    FxNativeMenu wav_menu;
    uint32_t sound_installed;
    FxZ63AiMenu *ai_menu;
    FxNativePage af_page;
    FxNativeDescriptor af_descriptor;
    FxNativeRow af_rows[9];
    uintptr_t af_events[9];
    FxZ63PixelShiftMenu *pixel_menu;
    FxZ63PhotoImageAreaMenu image_area_menu;
    FxZ63PhotoAreaMenu area_menu;
    FxZ63PhotoToneMenu tone_menu;
    FxNativeMenu sdr_menu;
    const FxNativePage *photo_stock_image, *photo_stock_area, *photo_stock_tone;
    uint32_t photo_installed;
    VideoList files, tones;
    uint32_t video_ready, video_fault;
    FxNativePage frame_page;
    FxNativeDescriptor frame_descriptor;
    FxNativeRow frame_rows[FX_Z63_FRAME_ROWS];
    uintptr_t frame_events[FX_Z63_FRAME_ROWS];
    uint32_t frame_installed;
    FxZ63PortState *owner;
    const FxNativeRow *donor_row;
    uint32_t nav_terminal;
    uint32_t select_events[4];
    uint16_t status_buf[64];
    uint16_t category_buf[Z63_GATE_MAX_FEATURES][CATEGORY_BUF_CHARS];
} FxZ63Menu;
_Static_assert(offsetof(FxZ63Menu, descriptor) == 0u, "published state starts with the descriptor");

extern int fx_card_port_boot_aborted(void);
extern FxNativePage *fx_z63_page_original(uint32_t, uint32_t);
extern void fx_z63_text_original(int32_t, int32_t, const uint16_t **, uint32_t *);
extern int fx_z63_font_original(int32_t, int32_t);
extern uint64_t fx_z63_navigate_original(uint32_t);
extern uint64_t fx_z63_bl_stock_row_state(uint64_t, uint32_t, uint32_t);
extern void *fx_z63_bl_stock_row_value(uint64_t, uint32_t, uint32_t);
extern void fx_z63_bl_stock_cs_offset(uint32_t, uint32_t);
extern uint32_t fx_z63_bl_stock_addable(uint32_t);

#if defined(__aarch64__)
static FxNativePage *setup(void) {
    return (FxNativePage *)(uintptr_t)SETUP_ADDRESS;
}
static uintptr_t stock_descriptor_addr(void) { return SETUP_DESCRIPTOR; }
static const FxNativeEvent *stock_navigation(void) {
    return (const FxNativeEvent *)(uintptr_t)UINT64_C(0x43e5c558);
}
static _Atomic uintptr_t *font_root_slot(void) {
    return (_Atomic uintptr_t *)(uintptr_t)FONT_ROOT;
}
static _Atomic uintptr_t *attribute_root_slot(void) {
    return (_Atomic uintptr_t *)(uintptr_t)ATTRIBUTE_ROOT;
}
/* A theme module may point a stock descriptor's layout header at its own
 * copy of the record array (same size). Accept the stock header or a mapped,
 * aligned replacement; the page itself is identified by rows/events/count. */
static int layout_header_ok(uint64_t header, uint64_t stock) {
    if (header == stock) return 1;
    return header && !(header & 7u) &&
           fx_card_boot_translation((uintptr_t)header, 0u) &&
           fx_card_boot_translation((uintptr_t)header + 339u, 0u);
}
static int stock_descriptor_valid(const FxNativeDescriptor *stock) {
    return stock->count == STOCK_ROWS && layout_header_ok(stock->header, UINT64_C(0x43e2a5e0)) &&
           stock->rows == UINT64_C(0x43e2a6f0) && stock->events == UINT64_C(0x43e2af88);
}
static uint32_t menu_file_type(void) {
    return *(const volatile uint32_t *)(uintptr_t)NRAW_FILE_TYPE_ADDRESS;
}
#else
extern FxNativePage *fx_test_z63_setup_page(void);
extern uintptr_t fx_test_z63_stock_descriptor(void);
extern const FxNativeEvent *fx_test_z63_stock_navigation(void);
extern _Atomic uintptr_t *fx_test_z63_font_root(void);
extern _Atomic uintptr_t *fx_test_z63_attribute_root(void);
extern const FxNativePage *fx_test_z63_video_page(void) __attribute__((weak));
extern const FxNativeDescriptor *fx_test_z63_video_descriptor(void) __attribute__((weak));
extern const FxNativePage *fx_test_z63_monitor_page(void) __attribute__((weak));
extern const FxNativeDescriptor *fx_test_z63_monitor_descriptor(void) __attribute__((weak));
extern const FxNativeEvent *fx_test_z63_monitor_row29_events(void) __attribute__((weak));
extern uint32_t fx_test_z63_file_type;
static FxNativePage *setup(void) { return fx_test_z63_setup_page(); }
static uintptr_t stock_descriptor_addr(void) { return fx_test_z63_stock_descriptor(); }
static const FxNativeEvent *stock_navigation(void) { return fx_test_z63_stock_navigation(); }
static _Atomic uintptr_t *font_root_slot(void) { return fx_test_z63_font_root(); }
static _Atomic uintptr_t *attribute_root_slot(void) { return fx_test_z63_attribute_root(); }
static int layout_header_ok(uint64_t header, uint64_t stock) {
    return header == stock || header != 0u;
}
static int stock_descriptor_valid(const FxNativeDescriptor *stock) {
    return stock && stock->count == STOCK_ROWS && stock->header && stock->rows && stock->events;
}
static uint32_t menu_file_type(void) { return fx_test_z63_file_type; }
#endif

static _Atomic uintptr_t *descriptor(void) {
    return (_Atomic uintptr_t *)&setup()->descriptor;
}

/*
 * Return installed menu state via owner->menu without tying non-Setup pages
 * to Setup's current descriptor pointer (which changes or stays stock outside Setup).
 */
static FxZ63Menu *menu_state(void) {
    FxZ63PortState *owner = fx_z63_port_state();
    if (!owner) return 0;
    uintptr_t menu = atomic_load_explicit(&owner->menu, memory_order_acquire);
    if (!menu) return 0;
    FxZ63Menu *state = (FxZ63Menu *)menu;
    return atomic_load_explicit(&state->ready, memory_order_acquire) ? state : 0;
}

#if defined(__aarch64__)
#include "prores_writer_routes.h"
#define VIDEO_FN(address, type) ((type)(uintptr_t)(address))
static uint32_t video_get(uint32_t key) {
    return VIDEO_FN(0x403ffcd0u, uint32_t (*)(uint32_t))(key);
}

static uint32_t video_parent(void) {
    FxNativePage *p = 0;
    VIDEO_FN(0x403ee108u, void (*)(FxNativePage **, uint32_t))(&p, 1u);
    if (!p || p->identity != 0x1160002u) return 0;
    const FxNativeDescriptor *d = (const FxNativeDescriptor *)p->descriptor;
    uint32_t i = fx_native_page_row_index(p);
    return d && i < d->count ? ((const FxNativeRow *)d->rows)[i].word[6] : 0u;
}

static int video_grades(FxZ63PortState *owner) {
#if FX_Z63_PRO_RES_WRITER
    return fx_z63_fenestra_feature_allowed(owner, "prores_ctrl") &&
           fx_z63_prores_writer_route_available(owner);
#else
    (void)owner;
    return 0;
#endif
}

static int video_logs(FxZ63PortState *owner) {
    return fx_z63_fenestra_feature_allowed(owner, "item51.log_type");
}

static uint64_t video_mark(FxNativePage *p, uint32_t id, uint32_t on) {
    if (on && VIDEO_FN(0x403bf168u, uint32_t (*)(void))() != 1u)
        VIDEO_FN(0x403c0f8cu, void (*)(FxNativePage *, uint32_t))(p, id);
    return VIDEO_FN(0x403c0ffcu, uint64_t (*)(FxNativePage *, uint32_t, uint32_t))(p, id, on);
}

/* Stock 0x405900e8 and 0x40590c28 collapse the help area for unknown IDs. */
static void video_help(FxNativePage *p) {
    const FxNativeDescriptor *d = (const FxNativeDescriptor *)p->descriptor;
    uint32_t row = fx_native_page_row_index(p);
    if (!d || row >= d->count) return;
    uint32_t text = video_help_id(((const FxNativeRow *)d->rows)[row].word[6], VIDEO_HELP);
    if (!text) return;
    int tone = p->identity == 0x1170002u;
    void *list = (uint8_t *)p + 0x18u;
    void *(*find)(uint32_t, void *) = VIDEO_FN(0x403ada94u, void *(*)(uint32_t, void *));
    void *label = find(tone ? 0x636u : 0x637u, list);
    void *frame = find(tone ? 0x634u : 0x631u, list);
    void *area = find(tone ? 0x633u : 0x632u, list);
    if (!label || !frame || !area) return;
    VIDEO_FN(0x4040a1acu, void (*)(void *, uint32_t))(label, text);
    VIDEO_FN(0x40409f74u, void (*)(void *, uint32_t))(label, 1u);
    VIDEO_FN(0x40409fb4u, void (*)(void *, uint32_t, uint32_t))(label, 0u, 0x2au);
    VIDEO_FN(0x40409facu, void (*)(void *, uint32_t, uint32_t))(frame, 0u, 0x2au);
    VIDEO_FN(0x40405600u, void (*)(void *, uint32_t))(area, 0xa5u);
    VIDEO_FN(0x403edbdcu, void (*)(FxNativePage *))(p);
}

static void video_move(FxNativePage **nav) {
    int tone = (*nav)->identity == 0x1170002u;
    int touch = ((const uint32_t *)(const void *)nav)[2] == 0x335u;
    uintptr_t fn = tone ? (touch ? 0x40590f50u : 0x40590d74u)
                        : (touch ? 0x405904fcu : 0x40590464u);
    VIDEO_FN(fn, void (*)(FxNativePage **))(nav);
    video_help(*nav);
    VIDEO_FN(0x40403ad0u, void (*)(uintptr_t, uint32_t, uint32_t))(0x40403a6cu, 3u, 7u);
}

static uint64_t video_file_entry(FxNativePage *p) {
    uint64_t r = VIDEO_FN(0x4058fe68u, uint64_t (*)(FxNativePage *))(p);
    FxZ63Menu *s = menu_state();
    if (s && video_grades(s->owner) && menu_file_type() == 4u) {
        uint32_t grade = s->owner->prores_grade;
        if (grade && grade <= 3u) {
            video_mark(p, PR_HQ, 0u);
            r = video_mark(p, PR_STD + grade - 1u, 1u);
        }
    }
    video_help(p);
    return r;
}

static uint64_t video_tone_entry(FxNativePage *p) {
    FxZ63Menu *s = menu_state();
    if (!s || p != &s->tones.page) return 0;
    uint32_t parent = video_parent();
    if (video_grade(parent) < 0 && parent != HV10) {
        uint64_t r = VIDEO_FN(0x405907dcu, uint64_t (*)(FxNativePage *))(p);
        for (unsigned i = 9u; i < 13u; i++) fx_z63_bl_stock_row_state((uintptr_t)p, i, 1u);
        return r;
    }
    int logs = video_logs(s->owner);
    for (unsigned i = 0; i < 13; i++)
        fx_z63_bl_stock_row_state((uintptr_t)p, i, !video_visible(parent, i, logs));
    uint32_t tone = video_get(parent == HV10 ? FX_Z63_NLOG_NR_TONE_H265 : FX_Z63_PRO_RES_TONE_KEY);
    uint32_t i = parent == HV10 ? (tone <= 2u ? 6u + tone : 6u) : (tone == 2u ? 5u : 4u);
    uint32_t log = 0;
    if (logs && tone == 2u && fx_z63_item51_log_type(s->owner, &log) && log && log < 3u)
        i = (parent == HV10 ? 10u : 8u) + log;
    if (!video_visible(parent, i, logs)) return 0;
    video_mark(p, s->tones.rows[i].word[6], 1u);
    uint64_t r = VIDEO_FN(0x40590c28u, uint64_t (*)(FxNativePage *))(p);
    video_help(p);
    return r;
}

static int video_pair(uint32_t key, uint32_t type, uint32_t tone) {
    uint32_t keys[] = {FX_Z63_PRO_RES_FILE_TYPE_KEY, key}, values[] = {type, tone};
    uint32_t result = VIDEO_FN(0x403ffcecu, uint32_t (*)(uint32_t *, uint32_t *, uint32_t))(
        keys, values, 2u);
    return (result & 1u) && video_get(keys[0]) == type && video_get(key) == tone;
}

static void video_pick(FxNativePage **nav) {
    FxZ63Menu *s = menu_state();
    if (!s || !nav || *nav != &s->tones.page || s->video_fault ||
        !fx_z63_item51_master(&s->owner->item51) ||
        atomic_load(&s->owner->record.requested) || atomic_load(&s->owner->record.bound)) return;
    uint32_t parent = video_parent(), row = fx_native_page_row_index(*nav);
    int grade = video_grade(parent), logs = video_logs(s->owner), grades = video_grades(s->owner);
    if (!video_admit(parent, row, logs, grades, fx_z63_item51_record_busy())) return;
    uint32_t key = parent == HV10 ? FX_Z63_NLOG_NR_TONE_H265 : FX_Z63_PRO_RES_TONE_KEY;
    uint32_t type = parent == HV10 ? 3u : 4u;
    uint32_t tone = row == 4u || row == 6u ? 0u : row == 7u ? 1u : 2u;
    uint32_t log = row >= 9u ? 1u + (row - 9u) % 2u : 0u;
    uint32_t prior = video_get(FX_Z63_PRO_RES_FILE_TYPE_KEY), before = video_get(key), old = 0;
    if (prior < 1u || prior > 6u || before > 2u) return;
    if (logs) (void)fx_z63_item51_log_type(s->owner, &old);
    if (old != log && fx_z63_item51_apply_log_type(s->owner, log)) return;
    int capture = !s->owner->prores_captured;
    int applied = video_pair(key, type, tone);
    if (applied && grade >= 0 && grades) {
        applied = fx_z63_prores_apply(s->owner, (uint32_t)grade, 0u, 1) == FX_OK;
        if (capture && s->owner->prores_captured) {
            s->owner->prores_saved_type = prior;
            s->owner->prores_saved_tone = before;
        }
        if (!applied) s->video_fault = 1u;
    }
    if (!applied) {
        if (!video_pair(key, prior, before)) s->video_fault = 1u;
        if (old != log && fx_z63_item51_apply_log_type(s->owner, old)) s->video_fault = 1u;
        return;
    }
    if (prior != type) {
        VIDEO_FN(0x403e5e70u, void (*)(uint32_t))(0x16du);
        VIDEO_FN(0x40403ad0u, void (*)(uintptr_t, uint32_t, uint32_t))(0x40403a6cu, 3u, 7u);
        VIDEO_FN(0x403fba54u, void (*)(uint32_t))(0x1388u);
        VIDEO_FN(0x403e6ea8u, void (*)(void))();
    }
}
#undef VIDEO_FN
#endif

static int sync_layouts(FxZ63Menu *state);

static FxZ63Menu *frame_owned(void *context) {
    FxZ63Menu *state = menu_state();
    if (!state || !state->frame_installed || !context)
        return 0;
    if (*(const volatile uintptr_t *)((const uint8_t *)context + 0x50u) !=
        (uintptr_t)&state->frame_descriptor)
        return 0;
    return state;
}

uint32_t fx_z63_menu_file_type(void) {
    return menu_file_type();
}

int fx_z63_menu_frame_row_allowed(void *context, uint32_t index) {
    FxZ63Menu *state = frame_owned(context);
    if (!state || index >= FX_Z63_FRAME_ROWS)
        return 0;
    return fx_z63_item51_opengate_row_allowed(state->owner, menu_file_type(),
                                               state->frame_rows[index].word[6]);
}

uint32_t fx_z63_menu_frame_map_id(void *context, uint32_t id) {
    FxZ63Menu *state = frame_owned(context);
    if (!state)
        return id;
    uint32_t kind = 0u, rate = 0u;
    if (!fx_z63_item51_opengate(state->owner, menu_file_type(), &kind, &rate))
        return id;
    if (id >= 0x3201u && id <= 0x3205u) {
        if (kind == FX_Z63_NRAW_OPENGATE_6K &&
            rate == FX_Z63_NRAW_RATE_59_94 + id - 0x3201u)
            return fx_z63_item51_opengate_row_id(kind, rate);
    } else if (id >= 0x3206u && id <= 0x320au) {
        if (kind == FX_Z63_NRAW_OPENGATE_4K &&
            rate == FX_Z63_NRAW_RATE_59_94 + id - 0x3206u)
            return fx_z63_item51_opengate_row_id(kind, rate);
    }
    return id;
}

static uint32_t handled(void *context) {
    (void)context;
    return 1u;
}

#define H265_CHOICE(name, value) \
    static uint32_t name(void *context) { \
        (void)context; \
        FxZ63Menu *state = menu_state(); \
        if (state) (void)fx_z63_item51_select_h265(state->owner, (value)); \
        return 1u; \
    }
#define NRAW_CHOICE(name, value) \
    static uint32_t name(void *context) { \
        (void)context; \
        FxZ63Menu *state = menu_state(); \
        if (state) (void)fx_z63_item51_select_nraw(state->owner, (value)); \
        return 1u; \
    }
#define DESQ_CHOICE(name, value) \
    static uint32_t name(void *context) { \
        (void)context; \
        FxZ63Menu *state = menu_state(); \
        if (state) (void)fx_z63_item51_select_desqueeze(state->owner, (value)); \
        return 1u; \
    }
#define WAV_CHOICE(name, value) \
    static uint32_t name(void *context) { \
        (void)context; \
        FxZ63Menu *state = menu_state(); \
        if (state && state->owner) \
            (void)fx_z63_wav_shutter_select(state->owner, (value)); \
        return 1u; \
    }
#define ORIENT_CHOICE(name, value) \
    static uint32_t name(void *context) { \
        (void)context; \
        FxZ63Menu *state = menu_state(); \
        if (state) (void)fx_z63_video_orient_select(state->owner, (value)); \
        return 1u; \
    }
#define NLONR_CHOICE(name, value) \
    static uint32_t name(void *context) { \
        (void)context; \
        FxZ63Menu *state = menu_state(); \
        if (state) (void)fx_z63_nlog_nr_apply(state->owner, (value)); \
        return 1u; \
    }
#define VA_CHOICE(name, value) \
    static uint32_t name(void *context) { \
        (void)context; \
        FxZ63Menu *state = menu_state(); \
        if (state) (void)fx_z63_item51_apply_view_assist(state->owner, (value)); \
        return 1u; \
    }
#define BL_CHOICE(name, value) \
    static uint32_t name(void *context) { \
        (void)context; \
        FxZ63Menu *state = menu_state(); \
        if (state) (void)fx_z63_item51_select_blacklevel(state->owner, (value)); \
        return 1u; \
    }
ORIENT_CHOICE(select_orient_off, FX_Z63_VO_OFF)
ORIENT_CHOICE(select_orient_cw90, FX_Z63_VO_CW90)
ORIENT_CHOICE(select_orient_ccw90, FX_Z63_VO_CCW90)
ORIENT_CHOICE(select_orient_180, FX_Z63_VO_180)
H265_CHOICE(select_h265_100, Z63_H265_TIER_100)
H265_CHOICE(select_h265_60, Z63_H265_TIER_60)
H265_CHOICE(select_h265_45, Z63_H265_TIER_45)
H265_CHOICE(select_h265_30, Z63_H265_TIER_30)
H265_CHOICE(select_h265_20, Z63_H265_TIER_20)
NRAW_CHOICE(select_nraw_high, FX_Z63_NRAW_HIGH)
NRAW_CHOICE(select_nraw_fine, FX_Z63_NRAW_FINE)
NRAW_CHOICE(select_nraw_normal, FX_Z63_NRAW_NORMAL)
NRAW_CHOICE(select_nraw_basic, FX_Z63_NRAW_BASIC)
DESQ_CHOICE(select_desq_off, FX_Z63_DESQ_OFF)
DESQ_CHOICE(select_desq_125, FX_Z63_DESQ_125)
DESQ_CHOICE(select_desq_130, FX_Z63_DESQ_130)
DESQ_CHOICE(select_desq_133, FX_Z63_DESQ_133)
DESQ_CHOICE(select_desq_150, FX_Z63_DESQ_150)
DESQ_CHOICE(select_desq_160, FX_Z63_DESQ_160)
DESQ_CHOICE(select_desq_180, FX_Z63_DESQ_180)
DESQ_CHOICE(select_desq_200, FX_Z63_DESQ_200)
WAV_CHOICE(select_wav_off, 0u)
WAV_CHOICE(select_wav_1, 1u)
WAV_CHOICE(select_wav_2, 2u)
WAV_CHOICE(select_wav_3, 3u)
WAV_CHOICE(select_wav_4, 4u)
NLONR_CHOICE(select_nlog_nr_high, FX_Z63_NLOG_NR_HIGH)
NLONR_CHOICE(select_nlog_nr_normal, FX_Z63_NLOG_NR_NORMAL)
NLONR_CHOICE(select_nlog_nr_low, FX_Z63_NLOG_NR_LOW)
NLONR_CHOICE(select_nlog_nr_off, FX_Z63_NLOG_NR_OFF)
VA_CHOICE(select_va_off, FX_Z63_VIEW_ASSIST_OFF)
VA_CHOICE(select_va_on, FX_Z63_VIEW_ASSIST_ON)
BL_CHOICE(select_blacklevel_off, 0u)
BL_CHOICE(select_blacklevel_on, 1u)

static uint32_t toggle_master(void *context) {
    (void)context;
    FxZ63Menu *state = menu_state();
    if (!state || !state->owner || fx_z63_item51_record_busy()) return 0u;
    int current = atomic_load_explicit(&state->owner->fenestra_master_on, memory_order_acquire) != 0u;
    (void)fx_z63_fenestra_gate_set_master(state->owner, current ? 0 : 1);
    return 1u;
}

static uint32_t restore_factory(void *context) {
    (void)context;
    FxZ63Menu *state = menu_state();
    if (!state || !state->owner) return 0u;
    (void)fx_z63_fenestra_gate_restore_factory(state->owner);
    return 1u;
}

static uint32_t toggle_feature_code(FxZ63PortState *owner, uint32_t id_code) {
    if (!owner) return 0u;
    int on = fx_z63_fenestra_gate_feature_enabled(owner, id_code);
    return fx_z63_fenestra_gate_set_feature(owner, id_code, on ? 0 : 1) == Z63_GATE_OK
        ? 1u : 0u;
}

#define FEATURE_TOGGLE(name, code) \
    static uint32_t name(void *context) { \
        (void)context; \
        FxZ63Menu *state = menu_state(); \
        return state ? toggle_feature_code(state->owner, (code)) : 0u; \
    }

FEATURE_TOGGLE(toggle_battery_guard, Z63_FEATURE_BATTERY_GUARD)
FEATURE_TOGGLE(toggle_cfgmenu, Z63_FEATURE_CFGMENU)
FEATURE_TOGGLE(toggle_theme, Z63_FEATURE_THEME)
FEATURE_TOGGLE(toggle_card_cleanup, Z63_FEATURE_CARD_CLEANUP)
FEATURE_TOGGLE(toggle_video_orient, Z63_FEATURE_VIDEO_ORIENT)
FEATURE_TOGGLE(toggle_handheld_guide, Z63_FEATURE_HANDHELD_GUIDE)
FEATURE_TOGGLE(toggle_compose, Z63_FEATURE_COMPOSE)
FEATURE_TOGGLE(toggle_false_color, Z63_FEATURE_FALSE_COLOR)
FEATURE_TOGGLE(toggle_gyro_gcsv, Z63_FEATURE_GYRO_GCSV)
FEATURE_TOGGLE(toggle_h265_quality, Z63_FEATURE_H265_QUALITY)
FEATURE_TOGGLE(toggle_ai_model_switch, Z63_FEATURE_AI_MODEL_SWITCH)
FEATURE_TOGGLE(toggle_nraw_tier, Z63_FEATURE_NRAW_TIER)
FEATURE_TOGGLE(toggle_paired_hdr, Z63_FEATURE_PAIRED_HDR)
FEATURE_TOGGLE(toggle_photo_presets, Z63_FEATURE_PHOTO_PRESETS)
FEATURE_TOGGLE(toggle_prores_ctrl, Z63_FEATURE_PRO_RES_CTRL)
FEATURE_TOGGLE(toggle_r3d_ne, Z63_FEATURE_R3D_NE)
FEATURE_TOGGLE(toggle_raw_quality, Z63_FEATURE_RAW_QUALITY)
FEATURE_TOGGLE(toggle_video_color_lut, Z63_FEATURE_VIDEO_COLOR_LUT)
FEATURE_TOGGLE(toggle_zh_font, Z63_FEATURE_ZH_FONT)
FEATURE_TOGGLE(toggle_raw_precapture, Z63_FEATURE_RAW_PRECAPTURE)
FEATURE_TOGGLE(toggle_wav_shutter, Z63_FEATURE_WAV_SHUTTER)
FEATURE_TOGGLE(toggle_nlog_nr, Z63_FEATURE_NLOG_NR)
FEATURE_TOGGLE(toggle_log_type, Z63_FEATURE_LOG_TYPE)
FEATURE_TOGGLE(toggle_view_assist, Z63_FEATURE_VIEW_ASSIST)
FEATURE_TOGGLE(toggle_desqueeze, Z63_FEATURE_DESQUEEZE)
FEATURE_TOGGLE(toggle_debug_bridge, Z63_FEATURE_DEBUG_BRIDGE)
FEATURE_TOGGLE(toggle_af_overlay, Z63_FEATURE_AF_SUBJECT_OVERLAY)
FEATURE_TOGGLE(toggle_pixel_shift, Z63_FEATURE_PIXEL_SHIFT)
FEATURE_TOGGLE(toggle_photo_tools, Z63_FEATURE_PHOTO_TOOLS)

/* Boot-time .wlm activation (startup journal FX_STARTUP_AUTO). The settings
 * worker writes S_<tag>.0/1 asynchronously; the change applies next boot. */
/* Journal status the pending toggle will produce; shown until the settings
 * worker has saved it, so the row updates as soon as the menu redraws. */
static _Atomic uint32_t modules_expect;

static uint32_t toggle_modules(void *context) {
    (void)context;
    FxZ63Menu *state = menu_state();
    if (!state || !state->owner) return 0u;
    uint32_t status = atomic_load_explicit(&state->owner->journal_status, memory_order_acquire);
    if (fx_z63_startup_settings_request(state->owner, FX_Z63_SETTINGS_TOGGLE) != FX_OK) return 0u;
    atomic_store_explicit(&modules_expect,
        status == FX_Z63_JOURNAL_ON || status == FX_Z63_JOURNAL_NEXT_ON ?
            (uint32_t)FX_Z63_JOURNAL_NEXT_OFF : (uint32_t)FX_Z63_JOURNAL_NEXT_ON,
        memory_order_release);
    return 1u;
}

static uint32_t modules_row_state(const FxZ63PortState *owner) {
    uint32_t status = atomic_load_explicit(&owner->journal_status, memory_order_acquire);
    uint32_t pending = atomic_load_explicit(&owner->settings, memory_order_acquire);
    uint32_t expect = atomic_load_explicit(&modules_expect, memory_order_acquire);
    if (expect && (pending == FX_Z63_SETTINGS_NEXT_ON || pending == FX_Z63_SETTINGS_NEXT_OFF ||
                   (pending & FX_Z63_SETTINGS_BUSY)))
        status = expect;
    switch (status) {
    case FX_Z63_JOURNAL_ON: return 0u;
    case FX_Z63_JOURNAL_NEXT_ON: return 1u;
    case FX_Z63_JOURNAL_OFF: return 2u;
    case FX_Z63_JOURNAL_NEXT_OFF: return 3u;
    case FX_Z63_JOURNAL_ABNORMAL: return 4u;
    default: return 5u;
    }
}

/* Rows a native module published through "z63.module.rows". The press only
 * counts; the module's own task does the work. */
#define MODULE_ROW_ACTION(n) \
    static uint32_t module_row_##n(void *context) { (void)context; fx_z63_module_row_press(n##u); return 1u; }
MODULE_ROW_ACTION(0)
MODULE_ROW_ACTION(1)
MODULE_ROW_ACTION(2)
MODULE_ROW_ACTION(3)
MODULE_ROW_ACTION(4)
MODULE_ROW_ACTION(5)
MODULE_ROW_ACTION(6)
MODULE_ROW_ACTION(7)
MODULE_ROW_ACTION(8)
MODULE_ROW_ACTION(9)
MODULE_ROW_ACTION(10)
MODULE_ROW_ACTION(11)
MODULE_ROW_ACTION(12)
MODULE_ROW_ACTION(13)
MODULE_ROW_ACTION(14)
MODULE_ROW_ACTION(15)
_Static_assert(FX_Z63_MODULE_ROWS_TOTAL == 16u, "one action per module row");
static const uintptr_t module_row_actions[FX_Z63_MODULE_ROWS_TOTAL] = {
    (uintptr_t)module_row_0, (uintptr_t)module_row_1, (uintptr_t)module_row_2, (uintptr_t)module_row_3,
    (uintptr_t)module_row_4, (uintptr_t)module_row_5, (uintptr_t)module_row_6, (uintptr_t)module_row_7,
    (uintptr_t)module_row_8, (uintptr_t)module_row_9, (uintptr_t)module_row_10, (uintptr_t)module_row_11,
    (uintptr_t)module_row_12, (uintptr_t)module_row_13, (uintptr_t)module_row_14, (uintptr_t)module_row_15,
};

static uintptr_t feature_toggle_action(uint32_t id_code) {
    switch (id_code) {
    case Z63_FEATURE_BATTERY_GUARD: return (uintptr_t)toggle_battery_guard;
    case Z63_FEATURE_CFGMENU: return (uintptr_t)toggle_cfgmenu;
    case Z63_FEATURE_COMPOSE: return (uintptr_t)toggle_compose;
    case Z63_FEATURE_FALSE_COLOR: return (uintptr_t)toggle_false_color;
    case Z63_FEATURE_GYRO_GCSV: return (uintptr_t)toggle_gyro_gcsv;
    case Z63_FEATURE_H265_QUALITY: return (uintptr_t)toggle_h265_quality;
    case Z63_FEATURE_AI_MODEL_SWITCH: return (uintptr_t)toggle_ai_model_switch;
    case Z63_FEATURE_NRAW_TIER: return (uintptr_t)toggle_nraw_tier;
    case Z63_FEATURE_PAIRED_HDR: return (uintptr_t)toggle_paired_hdr;
    case Z63_FEATURE_PHOTO_PRESETS: return (uintptr_t)toggle_photo_presets;
    case Z63_FEATURE_PRO_RES_CTRL: return (uintptr_t)toggle_prores_ctrl;
    case Z63_FEATURE_R3D_NE: return (uintptr_t)toggle_r3d_ne;
    case Z63_FEATURE_RAW_QUALITY: return (uintptr_t)toggle_raw_quality;
    case Z63_FEATURE_VIDEO_COLOR_LUT: return (uintptr_t)toggle_video_color_lut;
    case Z63_FEATURE_ZH_FONT: return (uintptr_t)toggle_zh_font;
    case Z63_FEATURE_RAW_PRECAPTURE: return (uintptr_t)toggle_raw_precapture;
    case Z63_FEATURE_WAV_SHUTTER: return (uintptr_t)toggle_wav_shutter;
    case Z63_FEATURE_NLOG_NR: return (uintptr_t)toggle_nlog_nr;
    case Z63_FEATURE_LOG_TYPE: return (uintptr_t)toggle_log_type;
    case Z63_FEATURE_VIEW_ASSIST: return (uintptr_t)toggle_view_assist;
    case Z63_FEATURE_DESQUEEZE: return (uintptr_t)toggle_desqueeze;
    case Z63_FEATURE_DEBUG_BRIDGE: return (uintptr_t)toggle_debug_bridge;
    case Z63_FEATURE_AF_SUBJECT_OVERLAY: return (uintptr_t)toggle_af_overlay;
    case Z63_FEATURE_PIXEL_SHIFT: return (uintptr_t)toggle_pixel_shift;
    case Z63_FEATURE_PHOTO_TOOLS: return (uintptr_t)toggle_photo_tools;
    case Z63_FEATURE_THEME: return (uintptr_t)toggle_theme;
    case Z63_FEATURE_CARD_CLEANUP: return (uintptr_t)toggle_card_cleanup;
    case Z63_FEATURE_VIDEO_ORIENT: return (uintptr_t)toggle_video_orient;
    case Z63_FEATURE_HANDHELD_GUIDE: return (uintptr_t)toggle_handheld_guide;
    default: return 0u;
    }
}

static uint32_t ext_row_select(void *context) {
    (void)context;
    FxZ63Menu *state = menu_state();
    if (!state || !state->owner) return 0u;
    FxNativePage *page = setup();
    if (!page) return 0u;
    uint32_t idx = fx_native_page_row_index(page);
    if (idx < STOCK_ROWS + 1u) return 0u;
    uint32_t ext_idx = idx - (STOCK_ROWS + 1u);
    if (ext_idx >= state->ext_count) return 0u;
    FxZ63NativeExtRow *slot = state->ext_handles[ext_idx];
    if (!slot) return 0u;
    return fx_z63_fenestra_gate_dispatch(state->owner, slot, 1u, 0u) == Z63_GATE_OK ? 1u : 0u;
}

static uint32_t append_u16(uint16_t *dst, uint32_t cap, uint32_t pos, const uint16_t *src) {
    while (src && *src && pos + 1u < cap)
        dst[pos++] = *src++;
    dst[pos] = 0u;
    return pos;
}

static uint32_t append_u32(uint16_t *dst, uint32_t cap, uint32_t pos, uint32_t val) {
    char digits[12];
    uint32_t dlen = 0u;
    if (val == 0u) {
        digits[dlen++] = '0';
    } else {
        while (val > 0u && dlen < sizeof(digits)) {
            digits[dlen++] = (char)('0' + (val % 10u));
            val /= 10u;
        }
    }
    while (dlen > 0u && pos + 1u < cap)
        dst[pos++] = (uint16_t)(uint8_t)digits[--dlen];
    dst[pos] = 0u;
    return pos;
}

static uint32_t popcount32(uint32_t mask) {
    uint32_t n = 0u;
    while (mask) {
        n += mask & 1u;
        mask >>= 1;
    }
    return n;
}

static uint32_t visible_feature_mask(const z63_fenestra_adapter_t *adapter)
{
    uint32_t mask = 0u;
    if (!adapter) return 0u;
    for (uint32_t i = 0u; i < adapter->gate.count && i < Z63_GATE_MAX_FEATURES; ++i) {
        const z63_extension_entry_t *entry = &adapter->gate.entries[i];
        if (entry->registered &&
            (entry->desc.flags & Z63_EXT_FLAG_HIDDEN) == 0u)
            mask |= UINT32_C(1) << i;
    }
    return mask;
}

static void sync_setup_rows(FxZ63Menu *state) {
    if (!state || !state->owner || !state->donor_row) return;
    FxZ63NativeExtRow *visible[Z63_GATE_MAX_FEATURES];
    uint32_t count = 0u;
    for (uint32_t i = 0u; i < Z63_GATE_MAX_FEATURES; ++i) {
        FxZ63NativeExtRow *slot = &state->owner->ext_rows[i];
        slot->setup_bound = 0u;
        if (slot->in_use && slot->visible &&
            (slot->desc.flags & Z63_EXT_FLAG_HIDDEN) == 0u &&
            slot->desc.native_area == Z63_MENU_AREA_SETUP &&
            slot->desc.native_page == SETUP_PAGE) {
            visible[count++] = slot;
        }
    }
    /* Sort Setup-projected extension rows stably by native_order. */
    for (uint32_t i = 1u; i < count; ++i) {
        FxZ63NativeExtRow *key = visible[i];
        uint32_t j = i;
        while (j > 0u && visible[j - 1u]->desc.native_order > key->desc.native_order) {
            visible[j] = visible[j - 1u];
            --j;
        }
        visible[j] = key;
    }
    for (uint32_t i = 0u; i < count; ++i) {
        uint32_t row_idx = STOCK_ROWS + 1u + i;
        FxZ63NativeExtRow *slot = visible[i];
        state->rows[row_idx] = *state->donor_row;
        state->rows[row_idx].word[0] = slot->dense_text_id;
        state->rows[row_idx].word[2] = 65535u;
        state->rows[row_idx].word[6] = slot->desc.row_id;
        /* 界面风格, 清理存储卡 and 手持引导 open their own pages; other rows act in place. */
        uint32_t own = slot->desc.id_code == Z63_FEATURE_THEME ? THEME_PAGE
                     : slot->desc.id_code == Z63_FEATURE_CARD_CLEANUP ? CLEANUP_PAGE
                     : slot->desc.id_code == Z63_FEATURE_HANDHELD_GUIDE ? GUIDE_PAGE : 0u;
        if (fx_native_menu_link(state->ext_events[i], state->navigation,
                                state->nav_terminal, state->select_events,
                                own ? (uintptr_t)handled : (uintptr_t)ext_row_select,
                                own ? own : SETUP_PAGE) == FX_OK) {
            state->events[row_idx] = (uintptr_t)state->ext_events[i];
            slot->setup_bound = 1u;
        }
        state->ext_handles[i] = slot;
    }
    for (uint32_t i = count; i < Z63_GATE_MAX_FEATURES; ++i) {
        state->ext_handles[i] = 0;
        state->events[STOCK_ROWS + 1u + i] = 0u;
    }
    state->ext_count = count;
    __atomic_store_n(&state->descriptor.count, (uint16_t)(STOCK_ROWS + 1u + count), __ATOMIC_RELEASE);
}

void fx_z63_menu_sync_projection(FxZ63PortState *owner) {
    if (!owner) return;
    FxZ63Menu *state = (FxZ63Menu *)atomic_load_explicit(&owner->menu, memory_order_acquire);
    if (state) {
        sync_setup_rows(state);
        (void)sync_layouts(state);
    }
}

void fx_z63_menu_sync_setup(FxZ63PortState *owner) {
    fx_z63_menu_sync_projection(owner);
}

static int ext_slot_index(const FxZ63PortState *port, const void *handle) {
    if (!port || !handle) return -1;
    for (uint32_t i = 0u; i < Z63_GATE_MAX_FEATURES; ++i) {
        if (&port->ext_rows[i] == (const FxZ63NativeExtRow *)handle)
            return (int)i;
    }
    return -1;
}

int fx_z63_menu_ext_register(void *ctx, const z63_extension_desc_t *desc, void **out_handle) {
    FxZ63PortState *port = (FxZ63PortState *)ctx;
    if (!port || !desc || !out_handle)
        return Z63_GATE_ERR_INVALID;
    *out_handle = 0;
    for (uint32_t i = 0u; i < Z63_GATE_MAX_FEATURES; ++i) {
        if (!port->ext_rows[i].in_use) {
            memset(&port->ext_rows[i], 0, sizeof(port->ext_rows[i]));
            port->ext_rows[i].desc = *desc;
            port->ext_rows[i].in_use = 1u;
            port->ext_rows[i].visible = 0u;
            port->ext_rows[i].dense_text_id = EXT_TEXT_BASE + i;
            *out_handle = &port->ext_rows[i];
            return Z63_GATE_OK;
        }
    }
    return Z63_GATE_ERR_FULL;
}

int fx_z63_menu_ext_show(void *ctx, void *handle, int visible) {
    FxZ63PortState *port = (FxZ63PortState *)ctx;
    int idx = ext_slot_index(port, handle);
    if (idx < 0 || !port->ext_rows[idx].in_use)
        return Z63_GATE_ERR_MENU;
    port->ext_rows[idx].visible = visible ? 1u : 0u;
    fx_z63_menu_sync_setup(port);
    return Z63_GATE_OK;
}

int fx_z63_menu_ext_unregister(void *ctx, void *handle) {
    FxZ63PortState *port = (FxZ63PortState *)ctx;
    int idx = ext_slot_index(port, handle);
    if (idx < 0 || !port->ext_rows[idx].in_use)
        return Z63_GATE_ERR_MENU;
    memset(&port->ext_rows[idx], 0, sizeof(port->ext_rows[idx]));
    fx_z63_menu_sync_setup(port);
    return Z63_GATE_OK;
}

int fx_z63_menu_ext_event(void *ctx, void *handle, uint32_t event, uint32_t value) {
    FxZ63PortState *port = (FxZ63PortState *)ctx;
    int idx = ext_slot_index(port, handle);
    if (idx < 0 || !port->ext_rows[idx].in_use || !port->ext_rows[idx].visible)
        return Z63_GATE_ERR_GATED;
    port->ext_rows[idx].event_count++;
    port->ext_rows[idx].last_event = event;
    port->ext_rows[idx].last_value = value;
    return Z63_GATE_OK;
}

static uint32_t h265_current(const FxZ63Menu *state) {
    uint32_t tier = 0u;
    if (fx_z63_item51_h265_tier(state->owner, &tier)) return tier;
#ifdef FX_Z63_H265_QUALITY
    uint32_t packed = atomic_load_explicit(&state->owner->h265.state, memory_order_acquire);
    if (fx_z63_h265_state_active(packed)) return fx_z63_h265_state_tier(packed);
#endif
    return Z63_H265_TIER_100;
}

static uint32_t nraw_current(const FxZ63Menu *state) {
    uint32_t tier = 0u;
    if (fx_z63_item51_nraw_tier(state->owner, &tier)) return tier;
    if (atomic_load_explicit(&state->owner->nraw.bound, memory_order_acquire)) {
        tier = atomic_load_explicit(&state->owner->nraw.tier, memory_order_acquire);
        if (tier <= FX_Z63_NRAW_HIGH) return tier;
    }
    return FX_Z63_NRAW_HIGH;
}

static int build_category_menu(FxZ63Menu *state, FxNativeMenu *menu,
                               uint32_t page_id, uint32_t title_text,
                               uint32_t category,
                               const uintptr_t callbacks[5]) {
    if (!state || !menu || !state->owner || !callbacks) return 0;
    FxNativeEntry entries[Z63_GATE_MAX_FEATURES + 2u + FX_Z63_MODULE_ROWS_TOTAL];
    const z63_extension_gate_t *gate = &state->owner->fenestra_adapter.gate;
    uint32_t count = 0u;
    for (uint32_t i = 0u; i < gate->count && i < Z63_GATE_MAX_FEATURES; ++i) {
        const z63_extension_entry_t *entry = &gate->entries[i];
        if (!entry->registered || entry->desc.category != category ||
            (entry->desc.flags & Z63_EXT_FLAG_HIDDEN) != 0u)
            continue;
        uintptr_t action = feature_toggle_action(entry->desc.id_code);
        if (!action) continue;
        entries[count].text = CAT_ROW_TEXT_BASE + i;
        entries[count].row = 0x7fa0u + i;
        entries[count].submenu = 0u;
        entries[count].value = 0u;
        entries[count].action = action;
        entries[count].next = page_id;
        ++count;
    }
    entries[count].text = BACK_TEXT;
    entries[count].row = 0x7fffu;
    entries[count].submenu = 0u;
    entries[count].value = 0u;
    entries[count].action = (uintptr_t)handled;
    entries[count].next = FENESTRA_PAGE;
    ++count;
    const FxNativeMenuProfile profile = {
        setup(), state->donor_row, state->navigation, state->nav_terminal,
        0x2abu, {state->select_events[0], state->select_events[1],
                 state->select_events[2], state->select_events[3]},
        0x712u, FENESTRA_PAGE,
    };
    return fx_native_menu_build(menu, &profile, page_id, title_text,
                                entries, count, callbacks) == FX_OK;
}

static int build_entries(FxZ63Menu *state, FxNativeMenu *menu, uint32_t page_id, uint32_t title_text,
                         FxNativeEntry *entries, uint32_t count, uint64_t back) {
    const FxNativeMenuProfile profile = {
        setup(), state->donor_row, state->navigation, state->nav_terminal,
        0x2abu, {state->select_events[0], state->select_events[1],
                 state->select_events[2], state->select_events[3]},
        0x712u, back,
    };
    return fx_native_menu_build(menu, &profile, page_id, title_text,
                                entries, count, state->page_callbacks) == FX_OK;
}

/* Fenestra > External modules: the switch, then one row per module that
 * opens the module's own page. */
static int build_modules_menu(FxZ63Menu *state, FxNativeMenu *menu) {
    FxNativeEntry entries[FX_Z63_MODULE_ROW_OWNERS + 2u];
    uint32_t first[FX_Z63_MODULE_ROW_OWNERS], rows[FX_Z63_MODULE_ROW_OWNERS];
    uint32_t modules = fx_z63_module_owners(first, rows), count = 0u;
    entries[count++] = (FxNativeEntry){MODULES_ROW_TEXT, 0x7fe0u, 0u, 0u, (uintptr_t)toggle_modules, MODULES_PAGE};
    for (uint32_t k = 0u; k < modules && k < FX_Z63_MODULE_ROW_OWNERS; ++k)
        entries[count++] = (FxNativeEntry){MODULE_TITLE_TEXT_BASE + k, 0x7fd0u + k, 0u, 0u,
                                           (uintptr_t)handled, MODULE_PAGE_BASE + k};
    entries[count++] = (FxNativeEntry){BACK_TEXT, 0x7fdfu, 0u, 0u, (uintptr_t)handled, FENESTRA_PAGE};
    memset(menu, 0, sizeof(*menu));
    return build_entries(state, menu, MODULES_PAGE, MODULES_TITLE_TEXT, entries, count, FENESTRA_PAGE);
}

/* Module k's page: its rows, then Back to the list (only Back once the module is gone). */
static int build_module_menu(FxZ63Menu *state, FxNativeMenu *menu, uint32_t k) {
    FxNativeEntry entries[FX_Z63_MODULE_ROWS_MAX + 1u];
    uint32_t first[FX_Z63_MODULE_ROW_OWNERS], rows[FX_Z63_MODULE_ROW_OWNERS];
    uint32_t modules = fx_z63_module_owners(first, rows), count = 0u;
    for (uint32_t i = 0u; k < modules && i < rows[k] && i < FX_Z63_MODULE_ROWS_MAX; ++i) {
        uint32_t row = first[k] + i;
        entries[count++] = (FxNativeEntry){MODULE_ROW_TEXT_BASE + row, 0x7fe1u + row, 0u, 0u,
                                           module_row_actions[row], MODULE_PAGE_BASE + k};
    }
    entries[count++] = (FxNativeEntry){BACK_TEXT, 0x7fcfu, 0u, 0u, (uintptr_t)handled, MODULES_PAGE};
    memset(menu, 0, sizeof(*menu));
    return build_entries(state, menu, MODULE_PAGE_BASE + k, MODULE_TITLE_TEXT_BASE + k, entries, count, MODULES_PAGE);
}

/* A page built for the current module generation, never rebuilding the buffer
 * the firmware was handed last (it may still be on screen). */
static FxNativePage *modules_page_lookup(FxZ63Menu *state, uint32_t page) {
    uint32_t generation = fx_z63_module_rows_generation() + 1u;
    if (!generation) generation = 1u;
    if (page == MODULES_PAGE) {
        for (uint32_t b = 0u; b < 2u; ++b)
            if (state->modules_built[b] == generation) {
                state->modules_returned = &state->modules_menu[b];
                return &state->modules_menu[b].page;
            }
        uint32_t b = state->modules_returned == &state->modules_menu[0] ? 1u : 0u;
        state->modules_built[b] = 0u;
        if (!build_modules_menu(state, &state->modules_menu[b]))
            return state->modules_returned ? &state->modules_returned->page : 0;
        state->modules_built[b] = generation;
        state->modules_returned = &state->modules_menu[b];
        return &state->modules_menu[b].page;
    }
    for (uint32_t b = 0u; b < 2u; ++b)
        if (state->module_page[b] == page && state->module_built[b] == generation) {
            state->module_returned = &state->module_menu[b];
            return &state->module_menu[b].page;
        }
    uint32_t b = state->module_returned == &state->module_menu[0] ? 1u : 0u;
    state->module_built[b] = 0u;
    if (!build_module_menu(state, &state->module_menu[b], page - MODULE_PAGE_BASE))
        return state->module_returned ? &state->module_returned->page : 0;
    state->module_page[b] = page;
    state->module_built[b] = generation;
    state->module_returned = &state->module_menu[b];
    return &state->module_menu[b].page;
}

/* Setup > 界面风格: one row per theme, the original look, read the folder
 * again, the status, Back. A choice goes to the theme worker (it applies
 * and saves it) and returns to Setup; the page shows the result when it is
 * opened again. */
#define THEME_PICK(k) \
    static uint32_t theme_pick_##k(void *context) { \
        (void)context; fx_z63_theme_request(k##u); return 1u; \
    }
THEME_PICK(0) THEME_PICK(1) THEME_PICK(2) THEME_PICK(3) THEME_PICK(4) THEME_PICK(5)
THEME_PICK(6) THEME_PICK(7) THEME_PICK(8) THEME_PICK(9) THEME_PICK(10) THEME_PICK(11)
THEME_PICK(12) THEME_PICK(13) THEME_PICK(14) THEME_PICK(15)
static const uintptr_t theme_picks[FX_Z63_THEME_MAX] = {
    (uintptr_t)theme_pick_0, (uintptr_t)theme_pick_1, (uintptr_t)theme_pick_2, (uintptr_t)theme_pick_3,
    (uintptr_t)theme_pick_4, (uintptr_t)theme_pick_5, (uintptr_t)theme_pick_6, (uintptr_t)theme_pick_7,
    (uintptr_t)theme_pick_8, (uintptr_t)theme_pick_9, (uintptr_t)theme_pick_10, (uintptr_t)theme_pick_11,
    (uintptr_t)theme_pick_12, (uintptr_t)theme_pick_13, (uintptr_t)theme_pick_14, (uintptr_t)theme_pick_15,
};
_Static_assert(FX_Z63_THEME_MAX == 16u, "one action per theme row");
static uint32_t theme_pick_original(void *context) {
    (void)context;
    fx_z63_theme_request(fx_z63_theme_count());
    return 1u;
}
static uint32_t theme_reload(void *context) {
    (void)context;
    fx_z63_theme_request(FX_Z63_THEME_RELOAD);
    return 1u;
}

static int build_theme_menu(FxZ63Menu *state, FxNativeMenu *menu) {
    FxNativeEntry entries[FX_Z63_THEME_MAX + 4u];
    uint32_t count = 0u, n = fx_z63_theme_count();
    for (uint32_t k = 0u; k < n && k < FX_Z63_THEME_MAX; ++k)
        entries[count++] = (FxNativeEntry){THEME_ROW_TEXT + k, 0x7f00u + k, 0u, 0u, theme_picks[k], SETUP_PAGE};
    entries[count++] = (FxNativeEntry){THEME_ORIG_TEXT, 0x7f10u, 0u, 0u, (uintptr_t)theme_pick_original, SETUP_PAGE};
    entries[count++] = (FxNativeEntry){THEME_RELOAD_TEXT, 0x7f11u, 0u, 0u, (uintptr_t)theme_reload, SETUP_PAGE};
    entries[count++] = (FxNativeEntry){THEME_STATUS_TEXT, 0x7f12u, 0u, 0u, (uintptr_t)handled, THEME_PAGE};
    entries[count++] = (FxNativeEntry){BACK_TEXT, 0x7f13u, 0u, 0u, (uintptr_t)handled, SETUP_PAGE};
    memset(menu, 0, sizeof(*menu));
    return build_entries(state, menu, THEME_PAGE, THEME_TITLE_TEXT, entries, count, SETUP_PAGE);
}

static FxNativePage *theme_page_lookup(FxZ63Menu *state) {
    uint32_t generation = fx_z63_theme_generation() + 1u;
    if (!generation) generation = 1u;
    for (uint32_t b = 0u; b < 2u; ++b)
        if (state->theme_built[b] == generation) {
            state->theme_returned = &state->theme_menu[b];
            return &state->theme_menu[b].page;
        }
    uint32_t b = state->theme_returned == &state->theme_menu[0] ? 1u : 0u;
    state->theme_built[b] = 0u;
    if (!build_theme_menu(state, &state->theme_menu[b]))
        return state->theme_returned ? &state->theme_returned->page : 0;
    state->theme_built[b] = generation;
    state->theme_returned = &state->theme_menu[b];
    return &state->theme_menu[b].page;
}

/* Setup > 清理存储卡. Count and delete wait up to ~3 s for the worker, so
 * a small card shows its result when the page redraws after the press. */
static uint32_t cleanup_target_press(void *context) {
    (void)context; fx_z63_cleanup_next_target(); return 1u;
}
static uint32_t cleanup_count_press(void *context) {
    (void)context; fx_z63_cleanup_count(3000u); return 1u;
}
static uint32_t cleanup_delete_press(void *context) {
    (void)context; fx_z63_cleanup_delete_press(3000u); return 1u;
}

static FxNativePage *cleanup_page_lookup(FxZ63Menu *state) {
    if (state->cleanup_built) return &state->cleanup_menu.page;
    FxNativeEntry entries[] = {
        {CLEANUP_TARGET_TEXT, 0x7f20u, 0u, 0u, (uintptr_t)cleanup_target_press, CLEANUP_PAGE},
        {CLEANUP_COUNT_TEXT, 0x7f21u, 0u, 0u, (uintptr_t)cleanup_count_press, CLEANUP_PAGE},
        {CLEANUP_DELETE_TEXT, 0x7f22u, 0u, 0u, (uintptr_t)cleanup_delete_press, CLEANUP_PAGE},
        {CLEANUP_KEEP_TEXT, 0x7f23u, 0u, 0u, (uintptr_t)handled, CLEANUP_PAGE},
        {BACK_TEXT, 0x7f24u, 0u, 0u, (uintptr_t)handled, SETUP_PAGE},
    };
    memset(&state->cleanup_menu, 0, sizeof(state->cleanup_menu));
    if (!build_entries(state, &state->cleanup_menu, CLEANUP_PAGE, CLEANUP_TITLE_TEXT, entries,
                       (uint32_t)(sizeof(entries) / sizeof(entries[0])), SETUP_PAGE))
        return 0;
    state->cleanup_built = 1u;
    return &state->cleanup_menu.page;
}

/* Setup > 手持引导. Presses wait up to ~4 s for the worker (switching the
 * stabiliser chip takes a moment), so the page redraws with the result. */
static uint32_t guide_toggle_press(void *context) {
    (void)context; fx_z63_guide_press_toggle(4000u); return 1u;
}
static uint32_t guide_ps_press(void *context) {
    (void)context; fx_z63_guide_press_ps(4000u); return 1u;
}
static uint32_t guide_save_press(void *context) {
    (void)context; fx_z63_guide_press_save(4000u); return 1u;
}

static FxNativePage *guide_page_lookup(FxZ63Menu *state) {
    if (state->guide_built) return &state->guide_menu.page;
    FxNativeEntry entries[] = {
        {GUIDE_ONOFF_TEXT, 0x7f25u, 0u, 0u, (uintptr_t)guide_toggle_press, GUIDE_PAGE},
        {GUIDE_PS_TEXT, 0x7f26u, 0u, 0u, (uintptr_t)guide_ps_press, GUIDE_PAGE},
        {GUIDE_SAVE_TEXT, 0x7f27u, 0u, 0u, (uintptr_t)guide_save_press, GUIDE_PAGE},
        {GUIDE_STATUS_TEXT, 0x7f28u, 0u, 0u, (uintptr_t)handled, GUIDE_PAGE},
        {BACK_TEXT, 0x7f29u, 0u, 0u, (uintptr_t)handled, SETUP_PAGE},
    };
    memset(&state->guide_menu, 0, sizeof(state->guide_menu));
    if (!build_entries(state, &state->guide_menu, GUIDE_PAGE, GUIDE_TITLE_TEXT, entries,
                       (uint32_t)(sizeof(entries) / sizeof(entries[0])), SETUP_PAGE))
        return 0;
    state->guide_built = 1u;
    return &state->guide_menu.page;
}

static int modules_page(uint32_t page) {
    return page == MODULES_PAGE || (page >= MODULE_PAGE_BASE && page < MODULE_PAGE_BASE + FX_Z63_MODULE_ROW_OWNERS);
}

/* Rebuild the System page into the buffer the firmware does not hold, and
 * record the module-rows generation only once a build has succeeded. */
static void refresh_system_menu(FxZ63Menu *state) {
    uint32_t generation = fx_z63_module_rows_generation();
    if (state->system_rows_generation == generation) return;
    FxNativeMenu *spare = state->system_current == &state->system_menu
                              ? &state->system_spare : &state->system_menu;
    if (spare == state->system_returned) return;   /* still on screen: next lookup */
    uintptr_t callbacks[5];
    memcpy(callbacks, state->system_current->callbacks, sizeof(callbacks));
    memset(spare, 0, sizeof(*spare));
    if (!build_category_menu(state, spare, SYSTEM_CATEGORY_PAGE,
                             CAT_SYSTEM_TITLE_TEXT, Z63_CATEGORY_SYSTEM, callbacks))
        return;
    state->system_current = spare;
    state->system_rows_generation = generation;
}

static uint32_t nlog_nr_current(const FxZ63Menu *state) {
    uint32_t level = FX_Z63_NLOG_NR_OFF;
    (void)fx_z63_item51_nlog_nr(state->owner, &level);
    return level < FX_Z63_NLOG_NR_COUNT ? level : FX_Z63_NLOG_NR_OFF;
}

static uint32_t log_current(const FxZ63Menu *state) {
    uint32_t type = FX_Z63_LOG_NLOG;
    (void)fx_z63_item51_log_type(state->owner, &type);
    return type < FX_Z63_LOG_COUNT ? type : FX_Z63_LOG_NLOG;
}

static uint32_t va_current(const FxZ63Menu *state) {
    uint32_t enabled = FX_Z63_VIEW_ASSIST_OFF;
    (void)fx_z63_item51_view_assist(state->owner, &enabled);
    return enabled < FX_Z63_VIEW_ASSIST_COUNT ? enabled : FX_Z63_VIEW_ASSIST_OFF;
}

static int sync_layouts(FxZ63Menu *state) {
    if (!state || !state->owner)
        return 0;
    uint32_t feature_mask = 0u;
    if (fx_z63_fenestra_feature_allowed(state->owner, "nraw_tier"))
        feature_mask |= FX_Z63_VIDEO_FEATURE_NRAW;
    if (fx_z63_fenestra_feature_allowed(state->owner, "h265_quality"))
        feature_mask |= FX_Z63_VIDEO_FEATURE_H265;
    if (fx_z63_fenestra_feature_allowed(state->owner, "desqueeze"))
        feature_mask |= FX_Z63_VIDEO_FEATURE_DESQ;
    if (fx_z63_fenestra_feature_allowed(state->owner, "item51.nlog_nr"))
        feature_mask |= FX_Z63_VIDEO_FEATURE_NLOG_NR;
    if (fx_z63_video_orient_allowed(state->owner) &&
        fx_z63_video_orient_state() == FX_Z63_VO_INSTALLED)
        feature_mask |= FX_Z63_VIDEO_FEATURE_ORIENT;
    const int enable_va =
        fx_z63_fenestra_feature_allowed(state->owner, "item51.view_assist") != 0;
    const int enable_bl =
        state->bl_installed && fx_z63_item51_master(&state->owner->item51);
    const uint32_t combined = feature_mask |
                              (enable_va ? UINT32_C(0x100) : 0u) |
                              (enable_bl ? UINT32_C(0x200) : 0u);
    if (state->layout_mask == combined)
        return 1;
    if (state->video_installed && state->stock_video_rows && state->stock_video_events) {
        FxZ63VideoLayout video_layout = {
            .nraw_row = 0x7f40u, .h265_row = 0x7f41u,
            .desq_row = 0x7f42u,
            .nraw_text = NRAW_ROW_TEXT, .h265_text = H265_ROW_TEXT,
            .desq_text = DESQ_ROW_TEXT,
            .terminal = 0x3f2u, .nraw_page = NRAW_OPTION_PAGE,
            .h265_page = H265_OPTION_PAGE, .desq_page = DESQ_OPTION_PAGE,
            .nlog_nr_page = NLONR_OPTION_PAGE,
            .orient_row = 0x7f45u, .orient_text = ORIENT_ROW_TEXT,
            .orient_page = ORIENT_OPTION_PAGE,
            .action = (uintptr_t)handled,
            .enable_nlog_nr = (feature_mask & FX_Z63_VIDEO_FEATURE_NLOG_NR) != 0u,
        };
        uint32_t row_count = 0u;
        if (fx_z63_video_layout_filtered(state->video_rows, state->video_events,
                                         state->row_handlers, state->stock_video_rows,
                                         state->stock_video_events, FX_Z63_VIDEO_STOCK_ROWS,
                                         &video_layout, feature_mask, &row_count) != FX_OK)
            return 0;
        state->video_descriptor.rows = (uintptr_t)state->video_rows;
        state->video_descriptor.events = (uintptr_t)state->video_events;
        state->video_descriptor.count = (uint16_t)row_count;
        state->video_row_count = row_count;
        state->video_feature_mask = feature_mask;
    }
    if (state->monitor_installed && state->stock_monitor_rows && state->stock_monitor_events) {
        FxZ63MonitorLayout monitor_layout = {
            .row = MONITOR_VIEW_ASSIST_ROW,
            .terminal = 0x3f2u,
            .page = VA_OPTION_PAGE,
            .action = (uintptr_t)handled,
            .enabled = enable_va,
        };
        if (fx_z63_monitor_layout(state->monitor_events,
                                  state->row_handlers[FX_Z63_HANDLER_VIEW_ASSIST],
                                  state->stock_monitor_events,
                                  &monitor_layout) != FX_OK)
            return 0;
        if (enable_bl) {
            FxNativeRow *bl_row = &state->monitor_rows[MONITOR_BL_ROW];
            *bl_row = state->stock_monitor_rows[MONITOR_BL_ROW];
            bl_row->word[0] = BL_ROW_TEXT;
            bl_row->word[2] = 65535u;
            bl_row->word[4] = (bl_row->word[4] & ~UINT32_C(0x221d)) | UINT32_C(0x40);
            bl_row->word[5] = 0xffffu;
            bl_row->word[6] = MONITOR_BL_ROW_ID;
            state->monitor_events[MONITOR_BL_ROW] = (uintptr_t)state->bl_handlers;
        } else {
            state->monitor_rows[MONITOR_BL_ROW] = state->stock_monitor_rows[MONITOR_BL_ROW];
            state->monitor_events[MONITOR_BL_ROW] = state->stock_monitor_events[MONITOR_BL_ROW];
        }
        state->monitor_feature_mask = enable_va ? 1u : 0u;
    }
    if (atomic_load_explicit(&state->ready, memory_order_acquire) &&
        fx_z63_item51_master(&state->owner->item51) &&
        !state->owner->item51.imenu_ready)
        fx_z63_imenu_prepare(state->owner);
    state->layout_mask = combined;
    return 1;
}

static int install_blacklevel_menu(FxZ63Menu *state, const FxNativeEvent *row29,
                                   const uintptr_t callbacks[5]) {
    if (!state || !callbacks || !state->monitor_installed || !state->stock_monitor_rows ||
        !state->stock_monitor_events || !row29)
        return 1;
    if (state->stock_monitor_rows[MONITOR_BL_ROW].word[6] != MONITOR_BL_ROW_ID ||
        state->stock_monitor_events[MONITOR_BL_ROW] != (uintptr_t)row29 ||
        row29[BL_EVENT_COUNT - 1u].event != UINT64_C(0x3f2))
        return 1;
    memcpy(state->bl_handlers, row29, sizeof(state->bl_handlers));
    uint32_t rewrites = 0u;
    for (uint32_t i = 0u; i < BL_EVENT_COUNT; ++i) {
        uint32_t event = (uint32_t)state->bl_handlers[i].event & 65535u;
        for (uint32_t k = 0u; k < 4u; ++k) {
            if (event == state->select_events[k]) {
                state->bl_handlers[i].callback = (uintptr_t)handled;
                state->bl_handlers[i].condition = 0u;
                state->bl_handlers[i].next = BL_OPTION_PAGE;
                ++rewrites;
            }
        }
    }
    if (rewrites != 4u ||
        state->bl_handlers[BL_EVENT_COUNT - 1u].event != UINT64_C(0x3f2))
        return 0;

    const FxNativeMenuProfile option_profile = {
        &state->monitor_page, &state->monitor_rows[MONITOR_BL_ROW], state->navigation,
        0x3f2u, 0x2abu, {state->select_events[0], state->select_events[1],
                         state->select_events[2], state->select_events[3]},
        0x712u, MONITOR_PAGE,
    };
    const FxNativeEntry entries[] = {
        {BL_OFF_TEXT, 0x7e60u, 0u, 0u, (uintptr_t)select_blacklevel_off, BL_OPTION_PAGE},
        {BL_ON_TEXT, 0x7e61u, 0u, 0u, (uintptr_t)select_blacklevel_on, BL_OPTION_PAGE},
        {BACK_TEXT, 0x7e6fu, 0u, 0u, (uintptr_t)handled, MONITOR_PAGE},
    };
    if (fx_native_menu_build(&state->bl_menu, &option_profile, BL_OPTION_PAGE,
                             BL_TITLE_TEXT, entries,
                             (uint32_t)(sizeof(entries) / sizeof(*entries)),
                             callbacks) != FX_OK)
        return 0;
    state->bl_installed = 1u;
    return 1;
}

static int monitor_page_active(const void *window) {
    FxZ63Menu *state = menu_state();
    if (!state || !state->monitor_installed || !state->bl_installed || !window ||
        !fx_z63_item51_master(&state->owner->item51))
        return 0;
    return *(const uintptr_t *)((const uint8_t *)window + 0x50u) ==
           (uintptr_t)&state->monitor_descriptor;
}

uint64_t fx_z63_bl_menu_row_show(uint64_t window, uint32_t index, uint32_t state) {
    if (monitor_page_active((const void *)(uintptr_t)window) && index < MONITOR_STOCK_ROWS)
        state = 0u;
    return fx_z63_bl_stock_row_state(window, index, state);
}

void *fx_z63_bl_menu_row_value(uint64_t window, uint32_t id, uint32_t widget) {
    if (monitor_page_active((const void *)(uintptr_t)window) &&
        id == MONITOR_BL_ROW_ID && widget == UINT32_C(0x4dc0))
        return 0;
    return fx_z63_bl_stock_row_value(window, id, widget);
}

void fx_z63_bl_menu_offset(uint32_t group, uint32_t offset) {
    FxZ63PortState *port = fx_z63_port_state();
    if (port && fx_z63_item51_master(&port->item51) &&
        group == 3u && offset == 2u)
        offset = 1u;
    fx_z63_bl_stock_cs_offset(group, offset);
}

uint32_t fx_z63_bl_menu_addable(uint32_t code) {
    FxZ63PortState *port = fx_z63_port_state();
    if (port && fx_z63_item51_master(&port->item51) && code == UINT32_C(0x4033))
        return 0u;
    return fx_z63_bl_stock_addable(code);
}

static uint32_t prores_current(const FxZ63Menu *state) {
    uint32_t grade = 0u, readable = 0u, writable = 0u;
    if (state && fx_z63_prores_read(state->owner, &grade, &readable, &writable, 0u, 1) &&
        readable)
        return grade & 3u;
    return FX_Z63_PRO_RES_HQ;
}

/* The camera UI is up once Setup is the stock page and the font and text
 * attribute roots exist (the same things the menu install needs). */
int fx_z63_menu_ui_up(void) {
    const FxNativePage *page = setup();
    const uintptr_t *attributes = (const uintptr_t *)atomic_load_explicit(
        attribute_root_slot(), memory_order_acquire);
    return page && (page->identity >> 16) == SETUP_PAGE &&
           atomic_load_explicit(font_root_slot(), memory_order_acquire) &&
           attributes && attributes[1];
}

void fx_z63_menu_install(FxZ63PortState *owner) {
    if (!owner || atomic_load_explicit(&owner->menu, memory_order_acquire))
        return;
    FxNativePage *page = setup();
    uintptr_t stock_addr = stock_descriptor_addr();
    if ((page->identity >> 16) != SETUP_PAGE ||
        atomic_load_explicit(descriptor(), memory_order_acquire) != stock_addr)
        return;
    const FxNativeDescriptor *stock = (const FxNativeDescriptor *)stock_addr;
    if (!stock_descriptor_valid(stock))
        return;
    const FxNativeRow *rows = (const FxNativeRow *)stock->rows;
    const FxNativeEvent *navigation = stock_navigation();
    if (rows[DONOR_ROW].word[0] != 912u || navigation[55].event != 0x3f2u)
        return;
    _Atomic uintptr_t *font_root = font_root_slot();
    _Atomic uintptr_t *attribute_root = attribute_root_slot();
    const uint8_t *fonts = (const uint8_t *)atomic_load_explicit(font_root, memory_order_acquire);
    const uintptr_t *attributes = (const uintptr_t *)atomic_load_explicit(attribute_root, memory_order_acquire);
    const FxNativePage *video = 0;
    const FxNativeDescriptor *video_descriptor = 0;
    const FxNativeRow *video_rows = 0;
    const uintptr_t *video_events = 0;
    const FxNativePage *sound = 0;
    const FxNativeDescriptor *sound_descriptor = 0;
    const FxNativeRow *sound_rows = 0;
    const uintptr_t *sound_events = 0;
    const FxNativePage *monitor = 0;
    const FxNativeDescriptor *monitor_descriptor = 0;
    const FxNativeRow *monitor_rows = 0;
    const uintptr_t *monitor_events = 0;
    const FxNativeEvent *monitor_row29 = 0;
#if defined(__aarch64__)
    video = (const FxNativePage *)(uintptr_t)VIDEO_PAGE_ADDRESS;
    video_descriptor = (const FxNativeDescriptor *)(uintptr_t)VIDEO_DESCRIPTOR;
    if (video->identity != UINT32_C(0x010a0002) ||
        video->descriptor != VIDEO_DESCRIPTOR || video->callbacks != VIDEO_CALLBACKS ||
        video_descriptor->flags != UINT32_C(0x80001003) ||
        !layout_header_ok(video_descriptor->header, UINT64_C(0x43cb3758)) ||
        video_descriptor->rows != UINT64_C(0x43cb3868) ||
        video_descriptor->events != UINT64_C(0x43cb4028) ||
        video_descriptor->count != FX_Z63_VIDEO_STOCK_ROWS)
        return;
    video_rows = (const FxNativeRow *)video_descriptor->rows;
    video_events = (const uintptr_t *)video_descriptor->events;
    if (video_rows[NRAW_DONOR_ROW].word[6] != FX_Z63_VIDEO_NRAW_STOCK_ROW_ID ||
        !video_events[NRAW_DONOR_ROW] ||
        video_rows[19].word[6] != FX_Z63_VIDEO_ISO_STOCK_ROW_ID ||
        !video_events[19])
        return;
    monitor = (const FxNativePage *)(uintptr_t)MONITOR_PAGE_ADDRESS;
    monitor_descriptor = (const FxNativeDescriptor *)(uintptr_t)MONITOR_DESCRIPTOR;
    if (monitor->identity != UINT32_C(0x01930002) ||
        monitor->descriptor != MONITOR_DESCRIPTOR || monitor->callbacks != MONITOR_CALLBACKS ||
        monitor_descriptor->flags != UINT32_C(0x80001200) ||
        !layout_header_ok(monitor_descriptor->header, MONITOR_HEADER) ||
        monitor_descriptor->rows != MONITOR_ROWS_ADDRESS ||
        monitor_descriptor->events != MONITOR_EVENTS_ADDRESS ||
        monitor_descriptor->count != FX_Z63_MONITOR_STOCK_ROWS)
        return;
    monitor_rows = (const FxNativeRow *)monitor_descriptor->rows;
    monitor_events = (const uintptr_t *)monitor_descriptor->events;
    if (monitor_rows[MONITOR_VIEW_ASSIST_ROW].word[6] !=
            FX_Z63_MONITOR_VIEW_ASSIST_ROW_ID ||
        !monitor_events[MONITOR_VIEW_ASSIST_ROW])
        return;
    monitor_row29 = (const FxNativeEvent *)(uintptr_t)MONITOR_ROW29_EVENTS;
    if (monitor_rows[MONITOR_BL_ROW].word[6] != MONITOR_BL_ROW_ID ||
        monitor_events[MONITOR_BL_ROW] != (uintptr_t)monitor_row29 ||
        monitor_row29[BL_EVENT_COUNT - 1u].event != UINT64_C(0x3f2))
        monitor_row29 = 0;
    /* The sound page's EG image address is not mapped at menu install. */
    sound = fx_z63_page_original(2u, FX_Z63_SOUND_PAGE);
    sound_descriptor = (const FxNativeDescriptor *)(uintptr_t)SOUND_DESCRIPTOR;
    if (sound && sound->identity == UINT32_C(0x02ef0002) &&
        sound->descriptor == SOUND_DESCRIPTOR &&
        sound_descriptor->flags == UINT32_C(0x80001002) &&
        layout_header_ok(sound_descriptor->header, UINT64_C(0x43e36d40)) &&
        sound_descriptor->rows == UINT64_C(0x43e36e50) &&
        sound_descriptor->events == UINT64_C(0x43e36f58) &&
        sound_descriptor->count == FX_Z63_SOUND_STOCK_ROWS) {
        sound_rows = (const FxNativeRow *)sound_descriptor->rows;
        sound_events = (const uintptr_t *)sound_descriptor->events;
        if (sound_rows[2].word[6] != 0x3be1u || !sound_events[2])
            sound = 0;
    } else {
        sound = 0;
    }
#else
    if (fx_test_z63_video_page && fx_test_z63_video_descriptor) {
        video = fx_test_z63_video_page();
        video_descriptor = fx_test_z63_video_descriptor();
    }
    if (fx_test_z63_monitor_page && fx_test_z63_monitor_descriptor) {
        monitor = fx_test_z63_monitor_page();
        monitor_descriptor = fx_test_z63_monitor_descriptor();
        if (monitor && monitor_descriptor) {
            monitor_rows = (const FxNativeRow *)monitor_descriptor->rows;
            monitor_events = (const uintptr_t *)monitor_descriptor->events;
            if (fx_test_z63_monitor_row29_events)
                monitor_row29 = fx_test_z63_monitor_row29_events();
        }
    }
#endif
    if (video && video_descriptor) {
        video_rows = (const FxNativeRow *)video_descriptor->rows;
        video_events = (const uintptr_t *)video_descriptor->events;
        if (!video_rows || !video_events ||
            video_descriptor->count != FX_Z63_VIDEO_STOCK_ROWS ||
            video_rows[NRAW_DONOR_ROW].word[6] != FX_Z63_VIDEO_NRAW_STOCK_ROW_ID ||
            video_rows[19].word[6] != FX_Z63_VIDEO_ISO_STOCK_ROW_ID ||
            !video_events[NRAW_DONOR_ROW] || !video_events[19])
            return;
    }
    if (!fonts || !attributes || !attributes[1])
        return;

    FxZ63Menu *state = fx_card_boot_allocate(0, (uint32_t)sizeof(*state));
    if (!state)
        return;
    memset(state, 0, sizeof(*state));
    state->owner = owner;
    state->layout_mask = UINT32_MAX;
    state->donor_row = &rows[DONOR_ROW];
    state->nav_terminal = 0x3f2u;
    state->select_events[0] = 0x2b3u;
    state->select_events[1] = 0x2b8u;
    state->select_events[2] = 0x2ccu;
    state->select_events[3] = 0x2dbu;
    /* The native table has 56 records. Keep its first 14 and the terminator. */
    memcpy(state->navigation, navigation, 14u * sizeof(*navigation));
    state->navigation[14] = navigation[55];
    const FxNativeMenuProfile main_profile = {
        page, &rows[DONOR_ROW], state->navigation, 0x3f2u, 0x2abu,
        {0x2b3u, 0x2b8u, 0x2ccu, 0x2dbu}, 0x712u, SETUP_PAGE,
    };
    const uintptr_t callbacks[5] = {
        (uintptr_t)handled, (uintptr_t)handled, 0x403c32c8u,
        (uintptr_t)handled, (uintptr_t)handled,
    };
    /* Fenestra page owns the master switch, status, category entries, restore, and Back. */
    const FxNativeEntry main_entries[] = {
        {MASTER_SWITCH_TEXT, 0x7ff1u, 0u, 0u, (uintptr_t)toggle_master, FENESTRA_PAGE},
        {MASTER_STATUS_TEXT, 0x7ff2u, 0u, 0u, (uintptr_t)handled, FENESTRA_PAGE},
        {CAT_PHOTO_TEXT, 0x7ff3u, 0u, 0u, (uintptr_t)handled, PHOTO_CATEGORY_PAGE},
        {CAT_VIDEO_TEXT, 0x7ff4u, 0u, 0u, (uintptr_t)handled, VIDEO_CATEGORY_PAGE},
        {CAT_FOCUS_TEXT, 0x7ff5u, 0u, 0u, (uintptr_t)handled, FOCUS_CATEGORY_PAGE},
        {CAT_SYSTEM_TEXT, 0x7ff6u, 0u, 0u, (uintptr_t)handled, SYSTEM_CATEGORY_PAGE},
        {CAT_MODULES_TEXT, 0x7ff9u, 0u, 0u, (uintptr_t)handled, MODULES_PAGE},
        {RESTORE_FACTORY_TEXT, 0x7ff7u, 0u, 0u, (uintptr_t)restore_factory, FENESTRA_PAGE},
        {BACK_TEXT, 0x7ff8u, 0u, 0u, (uintptr_t)handled, SETUP_PAGE},
    };
    if (fx_native_menu_build(&state->menu, &main_profile, FENESTRA_PAGE, FENESTRA_TEXT,
                             main_entries, (uint32_t)(sizeof(main_entries) / sizeof(*main_entries)), callbacks) != FX_OK ||
        fx_native_menu_link(state->entry, state->navigation, main_profile.terminal, main_profile.select_events,
                            (uintptr_t)handled, FENESTRA_PAGE) != FX_OK) {
        fx_card_boot_release(0, state);
        return;
    }
    memcpy(state->page_callbacks, callbacks, sizeof(state->page_callbacks));
    if (!build_category_menu(state, &state->photo_menu, PHOTO_CATEGORY_PAGE,
                             CAT_PHOTO_TITLE_TEXT, Z63_CATEGORY_PHOTO, callbacks) ||
        !build_category_menu(state, &state->video_category_menu, VIDEO_CATEGORY_PAGE,
                             CAT_VIDEO_TITLE_TEXT, Z63_CATEGORY_VIDEO, callbacks) ||
        !build_category_menu(state, &state->focus_menu, FOCUS_CATEGORY_PAGE,
                             CAT_FOCUS_TITLE_TEXT, Z63_CATEGORY_FOCUS, callbacks) ||
        !(state->system_rows_generation = fx_z63_module_rows_generation(),
          build_category_menu(state, &state->system_menu, SYSTEM_CATEGORY_PAGE,
                              CAT_SYSTEM_TITLE_TEXT, Z63_CATEGORY_SYSTEM, callbacks))) {
        fx_card_boot_release(0, state);
        return;
    }
    state->system_current = &state->system_menu;
    if (video && video_descriptor && video_rows && video_events) {
        const FxNativeEntry h265_entries[] = {
            {H265_OPT_TEXT, 0x7e00u, 0u, 0u, (uintptr_t)select_h265_100, H265_OPTION_PAGE},
            {H265_OPT_TEXT + 1u, 0x7e01u, 0u, 0u, (uintptr_t)select_h265_60, H265_OPTION_PAGE},
            {H265_OPT_TEXT + 2u, 0x7e02u, 0u, 0u, (uintptr_t)select_h265_45, H265_OPTION_PAGE},
            {H265_OPT_TEXT + 3u, 0x7e03u, 0u, 0u, (uintptr_t)select_h265_30, H265_OPTION_PAGE},
            {H265_OPT_TEXT + 4u, 0x7e04u, 0u, 0u, (uintptr_t)select_h265_20, H265_OPTION_PAGE},
            {BACK_TEXT, 0x7e0fu, 0u, 0u, (uintptr_t)handled, VIDEO_PAGE},
        };
        const FxNativeEntry nraw_entries[] = {
            {NRAW_OPT_TEXT, 0x7e10u, 0u, 0u, (uintptr_t)select_nraw_high, NRAW_OPTION_PAGE},
            {NRAW_OPT_TEXT + 1u, 0x7e11u, 0u, 0u, (uintptr_t)select_nraw_fine, NRAW_OPTION_PAGE},
            {NRAW_OPT_TEXT + 2u, 0x7e12u, 0u, 0u, (uintptr_t)select_nraw_normal, NRAW_OPTION_PAGE},
            {NRAW_OPT_TEXT + 3u, 0x7e13u, 0u, 0u, (uintptr_t)select_nraw_basic, NRAW_OPTION_PAGE},
            {BACK_TEXT, 0x7e1fu, 0u, 0u, (uintptr_t)handled, VIDEO_PAGE},
        };
        const FxNativeEntry desq_entries[] = {
            {DESQ_OPT_TEXT, 0x7e20u, 0u, 0u, (uintptr_t)select_desq_off, DESQ_OPTION_PAGE},
            {DESQ_OPT_TEXT + 1u, 0x7e21u, 0u, 0u, (uintptr_t)select_desq_125, DESQ_OPTION_PAGE},
            {DESQ_OPT_TEXT + 2u, 0x7e22u, 0u, 0u, (uintptr_t)select_desq_130, DESQ_OPTION_PAGE},
            {DESQ_OPT_TEXT + 3u, 0x7e23u, 0u, 0u, (uintptr_t)select_desq_133, DESQ_OPTION_PAGE},
            {DESQ_OPT_TEXT + 4u, 0x7e24u, 0u, 0u, (uintptr_t)select_desq_150, DESQ_OPTION_PAGE},
            {DESQ_OPT_TEXT + 5u, 0x7e25u, 0u, 0u, (uintptr_t)select_desq_160, DESQ_OPTION_PAGE},
            {DESQ_OPT_TEXT + 6u, 0x7e26u, 0u, 0u, (uintptr_t)select_desq_180, DESQ_OPTION_PAGE},
            {DESQ_OPT_TEXT + 7u, 0x7e27u, 0u, 0u, (uintptr_t)select_desq_200, DESQ_OPTION_PAGE},
            {BACK_TEXT, 0x7e2fu, 0u, 0u, (uintptr_t)handled, VIDEO_PAGE},
        };
        const FxNativeEntry nlonr_entries[] = {
            {NLONR_OPT_TEXT, 0x7e40u, 0u, 0u, (uintptr_t)select_nlog_nr_high, NLONR_OPTION_PAGE},
            {NLONR_OPT_TEXT + 1u, 0x7e41u, 0u, 0u, (uintptr_t)select_nlog_nr_normal, NLONR_OPTION_PAGE},
            {NLONR_OPT_TEXT + 2u, 0x7e42u, 0u, 0u, (uintptr_t)select_nlog_nr_low, NLONR_OPTION_PAGE},
            {NLONR_OPT_TEXT + 3u, 0x7e43u, 0u, 0u, (uintptr_t)select_nlog_nr_off, NLONR_OPTION_PAGE},
            {BACK_TEXT, 0x7e4fu, 0u, 0u, (uintptr_t)handled, VIDEO_PAGE},
        };
        const FxNativeEntry orient_entries[] = {
            {ORIENT_OPT_TEXT, 0x7e60u, 0u, 0u, (uintptr_t)select_orient_off, ORIENT_OPTION_PAGE},
            {ORIENT_OPT_TEXT + 1u, 0x7e61u, 0u, 0u, (uintptr_t)select_orient_cw90, ORIENT_OPTION_PAGE},
            {ORIENT_OPT_TEXT + 2u, 0x7e62u, 0u, 0u, (uintptr_t)select_orient_ccw90, ORIENT_OPTION_PAGE},
            {ORIENT_OPT_TEXT + 3u, 0x7e63u, 0u, 0u, (uintptr_t)select_orient_180, ORIENT_OPTION_PAGE},
            {BACK_TEXT, 0x7e6fu, 0u, 0u, (uintptr_t)handled, VIDEO_PAGE},
        };
        const FxNativeMenuProfile option_profile = {
            video, &video_rows[NRAW_DONOR_ROW], state->navigation, 0x3f2u, 0x2abu,
            {0x2b3u, 0x2b8u, 0x2ccu, 0x2dbu}, 0x712u, VIDEO_PAGE,
        };
        if (fx_native_menu_build(&state->h265_menu, &option_profile, H265_OPTION_PAGE, H265_TITLE_TEXT,
                                 h265_entries, (uint32_t)(sizeof(h265_entries) / sizeof(*h265_entries)),
                                 callbacks) != FX_OK ||
            fx_native_menu_build(&state->nraw_menu, &option_profile, NRAW_OPTION_PAGE, NRAW_TITLE_TEXT,
                                 nraw_entries, (uint32_t)(sizeof(nraw_entries) / sizeof(*nraw_entries)),
                                 callbacks) != FX_OK ||
            fx_native_menu_build(&state->desq_menu, &option_profile, DESQ_OPTION_PAGE, DESQ_TITLE_TEXT,
                                 desq_entries, (uint32_t)(sizeof(desq_entries) / sizeof(*desq_entries)),
                                 callbacks) != FX_OK ||
            fx_native_menu_build(&state->nlonr_menu, &option_profile, NLONR_OPTION_PAGE,
                                 NLONR_TITLE_TEXT, nlonr_entries,
                                 (uint32_t)(sizeof(nlonr_entries) / sizeof(*nlonr_entries)),
                                 callbacks) != FX_OK ||
            fx_native_menu_build(&state->orient_menu, &option_profile, ORIENT_OPTION_PAGE,
                                 ORIENT_TITLE_TEXT, orient_entries,
                                 (uint32_t)(sizeof(orient_entries) / sizeof(*orient_entries)),
                                 callbacks) != FX_OK) {
            fx_card_boot_release(0, state);
            return;
        }
        state->video_page = *video;
        state->video_descriptor = *video_descriptor;
        state->video_descriptor.rows = (uintptr_t)state->video_rows;
        state->video_descriptor.events = (uintptr_t)state->video_events;
        state->video_page.descriptor = (uintptr_t)&state->video_descriptor;
        state->stock_video_rows = video_rows;
        state->stock_video_events = video_events;
        state->stock_video_donor = &video_rows[NRAW_DONOR_ROW];
        state->video_installed = 1u;
#if defined(__aarch64__)
        const FxNativePage *ft = fx_z63_page_original(2u, VIDEO_FILE);
        const FxNativePage *tn = fx_z63_page_original(2u, VIDEO_TONE);
        if (video_original(ft, 0) && video_original(tn, 1)) {
            video_build(&state->files, ft, (uintptr_t)video_file_entry, 0, PRORES_OPT_TEXT);
            video_build(&state->tones, tn, (uintptr_t)video_tone_entry, (uintptr_t)video_pick, LOG_OPT_TEXT);
            video_bind_moves(&state->files, 0, (uintptr_t)video_move);
            video_bind_moves(&state->tones, 1, (uintptr_t)video_move);
            state->video_ready = 1u;
        }
#endif
    }
    if (monitor && monitor_descriptor && monitor_rows && monitor_events) {
        const FxNativeEntry va_entries[] = {
            {VA_OPT_TEXT, 0x7e50u, 0u, 0u, (uintptr_t)select_va_off, VA_OPTION_PAGE},
            {VA_OPT_TEXT + 1u, 0x7e51u, 0u, 0u, (uintptr_t)select_va_on, VA_OPTION_PAGE},
            {BACK_TEXT, 0x7e5fu, 0u, 0u, (uintptr_t)handled, MONITOR_PAGE},
        };
        const FxNativeMenuProfile monitor_option_profile = {
            monitor, &monitor_rows[MONITOR_VIEW_ASSIST_ROW], state->navigation,
            0x3f2u, 0x2abu, {0x2b3u, 0x2b8u, 0x2ccu, 0x2dbu}, 0x712u, MONITOR_PAGE,
        };
        if (fx_native_menu_build(&state->va_menu, &monitor_option_profile, VA_OPTION_PAGE,
                                 VA_TITLE_TEXT, va_entries,
                                 (uint32_t)(sizeof(va_entries) / sizeof(*va_entries)),
                                 callbacks) != FX_OK) {
            fx_card_boot_release(0, state);
            return;
        }
        state->monitor_page = *monitor;
        state->monitor_descriptor = *monitor_descriptor;
        memcpy(state->monitor_rows, monitor_rows, sizeof(state->monitor_rows));
        memcpy(state->monitor_events, monitor_events, sizeof(state->monitor_events));
        state->monitor_descriptor.rows = (uintptr_t)state->monitor_rows;
        state->monitor_descriptor.events = (uintptr_t)state->monitor_events;
        state->monitor_page.descriptor = (uintptr_t)&state->monitor_descriptor;
        state->stock_monitor_rows = monitor_rows;
        state->stock_monitor_events = monitor_events;
        state->monitor_installed = 1u;
        if (!install_blacklevel_menu(state, monitor_row29, callbacks)) {
            fx_card_boot_release(0, state);
            return;
        }
    }
    (void)sync_layouts(state);
    if (sound && sound_descriptor && sound_rows && sound_events) {
        state->sound_page = *sound;
        state->sound_descriptor = *sound_descriptor;
        state->sound_descriptor.rows = (uintptr_t)state->sound_rows;
        state->sound_descriptor.events = (uintptr_t)state->sound_events;
        state->sound_descriptor.count = FX_Z63_SOUND_ROWS;
        state->sound_page.descriptor = (uintptr_t)&state->sound_descriptor;
        const FxZ63SoundLayout sound_layout = {
            .row_text = WAV_ROW_TEXT, .row_id = 0x7f50u,
            .action = (uintptr_t)handled, .page = WAV_OPTION_PAGE,
        };
        const FxNativeEntry wav_entries[] = {
            {WAV_OPT_TEXT, 0x7f60u, 0u, 0u, (uintptr_t)select_wav_off, WAV_OPTION_PAGE},
            {WAV_OPT_TEXT + 1u, 0x7f61u, 0u, 0u, (uintptr_t)select_wav_1, WAV_OPTION_PAGE},
            {WAV_OPT_TEXT + 2u, 0x7f62u, 0u, 0u, (uintptr_t)select_wav_2, WAV_OPTION_PAGE},
            {WAV_OPT_TEXT + 3u, 0x7f63u, 0u, 0u, (uintptr_t)select_wav_3, WAV_OPTION_PAGE},
            {WAV_OPT_TEXT + 4u, 0x7f64u, 0u, 0u, (uintptr_t)select_wav_4, WAV_OPTION_PAGE},
            {BACK_TEXT, 0x7f65u, 0u, 0u, (uintptr_t)handled, FX_Z63_SOUND_PAGE},
        };
        const FxNativeMenuProfile wav_profile = {
            &state->sound_page, &state->sound_rows[1],
            (const FxNativeEvent *)(uintptr_t)sound_events[2],
            0x3f2u, 0x2abu, {0x2b3u, 0x2b8u, 0x2ccu, 0x2dbu},
            0x712u, FX_Z63_SOUND_PAGE,
        };
        if (fx_z63_sound_layout(state->sound_rows, state->sound_events,
                                state->sound_extra, sound_rows, sound_events,
                                FX_Z63_SOUND_STOCK_ROWS, &sound_layout) != FX_OK ||
            fx_native_menu_build(&state->wav_menu, &wav_profile,
                                 WAV_OPTION_PAGE, WAV_TITLE_TEXT, wav_entries,
                                 (uint32_t)(sizeof(wav_entries) /
                                            sizeof(*wav_entries)),
                                 callbacks) != FX_OK) {
            fx_card_boot_release(0, state);
            return;
        }
        state->sound_installed = 1u;
    }

#if defined(__aarch64__)
    {
        FxNativePage *page_image =
            fx_z63_page_original(2u, FX_Z63_PHOTO_IMAGE_PAGE);
        FxNativePage *page_area =
            fx_z63_page_original(2u, FX_Z63_PHOTO_AREA_PAGE);
        FxNativePage *page_tone =
            fx_z63_page_original(2u, FX_Z63_PHOTO_TONE_PAGE);
        if (!page_image || !page_area || !page_tone ||
            page_image->identity != UINT32_C(0x002b0002) ||
            page_image->descriptor != UINT64_C(0xa028d8560) ||
            page_image->callbacks != UINT64_C(0xa028f3808) ||
            page_area->identity != UINT32_C(0x002c0002) ||
            page_area->descriptor != UINT64_C(0xa028d85b0) ||
            page_area->callbacks != UINT64_C(0xa028f3830) ||
            page_tone->identity != UINT32_C(0x002d0002) ||
            page_tone->descriptor != UINT64_C(0xa028d8600) ||
            page_tone->callbacks != UINT64_C(0xa028f36f0)) {
            fx_card_boot_release(0, state);
            return;
        }
        const FxNativeDescriptor *desc_image =
            (const FxNativeDescriptor *)(uintptr_t)UINT64_C(0xa028d8560);
        const FxNativeDescriptor *desc_area =
            (const FxNativeDescriptor *)(uintptr_t)UINT64_C(0xa028d85b0);
        const FxNativeDescriptor *desc_tone =
            (const FxNativeDescriptor *)(uintptr_t)UINT64_C(0xa028d8600);
        const FxNativeRow *rows_image =
            (const FxNativeRow *)(uintptr_t)UINT64_C(0x43eabdf0);
        const FxNativeRow *rows_area =
            (const FxNativeRow *)(uintptr_t)UINT64_C(0x43eabfac);
        const FxNativeRow *rows_tone =
            (const FxNativeRow *)(uintptr_t)UINT64_C(0x43eac28c);
        const uintptr_t *events_image =
            (const uintptr_t *)(uintptr_t)UINT64_C(0x43eabe48);
        const uintptr_t *events_area =
            (const uintptr_t *)(uintptr_t)UINT64_C(0x43eac088);
        const uintptr_t *events_tone =
            (const uintptr_t *)(uintptr_t)UINT64_C(0x43eac2e8);
        if (desc_image->rows != (uintptr_t)rows_image ||
            desc_image->events != (uintptr_t)events_image ||
            desc_area->flags != UINT32_C(0x80001008) || desc_area->count != 5u ||
            desc_area->rows != (uintptr_t)rows_area ||
            desc_area->events != (uintptr_t)events_area ||
            desc_tone->flags != UINT32_C(0x80001008) || desc_tone->count != 2u ||
            desc_tone->rows != (uintptr_t)rows_tone ||
            desc_tone->events != (uintptr_t)events_tone ||
            events_image[1] != UINT64_C(0x43f0a920) ||
            events_area[4] != UINT64_C(0x43f0b420) ||
            events_tone[0] != UINT64_C(0x43f0b660)) {
            fx_card_boot_release(0, state);
            return;
        }
        const FxNativeEvent *handlers_image =
            (const FxNativeEvent *)(uintptr_t)events_image[1];
        const FxNativeEvent *handlers_area =
            (const FxNativeEvent *)(uintptr_t)UINT64_C(0x43f0ab20);
        const FxNativeEvent *handlers_tone =
            (const FxNativeEvent *)(uintptr_t)events_tone[0];
        const uintptr_t *stock_callbacks_area =
            (const uintptr_t *)(uintptr_t)UINT64_C(0xa028f3830);
        if (fx_z63_photo_image_area_layout(
                &state->image_area_menu, page_image, desc_image, rows_image,
                events_image, handlers_image, NULL, RAW_UNCROP_ROW_TEXT,
                FX_Z63_PHOTO_RAW_ROW_ID) != FX_OK ||
            fx_z63_photo_area_layout(
                &state->area_menu, page_area, desc_area, rows_area, events_area,
                handlers_area, stock_callbacks_area, AREA_43_TEXT, AREA_239_TEXT,
                AREA_XPAN_TEXT) != FX_OK ||
            fx_z63_photo_tone_layout(
                &state->tone_menu, page_tone, desc_tone, rows_tone, events_tone,
                handlers_tone, SDR_MODE_TEXT, FX_Z63_PHOTO_SDR_PAGE) != FX_OK) {
            fx_card_boot_release(0, state);
            return;
        }
        state->photo_stock_image = page_image;
        state->photo_stock_area = page_area;
        state->photo_stock_tone = page_tone;
        state->photo_installed = 1u;
    }
    {
        const FxNativePage *frame = (const FxNativePage *)(uintptr_t)FRAME_PAGE_ADDRESS;
        const FxNativeDescriptor *frame_descriptor =
            (const FxNativeDescriptor *)(uintptr_t)FRAME_DESCRIPTOR;
        if (frame->identity == UINT32_C(0x01180002) &&
            frame->descriptor == FRAME_DESCRIPTOR && frame->callbacks == FRAME_CALLBACKS &&
            frame_descriptor->flags == UINT32_C(0x80001000) &&
            layout_header_ok(frame_descriptor->header, FRAME_HEADER) &&
            frame_descriptor->rows == FRAME_ROWS_ADDRESS &&
            frame_descriptor->events == FRAME_EVENTS_ADDRESS &&
            frame_descriptor->count == FX_Z63_FRAME_ROWS) {
            state->frame_page = *frame;
            state->frame_descriptor = *frame_descriptor;
            memcpy(state->frame_rows, (const void *)FRAME_ROWS_ADDRESS, sizeof(state->frame_rows));
            memcpy(state->frame_events, (const void *)FRAME_EVENTS_ADDRESS,
                   sizeof(state->frame_events));
            if (fx_z63_frame_layout_prepare(state->frame_rows) == FX_OK) {
                state->frame_descriptor.rows = (uintptr_t)state->frame_rows;
                state->frame_descriptor.events = (uintptr_t)state->frame_events;
                state->frame_page.descriptor = (uintptr_t)&state->frame_descriptor;
                state->frame_installed = 1u;
            }
        }
    }
#endif

    state->descriptor = *stock;
    memcpy(state->rows + 1, rows, STOCK_ROWS * sizeof(*rows));
    memcpy(state->events + 1, (const void *)stock->events, STOCK_ROWS * sizeof(*state->events));
    state->rows[0] = rows[DONOR_ROW];
    state->rows[0].word[0] = FENESTRA_TEXT;
    state->rows[0].word[2] = 65535u;
    state->rows[0].word[6] = 0x7ff0u;
    state->events[0] = (uintptr_t)state->entry;
    state->descriptor.rows = (uintptr_t)state->rows;
    state->descriptor.events = (uintptr_t)state->events;
    sync_setup_rows(state);
    (void)sync_layouts(state);

    FxNativeTextBank *bank = 0;
    if (fx_native_text_bank_create((FxIndexMemory){0, fx_card_boot_allocate, fx_card_boot_release}, fonts, attributes,
                                   FENESTRA_TEXT, 29u, TEXT_BANK_END, fonts[912],
                                   ((const uint8_t *)attributes[1])[912], &bank) != FX_OK) {
        fx_card_boot_release(0, state);
        return;
    }
    uintptr_t empty = 0u;
    if (fx_card_port_boot_aborted() || !atomic_compare_exchange_strong(&owner->menu, &empty, (uintptr_t)state)) {
        fx_card_boot_release(0, bank);
        fx_card_boot_release(0, state);
        return;
    }
    uintptr_t stock_font = (uintptr_t)fonts;
    uintptr_t stock_attributes = (uintptr_t)attributes;
    /* Stock widgets can retain either generation of the resource roots. */
    if (!atomic_compare_exchange_strong(font_root, &stock_font, (uintptr_t)bank->fonts)) {
        fx_card_boot_release(0, bank);
        atomic_store_explicit(&owner->menu, 0u, memory_order_release);
        fx_card_boot_release(0, state);
        return;
    }
    if (atomic_compare_exchange_strong(attribute_root, &stock_attributes, (uintptr_t)bank->attributes)) {
        uintptr_t stock_descriptor = stock_addr;
        if (!fx_card_port_boot_aborted()) {
            atomic_store_explicit(&state->ready, 1u, memory_order_release);
            if (atomic_compare_exchange_strong(descriptor(), &stock_descriptor, (uintptr_t)&state->descriptor)) {
                if (fx_z63_item51_master(&owner->item51))
                    fx_z63_imenu_prepare(owner);
                return;
            }
            atomic_store_explicit(&state->ready, 0u, memory_order_release);
        }
        uintptr_t new_attributes = (uintptr_t)bank->attributes;
        (void)atomic_compare_exchange_strong(attribute_root, &new_attributes, (uintptr_t)attributes);
    }
    uintptr_t new_font = (uintptr_t)bank->fonts;
    (void)atomic_compare_exchange_strong(font_root, &new_font, (uintptr_t)fonts);
    /* The bank was visible to stock readers, but the menu descriptor was never published. */
    atomic_store_explicit(&owner->menu, 0u, memory_order_release);
    fx_card_boot_release(0, state);
}

static int custom_option_page(uint32_t page) {
    return page == H265_OPTION_PAGE || page == NRAW_OPTION_PAGE ||
           page == DESQ_OPTION_PAGE || page == PRORES_OPTION_PAGE ||
           page == NLONR_OPTION_PAGE || page == ORIENT_OPTION_PAGE ||
           page == LOG_OPTION_PAGE || page == VA_OPTION_PAGE ||
           page == BL_OPTION_PAGE;
}

/* The Port's copies of stock descriptors keep the layout header they had at
 * install. A theme module may since have pointed the stock descriptor at
 * another header (or back at the stock one): follow it before a page opens. */
static void follow_header(FxNativeDescriptor *copy, uint64_t stock_descriptor, uint64_t stock_header) {
#if defined(__aarch64__)
    if (!copy->header) return;                       /* this copy was never made */
    uint64_t now = __atomic_load_n(&((const FxNativeDescriptor *)(uintptr_t)stock_descriptor)->header,
                                   __ATOMIC_ACQUIRE);
    if (now != copy->header && layout_header_ok(now, stock_header))
        __atomic_store_n(&copy->header, (uintptr_t)now, __ATOMIC_RELEASE);
#else
    (void)copy; (void)stock_descriptor; (void)stock_header;
#endif
}
static void follow_headers(FxZ63Menu *state) {
    if (!state) return;
    follow_header(&state->descriptor, stock_descriptor_addr(), UINT64_C(0x43e2a5e0));
    if (state->video_installed) follow_header(&state->video_descriptor, VIDEO_DESCRIPTOR, UINT64_C(0x43cb3758));
    if (state->monitor_installed) follow_header(&state->monitor_descriptor, MONITOR_DESCRIPTOR, MONITOR_HEADER);
    follow_header(&state->sound_descriptor, SOUND_DESCRIPTOR, UINT64_C(0x43e36d40));
    follow_header(&state->frame_descriptor, FRAME_DESCRIPTOR, FRAME_HEADER);
}

FxNativePage *fx_z63_menu_page(uint32_t group, uint32_t id) {
    if (group != 2u) return fx_z63_page_original(group, id);
    uint32_t page = id & 65535u;
    if (page == PRORES_OPTION_PAGE || page == LOG_OPTION_PAGE) return 0;
    if (page == SETUP_PAGE) {
        FxZ63PortState *owner = fx_z63_port_state();
        if (owner) fx_z63_menu_install(owner);
        if (menu_state()) fx_z63_ui_set_ready();   /* installed on first open: modules may go on */
        follow_headers(menu_state());
        return fx_z63_page_original(group, id);
    }
    FxZ63PortState *owner = fx_z63_port_state();
    if (owner && !menu_state() &&
        (page == FENESTRA_PAGE || page == VIDEO_PAGE || page == MONITOR_PAGE ||
         page == H265_OPTION_PAGE || page == NRAW_OPTION_PAGE ||
         page == DESQ_OPTION_PAGE || page == VIDEO_FILE || page == VIDEO_TONE ||
         page == NLONR_OPTION_PAGE || page == VA_OPTION_PAGE || page == ORIENT_OPTION_PAGE ||
         page == BL_OPTION_PAGE || page == FRAME_PAGE_ID || modules_page(page) ||
         page == THEME_PAGE || page == CLEANUP_PAGE || page == GUIDE_PAGE ||
         page == FX_Z63_AI_MODEL_PAGE ||
         page == FX_Z63_AF_OVERLAY_PAGE ||
         page == FX_Z63_PIXEL_RETOUCH_PAGE || page == FX_Z63_PIXEL_PAGE ||
         page == FX_Z63_PIXEL_FRAMES_PAGE ||
         page == FX_Z63_PHOTO_IMAGE_PAGE || page == FX_Z63_PHOTO_AREA_PAGE ||
         page == FX_Z63_PHOTO_TONE_PAGE ||
         page == 0x92u || page == 0x266u || page == 0x169u || page == 0x16au)) {
        fx_z63_menu_install(owner);
    }
    FxZ63Menu *state = menu_state();
    follow_headers(state);
    if (state) {
        if (page == FENESTRA_PAGE) {
            refresh_system_menu(state);
            return &state->menu.page;
        }
        if (page == PHOTO_CATEGORY_PAGE) return &state->photo_menu.page;
        if (page == VIDEO_CATEGORY_PAGE) return &state->video_category_menu.page;
        if (page == FOCUS_CATEGORY_PAGE) return &state->focus_menu.page;
        if (modules_page(page)) {
            FxNativePage *built = modules_page_lookup(state, page);
            if (built) return built;
        }
        if (page == THEME_PAGE && fx_z63_theme_allowed(state->owner))
            return theme_page_lookup(state);
        if (page == CLEANUP_PAGE && fx_z63_cleanup_allowed(state->owner)) {
            FxNativePage *built = cleanup_page_lookup(state);
            if (built) return built;
        }
        if (page == GUIDE_PAGE && fx_z63_guide_allowed(state->owner)) {
            FxNativePage *built = guide_page_lookup(state);
            if (built) return built;
        }
        if (page == SYSTEM_CATEGORY_PAGE) {
            /* Module rows came or went since the last build. */
            refresh_system_menu(state);
            state->system_returned = state->system_current;
            return &state->system_current->page;
        }
        (void)sync_layouts(state);
        if (state->photo_installed &&
            fx_z63_photo_tools_menu_allowed(state->owner)) {
            if (page == FX_Z63_PHOTO_IMAGE_PAGE &&
                state->photo_stock_image &&
                state->photo_stock_image->descriptor == UINT64_C(0xa028d8560))
                return &state->image_area_menu.page;
            if (page == FX_Z63_PHOTO_AREA_PAGE &&
                state->photo_stock_area &&
                state->photo_stock_area->descriptor == UINT64_C(0xa028d85b0)) {
                uint32_t synced = FX_Z63_PHOTO_AREA_FX;
                (void)fx_z63_photo_tools_sync_area(state->owner, &synced);
                return &state->area_menu.page;
            }
            if (page == FX_Z63_PHOTO_TONE_PAGE &&
                state->photo_stock_tone &&
                state->photo_stock_tone->descriptor == UINT64_C(0xa028d8600))
                return &state->tone_menu.page;
        }
        if (state->frame_installed && page == FRAME_PAGE_ID &&
            fx_z63_item51_master(&state->owner->item51) &&
            menu_file_type() == 6u)
            return &state->frame_page;
        if (page == FX_Z63_PHOTO_SDR_PAGE)
            return 0;
        if (page == FX_Z63_PIXEL_RETOUCH_PAGE || page == FX_Z63_PIXEL_PAGE ||
            page == FX_Z63_PIXEL_FRAMES_PAGE) {
            if (fx_z63_pixel_shift_allowed(state->owner)) {
                FxNativePage *pixel = fx_z63_pixel_menu_page(&state->pixel_menu,
                                                             state->owner, page);
                if (pixel) return pixel;
                if (page != FX_Z63_PIXEL_RETOUCH_PAGE) return 0;
            } else if (page != FX_Z63_PIXEL_RETOUCH_PAGE) {
                return 0;
            }
        }
        if (fx_z63_item51_master(&state->owner->item51)) {
            if (state->video_installed) {
#if defined(__aarch64__)
                if (state->video_ready && !state->video_fault) {
                    if (page == VIDEO_FILE && video_grades(owner)) return &state->files.page;
                    if (page == VIDEO_TONE && (video_grades(owner) || video_logs(owner)))
                        return &state->tones.page;
                }
#endif
                if (page == VIDEO_PAGE && state->video_feature_mask != 0u)
                    return &state->video_page;
                if (page == H265_OPTION_PAGE &&
                    fx_z63_fenestra_feature_allowed(state->owner, "h265_quality"))
                    return &state->h265_menu.page;
                if (page == NRAW_OPTION_PAGE &&
                    fx_z63_fenestra_feature_allowed(state->owner, "nraw_tier"))
                    return &state->nraw_menu.page;
                if (page == DESQ_OPTION_PAGE &&
                    fx_z63_fenestra_feature_allowed(state->owner, "desqueeze"))
                    return &state->desq_menu.page;
                if (page == NLONR_OPTION_PAGE &&
                    fx_z63_fenestra_feature_allowed(state->owner, "item51.nlog_nr"))
                    return &state->nlonr_menu.page;
                if (page == ORIENT_OPTION_PAGE &&
                    (state->video_feature_mask & FX_Z63_VIDEO_FEATURE_ORIENT) != 0u)
                    return &state->orient_menu.page;
            }
            if (state->monitor_installed) {
                if (page == MONITOR_PAGE &&
                    (state->monitor_feature_mask != 0u || state->bl_installed))
                    return &state->monitor_page;
                if (page == VA_OPTION_PAGE &&
                    fx_z63_fenestra_feature_allowed(state->owner, "item51.view_assist"))
                    return &state->va_menu.page;
                if (page == BL_OPTION_PAGE && state->bl_installed)
                    return &state->bl_menu.page;
            }
        }
        if (custom_option_page(page))
            return 0;
        if (state->sound_installed &&
            fx_z63_wav_shutter_allowed(state->owner)) {
            if (page == FX_Z63_SOUND_PAGE) return &state->sound_page;
            if (page == WAV_OPTION_PAGE) return &state->wav_menu.page;
        }
        if (page == WAV_OPTION_PAGE)
            return 0;
        if (page == 0x92u) {
            FxNativePage *ai_af = fx_z63_ai_menu_page(&state->ai_menu, state->owner, page);
            FxNativePage *ov_af = fx_z63_af_overlay_menu_page(state->owner, page);
            if (ai_af && ov_af) {
                const FxNativeDescriptor *ad =
                    (const FxNativeDescriptor *)(uintptr_t)ai_af->descriptor;
                const FxNativeDescriptor *od =
                    (const FxNativeDescriptor *)(uintptr_t)ov_af->descriptor;
                if (ad && od && ad->count == 8u && od->count == 8u) {
                    const FxNativeRow *ar = (const FxNativeRow *)(uintptr_t)ad->rows;
                    const uintptr_t *ae = (const uintptr_t *)(uintptr_t)ad->events;
                    const FxNativeRow *orw = (const FxNativeRow *)(uintptr_t)od->rows;
                    const uintptr_t *oe = (const uintptr_t *)(uintptr_t)od->events;
                    state->af_page = *ai_af;
                    state->af_descriptor = *ad;
                    memcpy(state->af_rows, ar, 8u * sizeof(state->af_rows[0]));
                    memcpy(state->af_events, ae, 8u * sizeof(state->af_events[0]));
                    state->af_rows[8] = orw[7];
                    state->af_events[8] = oe[7];
                    state->af_descriptor.rows = (uintptr_t)state->af_rows;
                    state->af_descriptor.events = (uintptr_t)state->af_events;
                    state->af_descriptor.count = 9u;
                    state->af_page.descriptor = (uintptr_t)&state->af_descriptor;
                    return &state->af_page;
                }
            }
            if (ai_af) return ai_af;
            if (ov_af) return ov_af;
        }
        FxNativePage *af_overlay = fx_z63_af_overlay_menu_page(state->owner, page);
        if (af_overlay) return af_overlay;
        if (page == FX_Z63_AF_OVERLAY_PAGE) return 0;
        if (page == FX_Z63_AI_MODEL_PAGE)
            return fx_z63_ai_menu_page(&state->ai_menu, state->owner, page);
        if (page == 0x266u || page == 0x169u || page == 0x16au) {
            FxNativePage *ai = fx_z63_ai_menu_page(&state->ai_menu,
                                                   state->owner, page);
            if (ai) return ai;
        }
    }
    if (page == FX_Z63_AI_MODEL_PAGE || page == FX_Z63_AF_OVERLAY_PAGE ||
        page == FX_Z63_PIXEL_PAGE || page == FX_Z63_PIXEL_FRAMES_PAGE)
        return 0;
    return fx_z63_page_original(group, id);
}

static const uint16_t *ext_feature_label(uint32_t id_code, uint32_t li) {
    static const uint16_t labels[32u][2][16] = {
        [Z63_FEATURE_BATTERY_GUARD]   = {u"电池保护",     u"電池保護"},
        [Z63_FEATURE_CFGMENU]         = {u"Z63 配置菜单", u"Z63 配置選單"},
        [Z63_FEATURE_COMPOSE]         = {u"构图向导",     u"構圖嚮導"},
        [Z63_FEATURE_FALSE_COLOR]     = {u"伪色显示",     u"偽色顯示"},
        [Z63_FEATURE_GYRO_GCSV]       = {u"陀螺仪导出",   u"陀螺儀匯出"},
        [Z63_FEATURE_H265_QUALITY]    = {u"H.265 码率",   u"H.265 碼率"},
        [Z63_FEATURE_AI_MODEL_SWITCH] = {u"AI 主体模型",  u"AI 主體模型"},
        [Z63_FEATURE_NRAW_TIER]       = {u"N-RAW 画质",   u"N-RAW 畫質"},
        [Z63_FEATURE_PAIRED_HDR]      = {u"HDR 配对曝光", u"HDR 配對曝光"},
        [Z63_FEATURE_PHOTO_PRESETS]   = {u"照片工具",     u"相片工具"},
        [Z63_FEATURE_PRO_RES_CTRL]    = {u"ProRes 质量",  u"ProRes 品質"},
        [Z63_FEATURE_R3D_NE]          = {u"R3D NE 录制",  u"R3D NE 錄製"},
        [Z63_FEATURE_RAW_QUALITY]     = {u"RAW 画质",     u"RAW 畫質"},
        [Z63_FEATURE_VIDEO_COLOR_LUT] = {u"Log/View Assist", u"Log/View Assist"},
        [Z63_FEATURE_ZH_FONT]         = {u"MiSans 中文字库", u"MiSans 中文字庫"},
        [Z63_FEATURE_RAW_PRECAPTURE]  = {u"RAW 预拍",       u"RAW 預拍"},
        [Z63_FEATURE_WAV_SHUTTER]     = {u"WAV 快门声",     u"WAV 快門聲"},
        [Z63_FEATURE_NLOG_NR]         = {u"N-Log 高 ISO 降噪", u"N-Log 高 ISO 降噪"},
        [Z63_FEATURE_LOG_TYPE]        = {u"Log 类型",      u"Log 類型"},
        [Z63_FEATURE_VIEW_ASSIST]     = {u"View Assist",   u"View Assist"},
        [Z63_FEATURE_AF_SUBJECT_OVERLAY] = {u"单点 AF 主体叠加", u"單點 AF 主體疊加"},
        [Z63_FEATURE_DESQUEEZE]       = {u"反挤压",         u"反擠壓"},
        [Z63_FEATURE_DEBUG_BRIDGE]    = {u"调试桥",         u"偵錯橋"},
        [Z63_FEATURE_PIXEL_SHIFT]     = {u"像素位移合成",   u"像素位移合成"},
        [Z63_FEATURE_PHOTO_TOOLS]     = {u"照片工具扩展",   u"相片工具擴展"},
        [Z63_FEATURE_THEME]           = {u"界面风格",       u"介面風格"},
        [Z63_FEATURE_CARD_CLEANUP]    = {u"清理存储卡",     u"清理記憶卡"},
        [Z63_FEATURE_VIDEO_ORIENT]    = {u"竖拍视频",       u"直拍影片"},
        [Z63_FEATURE_HANDHELD_GUIDE]  = {u"手持引导",       u"手持引導"},
    };
    if (id_code >= 1u && id_code < 32u && labels[id_code][li][0])
        return labels[id_code][li];
    return u"扩展功能";
}

static uint16_t *theme_ascii(uint16_t *o, uint16_t *end, const char *s) {
    while (s && *s && o < end) *o++ = (uint16_t)(uint8_t)*s++;
    return o;
}
static uint16_t *theme_wide(uint16_t *o, uint16_t *end, const uint16_t *s) {
    while (s && *s && o < end) *o++ = *s++;
    return o;
}

static const uint16_t *theme_text(FxZ63Menu *state, uint32_t id, uint32_t li) {
    if (id == THEME_TITLE_TEXT) return li ? u"介面風格" : u"界面风格";
    if (id == THEME_RELOAD_TEXT) return li ? u"重新讀取 THEMES 資料夾" : u"重新读取 THEMES 文件夹";
    int32_t now = fx_z63_theme_current();
    uint32_t n = fx_z63_theme_count();
    uint32_t slot = id == THEME_STATUS_TEXT ? FX_Z63_THEME_MAX + 1u
                  : id == THEME_ORIG_TEXT ? FX_Z63_THEME_MAX : id - THEME_ROW_TEXT;
    uint16_t *buf = state->theme_text[slot], *o = buf, *end = buf + 55;
    if (id == THEME_STATUS_TEXT) {
        static const uint16_t *const said[2][6] = {
            {u"状态: 未启动", u"状态: 等待相机界面", u"状态: 读取中", u"状态: 应用中...", u"状态: 已应用", u"失败: "},
            {u"狀態: 未啟動", u"狀態: 等待相機介面", u"狀態: 讀取中", u"狀態: 套用中...", u"狀態: 已套用", u"失敗: "},
        };
        uint32_t st = fx_z63_theme_state();
        o = theme_wide(o, end, said[li][st <= FX_Z63_THEME_FAILED ? st : 0u]);
        const char *detail = fx_z63_theme_detail();
        if ((st == FX_Z63_THEME_APPLIED || st == FX_Z63_THEME_FAILED) && detail && detail[0]) {
            if (st == FX_Z63_THEME_APPLIED) o = theme_wide(o, end, u", ");
            o = theme_ascii(o, end, detail);
        }
    } else {
        int on = id == THEME_ORIG_TEXT ? now >= 0 && (uint32_t)now == n
                                       : now >= 0 && (uint32_t)now == slot;
        o = theme_wide(o, end, on ? u"> " : u"   ");
        if (id == THEME_ORIG_TEXT) o = theme_wide(o, end, li ? u"原廠外觀" : u"原厂外观");
        else o = theme_ascii(o, end, fx_z63_theme_name(slot));
    }
    *o = 0;
    return buf;
}

static uint16_t *cl_num(uint16_t *o, uint16_t *end, uint64_t v) {
    uint16_t t[24]; uint32_t k = 0u;
    do { t[k++] = (uint16_t)(u'0' + v % 10u); v /= 10u; } while (v && k < 24u);
    while (k && o < end) *o++ = t[--k];
    return o;
}

/* "A: 12个 340MB", "A: 3文件夹", "A: 空", "A: 无卡" */
static uint16_t *cl_card_text(uint16_t *o, uint16_t *end, uint32_t k, uint32_t li) {
    FxZ63CleanupCard c;
    fx_z63_cleanup_card(k, &c);
    if (o < end) *o++ = k ? u'B' : u'A';
    o = theme_wide(o, end, u": ");
    if (!c.present) return theme_wide(o, end, li ? u"無卡" : u"无卡");
    if (c.files) {
        o = cl_num(o, end, c.files);
        o = theme_wide(o, end, li ? u"個 " : u"个 ");
        o = cl_num(o, end, c.bytes >> 20);
        return theme_wide(o, end, u"MB");
    }
    if (c.dirs) { o = cl_num(o, end, c.dirs); return theme_wide(o, end, li ? u"資料夾" : u"文件夹"); }
    return theme_wide(o, end, u"空");
}

static const uint16_t *cleanup_text(FxZ63Menu *state, uint32_t id, uint32_t li) {
    uint32_t phase = fx_z63_cleanup_phase(), target = fx_z63_cleanup_target();
    switch (id) {
    case CLEANUP_TITLE_TEXT: return li ? u"清理記憶卡" : u"清理存储卡";
    case CLEANUP_KEEP_TEXT:
        return li ? u"保留: 外掛資料夾, SAPPLED, .zplugin" : u"保留: 插件文件夹, SAPPLED, .zplugin";
    case CLEANUP_TARGET_TEXT:
        if (target == 1u) return li ? u"記憶卡: 僅 CFexpress (A:)" : u"存储卡: 仅 CFexpress (A:)";
        if (target == 2u) return li ? u"記憶卡: 僅 SD (B:)" : u"存储卡: 仅 SD (B:)";
        return li ? u"記憶卡: 兩張卡" : u"存储卡: 两张卡";
    case CLEANUP_DELETE_TEXT:
        switch (phase) {
        case FX_Z63_CLEANUP_COUNTED:
            return fx_z63_cleanup_any() ? (li ? u"刪除 (按兩次 OK)" : u"删除 (按两次 OK)")
                                        : (li ? u"沒有可刪除的內容" : u"没有可删除的内容");
        case FX_Z63_CLEANUP_ARMED:
            return li ? u"再按一次 OK 立即刪除, 無法復原" : u"再按一次 OK 立即删除, 无法恢复";
        case FX_Z63_CLEANUP_DELETING: return li ? u"刪除中, 請勿關機" : u"删除中, 请勿关机";
        case FX_Z63_CLEANUP_DONE: return li ? u"完成, 請關機再開機" : u"完成, 请关机再开机";
        case FX_Z63_CLEANUP_UNSUPPORTED:
        case FX_Z63_CLEANUP_NO_WORKER: return li ? u"刪除 (不可用)" : u"删除 (不可用)";
        default: return li ? u"刪除 (先統計)" : u"删除 (先统计)";
        }
    default: break;
    }
    /* CLEANUP_COUNT_TEXT */
    switch (phase) {
    case FX_Z63_CLEANUP_IDLE: return li ? u"統計 (按 OK)" : u"统计 (按 OK)";
    case FX_Z63_CLEANUP_COUNTING: return li ? u"統計中..." : u"统计中...";
    case FX_Z63_CLEANUP_DELETING: return li ? u"刪除中..." : u"删除中...";
    case FX_Z63_CLEANUP_UNSUPPORTED: return li ? u"韌體不符, 不可用" : u"固件不符, 不可用";
    case FX_Z63_CLEANUP_NO_WORKER: return li ? u"不可用 (未啟動)" : u"不可用 (未启动)";
    default: break;
    }
    uint16_t *buf = state->cleanup_text[0], *o = buf, *end = buf + 55;
    if (phase == FX_Z63_CLEANUP_DONE) {
        uint32_t deleted = 0u, failed = 0u;
        fx_z63_cleanup_result(&deleted, &failed);
        o = theme_wide(o, end, li ? u"已刪除 " : u"已删除 ");
        o = cl_num(o, end, deleted);
        o = theme_wide(o, end, li ? u" 個檔案" : u" 个文件");
        if (failed) {
            o = theme_wide(o, end, li ? u", 失敗 " : u", 失败 ");
            o = cl_num(o, end, failed);
        }
    } else {                                             /* counted / armed */
        if (target != 2u) o = cl_card_text(o, end, 0u, li);
        if (target == 0u) o = theme_wide(o, end, u", ");
        if (target != 1u) o = cl_card_text(o, end, 1u, li);
    }
    *o = 0;
    return buf;
}

static const uint16_t *orient_text(uint32_t id, uint32_t li) {
    static const uint16_t orient_row[2][FX_Z63_VO_COUNT][24] = {
        {u"竖拍视频: 关闭", u"竖拍视频: 顺时针 90°", u"竖拍视频: 逆时针 90°",
         u"竖拍视频: 180°"},
        {u"直拍影片: 關閉", u"直拍影片: 順時針 90°", u"直拍影片: 逆時針 90°",
         u"直拍影片: 180°"},
    };
    static const uint16_t orient_choice[2][FX_Z63_VO_COUNT][2][28] = {
        {{u"✓ 关闭 (横向, 原厂)", u"关闭 (横向, 原厂)"},
         {u"✓ 顺时针旋转 90°", u"顺时针旋转 90°"},
         {u"✓ 逆时针旋转 90°", u"逆时针旋转 90°"},
         {u"✓ 旋转 180°", u"旋转 180°"}},
        {{u"✓ 關閉 (橫向, 原廠)", u"關閉 (橫向, 原廠)"},
         {u"✓ 順時針旋轉 90°", u"順時針旋轉 90°"},
         {u"✓ 逆時針旋轉 90°", u"逆時針旋轉 90°"},
         {u"✓ 旋轉 180°", u"旋轉 180°"}},
    };
    uint32_t mode = fx_z63_video_orient_mode();
    if (mode >= FX_Z63_VO_COUNT) mode = FX_Z63_VO_OFF;
    if (id == ORIENT_ROW_TEXT) return orient_row[li][mode];
    if (id == ORIENT_TITLE_TEXT) return li ? u"直拍影片 (播放時的方向)" : u"竖拍视频 (播放时的方向)";
    uint32_t index = id - ORIENT_OPT_TEXT;
    return orient_choice[li][index < FX_Z63_VO_COUNT ? index : 0u][mode == index ? 0u : 1u];
}

/* The core's message up to its " - " (the advice after it does not fit one row). */
static uint16_t *gd_ascii(uint16_t *o, uint16_t *end, const char *s) {
    while (*s && o < end && !(s[0] == ' ' && s[1] == '-' && s[2] == ' ')) *o++ = (uint16_t)(uint8_t)*s++;
    return o;
}

static const uint16_t *guide_text(FxZ63Menu *state, uint32_t id, uint32_t li) {
    uint32_t phase = fx_z63_guide_phase();
    switch (id) {
    case GUIDE_TITLE_TEXT: return li ? u"手持引導" : u"手持引导";
    case GUIDE_ONOFF_TEXT:
        if (phase == FX_Z63_GUIDE_UNUSABLE || phase == FX_Z63_GUIDE_NO_WORKER)
            return li ? u"引導: 不可用" : u"引导: 不可用";
        if (phase != FX_Z63_GUIDE_READY) return li ? u"引導: 準備中..." : u"引导: 准备中...";
        if (fx_z63_guide_on()) return li ? u"引導: 開啟" : u"引导: 开启";
        if (fx_z63_guide_partly()) return li ? u"引導: 部分開啟, 按 OK 關閉" : u"引导: 部分开启, 按 OK 关闭";
        return li ? u"引導: 關閉" : u"引导: 关闭";
    case GUIDE_PS_TEXT:
        return fx_z63_guide_ps_on() ? (li ? u"穩定像素位移: 開啟" : u"稳定像素位移: 开启")
                                    : (li ? u"穩定像素位移: 關閉" : u"稳定像素位移: 关闭");
    case GUIDE_SAVE_TEXT: {
        int32_t n = fx_z63_guide_saved();
        if (n == 0) return li ? u"儲存記錄 (按 OK)" : u"保存记录 (按 OK)";
        if (n == -23) return li ? u"未儲存: 請刪除以前的 GUIDE 檔案" : u"未保存: 请删除以前的 GUIDE 文件";
        if (n < 0) return li ? u"未儲存: 請先拍攝" : u"未保存: 请先拍摄";
        uint16_t *buf = state->guide_text[0], *o = buf, *end = buf + 71;
        o = theme_wide(o, end, li ? u"已儲存 GUIDE" : u"已保存 GUIDE");
        o = cl_num(o, end, (uint64_t)n);
        o = theme_wide(o, end, u".BIN");
        *o = 0;
        return buf;
    }
    default: break;
    }
    /* GUIDE_STATUS_TEXT */
    uint16_t *buf = state->guide_text[1], *o = buf, *end = buf + 71;
    char m[64];
    fx_z63_guide_message(m, sizeof m);
    o = theme_wide(o, end, li ? u"狀態: " : u"状态: ");
    if (fx_z63_guide_busy()) o = theme_wide(o, end, li ? u"正在切換..." : u"正在切换...");
    else if (phase == FX_Z63_GUIDE_NO_WORKER) o = theme_wide(o, end, li ? u"未啟動" : u"未启动");
    else if (phase == FX_Z63_GUIDE_WAITING || phase == FX_Z63_GUIDE_NOT_STARTED)
        o = theme_wide(o, end, li ? u"等待相機就緒" : u"等待相机就绪");
    else if (m[0]) o = gd_ascii(o, end, m);
    else {
        o = theme_wide(o, end, li ? u"上次連拍 " : u"上次连拍 ");
        o = cl_num(o, end, fx_z63_guide_shots());
        o = theme_wide(o, end, li ? u" 張" : u" 张");
    }
    *o = 0;
    return buf;
}

void fx_z63_menu_text(int32_t language, int32_t id, const uint16_t **text, uint32_t *bytes) {
    static const uint16_t title[] = u"Fenestra Z63-Ultra";
    static const uint16_t switch_txt[2][2][22] = {
        {u"Fenestra 总开关: 关闭", u"Fenestra 总开关: 开启"},
        {u"Fenestra 總開關: 關閉", u"Fenestra 總開關: 開啟"},
    };
    static const uint16_t status_on_prefix[2][12] = {u"状态: 已启用 ", u"狀態: 已啟用 "};
    static const uint16_t status_warn_prefix[2][14] = {u"状态: 部分失败 ", u"狀態: 部分異常 "};
    static const uint16_t status_slash[] = u"/";
    static const uint16_t status_misans[] = u" · MiSans";
    static const uint16_t status_stock_font[2][10] = {u" / 默认字体", u" / 預設字體"};
    static const uint16_t status_off[2][2][24] = {
        {u"状态: 已关闭 (默认模式)", u"状态: 已关闭 (回滚失败)"},
        {u"狀態: 已關閉 (預設模式)", u"狀態: 已關閉 (回滾異常)"},
    };
    static const uint16_t restore_txt[2][12] = {u"恢复默认设置", u"恢復預設設定"};
    static const uint16_t back[2][8] = {u"返回", u"返回"};
    static const uint16_t category_entry[4][2][16] = {
        {u"照片功能 >", u"相片功能 >"},
        {u"视频功能 >", u"短片功能 >"},
        {u"对焦与模型 >", u"對焦與模型 >"},
        {u"系统与调试 >", u"系統與偵錯 >"},
    };
    static const uint16_t category_title[4][2][12] = {
        {u"照片功能", u"相片功能"},
        {u"视频功能", u"短片功能"},
        {u"对焦与模型", u"對焦與模型"},
        {u"系统与调试", u"系統與偵錯"},
    };
    static const uint16_t feature_onoff[2][2][8] = {
        {u": 关闭", u": 开启"},
        {u": 關閉", u": 開啟"},
    };
    static const uint16_t h265_title[] = u"H.265 码率";
    static const uint16_t nraw_title[] = u"N-RAW 画质";
    static const uint16_t desq_title[] = u"变形镜头反压缩";
    static const uint16_t log_title[] = u"Log 类型";
    static const uint16_t nlonr_title[] = u"高 ISO 降噪";
    static const uint16_t va_title[] = u"View Assist";
    static const uint16_t prores_title[] = u"ProRes 422 视频质量";
    static const uint16_t h265_row[5][24] = {
        u"H.265 码率: 100%", u"H.265 码率: 60%", u"H.265 码率: 45%",
        u"H.265 码率: 30%", u"H.265 码率: 20%",
    };
    static const uint16_t nraw_row[4][24] = {
        [FX_Z63_NRAW_BASIC] = u"N-RAW 画质: 基础",
        [FX_Z63_NRAW_FINE] = u"N-RAW 画质: 精细",
        [FX_Z63_NRAW_NORMAL] = u"N-RAW 画质: 标准",
        [FX_Z63_NRAW_HIGH] = u"N-RAW 画质: 高画质",
    };
    static const uint16_t desq_row[8][24] = {
        u"变形反压缩: 关闭", u"变形反压缩: 1.25倍", u"变形反压缩: 1.30倍", u"变形反压缩: 1.33倍",
        u"变形反压缩: 1.50倍", u"变形反压缩: 1.60倍", u"变形反压缩: 1.80倍", u"变形反压缩: 2.00倍",
    };
    static const uint16_t log_row[3][24] = {
        u"Log 类型: N-Log", u"Log 类型: S-Log3", u"Log 类型: Log3G10",
    };
    static const uint16_t prores_row[4][28] = {
        u"ProRes 质量: HQ", u"ProRes 质量: Standard",
        u"ProRes 质量: LT", u"ProRes 质量: Proxy",
    };
    static const uint16_t opengate_row[FX_Z63_ITEM51_OG_TEXT_COUNT][32] = {
        u"[FX 3:2] 6048x4032 30p", u"[FX 3:2] 6048x4032 25p",
        u"[FX 3:2] 6048x4032 24p", u"[FX 3:2] 4032x2688 30p",
        u"[FX 3:2] 4032x2688 25p", u"[FX 3:2] 4032x2688 24p",
        u"[FX 3:2] 6048x4032 50p", u"[FX 3:2] 4032x2688 50p",
    };
    static const uint16_t h265_choice[5][2][16] = {
        {u"✓ 100%", u"100%"}, {u"✓ 60%", u"60%"}, {u"✓ 45%", u"45%"},
        {u"✓ 30%", u"30%"}, {u"✓ 20%", u"20%"},
    };
    static const uint16_t nraw_choice[4][2][16] = {
        {u"✓ 高画质", u"高画质"}, {u"✓ 精细", u"精细"},
        {u"✓ 标准", u"标准"}, {u"✓ 基础", u"基础"},
    };
    static const uint16_t desq_choice[8][2][16] = {
        {u"✓ 关闭", u"关闭"}, {u"✓ 1.25倍", u"1.25倍"}, {u"✓ 1.30倍", u"1.30倍"},
        {u"✓ 1.33倍", u"1.33倍"}, {u"✓ 1.50倍", u"1.50倍"}, {u"✓ 1.60倍", u"1.60倍"},
        {u"✓ 1.80倍", u"1.80倍"}, {u"✓ 2.00倍", u"2.00倍"},
    };
    static const uint16_t wav_title[] = u"卡内 WAV 快门声";
    static const uint16_t wav_row[5][24] = {
        u"卡内 WAV: 关闭", u"卡内 WAV: 1", u"卡内 WAV: 2",
        u"卡内 WAV: 3", u"卡内 WAV: 4",
    };
    static const uint16_t wav_choice[5][2][16] = {
        {u"✓ 关闭", u"关闭"}, {u"✓ WAV 1", u"WAV 1"},
        {u"✓ WAV 2", u"WAV 2"}, {u"✓ WAV 3", u"WAV 3"},
        {u"✓ WAV 4", u"WAV 4"},
    };
    static const uint16_t log_choice[3][2][16] = {
        {u"✓ N-Log", u"N-Log"}, {u"✓ S-Log3", u"S-Log3"},
        {u"✓ Log3G10", u"Log3G10"},
    };
    static const uint16_t nlonr_choice[4][2][16] = {
        {u"✓ 高", u"高"}, {u"✓ 标准", u"标准"},
        {u"✓ 低", u"低"}, {u"✓ 关闭", u"关闭"},
    };
    static const uint16_t va_choice[2][2][16] = {
        {u"✓ 关闭", u"关闭"}, {u"✓ 开启", u"开启"},
    };
    static const uint16_t bl_title[2][16] = {u"静态照片黑电平", u"靜態相片黑電平"};
    static const uint16_t bl_row[2][2][24] = {
        {u"静态照片黑电平: 关闭", u"静态照片黑电平: 开启"},
        {u"靜態相片黑電平: 關閉", u"靜態相片黑電平: 開啟"},
    };
    static const uint16_t bl_choice[2][2][2][12] = {
        {
            {u"✓ 关闭", u"关闭"},
            {u"✓ 开启", u"开启"},
        },
        {
            {u"✓ 關閉", u"關閉"},
            {u"✓ 開啟", u"開啟"},
        },
    };
    static const uint16_t prores_choice[4][18] = {
        u"ProRes 422 HQ", u"ProRes 422", u"ProRes 422 LT", u"ProRes 422 Proxy",
    };
    static const uint32_t nraw_option_tier[4] = {
        FX_Z63_NRAW_HIGH, FX_Z63_NRAW_FINE, FX_Z63_NRAW_NORMAL, FX_Z63_NRAW_BASIC,
    };
    static const uint32_t nlonr_option_level[4] = {
        FX_Z63_NLOG_NR_HIGH, FX_Z63_NLOG_NR_NORMAL,
        FX_Z63_NLOG_NR_LOW, FX_Z63_NLOG_NR_OFF,
    };
    static const uint16_t ai_row[2][16] = {
        u"AI 模型版本", u"AI 模型版本",
    };
    static const uint16_t ai_title[2][16] = {u"AF 主体模型", u"AF 主體模型"};
    static const uint16_t ai_stock[2][2][16] = {
        {u"✓ 原厂模型", u"原厂模型"}, {u"✓ 原廠模型", u"原廠模型"},
    };
    static const uint16_t ai_opt[2][2][16] = {
        {u"✓ 优化模型", u"优化模型"}, {u"✓ 最佳化模型", u"最佳化模型"},
    };
    static const uint16_t ai_v2[2][2][16] = {
        {u"✓ 鸟类 V2", u"鸟类 V2"}, {u"✓ 鳥類 V2", u"鳥類 V2"},
    };
    static const uint16_t ai_v3[2][2][16] = {
        {u"✓ 鸟类 V3", u"鸟类 V3"}, {u"✓ 鳥類 V3", u"鳥類 V3"},
    };
    static const uint16_t ai_v3_cal[2][2][16] = {
        {u"✓ 鸟类 V3_CAL", u"鸟类 V3_CAL"},
        {u"✓ 鳥類 V3_CAL", u"鳥類 V3_CAL"},
    };
    static const uint16_t ai_v4[2][2][16] = {
        {u"✓ 鸟类 V4", u"鸟类 V4"}, {u"✓ 鳥類 V4", u"鳥類 V4"},
    };
    static const uint16_t sdr_mode[2][8] = {u"SDR-H", u"SDR-J"};
    static const uint16_t sdr_title[2][16] = {u"SDR文件格式", u"SDR檔案格式"};
    static const uint16_t sdr_choice[2][2][16] = {
        {u"✓ JPEG", u"JPEG"}, {u"✓ HEIF", u"HEIF"},
    };
    static const uint16_t area_43_choice[2][16] = {u"✓ 4:3", u"4:3"};
    static const uint16_t area_239_choice[2][16] = {u"✓ 2.39:1", u"2.39:1"};
    static const uint16_t area_xpan_choice[2][20] = {u"✓ 65:24 (XPan)", u"65:24 (XPan)"};
    static const uint16_t raw_uncropped_row[2][2][24] = {
        {u"RAW 不裁切: 关闭", u"RAW 不裁切: 开启"},
        {u"RAW 不裁切: 關閉", u"RAW 不裁切: 開啟"},
    };

    static const uint16_t modules_row[2][6][16] = {
        {u"外部模块: 开启", u"外部模块: 下次开机开启", u"外部模块: 关闭",
         u"外部模块: 下次开机关闭", u"外部模块: 上次未正常关机", u"外部模块: 不可用"},
        {u"外部模組: 開啟", u"外部模組: 下次開機開啟", u"外部模組: 關閉",
         u"外部模組: 下次開機關閉", u"外部模組: 上次未正常關機", u"外部模組: 無法使用"},
    };

    FxZ63Menu *state = menu_state();
    if (state && id >= (int32_t)MODULE_ROW_TEXT_BASE && id < (int32_t)MODULE_ROW_TEXT_END) {
        static uint16_t module_text[FX_Z63_MODULE_ROWS_TOTAL][FX_Z63_MODULE_ROW_CHARS];
        uint16_t *out = module_text[id - (int32_t)MODULE_ROW_TEXT_BASE];
        if (!fx_z63_module_row_text((uint32_t)(id - (int32_t)MODULE_ROW_TEXT_BASE), out, FX_Z63_MODULE_ROW_CHARS) ||
            !out[0]) {
            out[0] = u'-';
            out[1] = 0u;
        }
        uint32_t length = 0u;
        while (out[length]) ++length;
        *text = out;
        *bytes = length * (uint32_t)sizeof(uint16_t);
        return;
    }
    if (state && id >= (int32_t)MODULE_TITLE_TEXT_BASE && id < (int32_t)MODULE_TITLE_TEXT_END) {
        static uint16_t title_text[FX_Z63_MODULE_ROW_OWNERS][FX_Z63_MODULE_TITLE_CHARS + 4u];
        uint16_t *out = title_text[id - (int32_t)MODULE_TITLE_TEXT_BASE];
        if (!fx_z63_module_title((uint32_t)(id - (int32_t)MODULE_TITLE_TEXT_BASE), out, FX_Z63_MODULE_TITLE_CHARS + 4u) ||
            !out[0]) {
            out[0] = u'-';
            out[1] = 0u;
        }
        uint32_t length = 0u;
        while (out[length]) ++length;
        *text = out;
        *bytes = length * (uint32_t)sizeof(uint16_t);
        return;
    }
    if (state && (id == (int32_t)CAT_MODULES_TEXT || id == (int32_t)MODULES_TITLE_TEXT)) {
        static const uint16_t modules_entry[2][2][12] = {
            {u"外部模块 >", u"外部模組 >"}, {u"外部模块", u"外部模組"},
        };
        *text = modules_entry[id == (int32_t)MODULES_TITLE_TEXT ? 1u : 0u][language == 9 ? 1u : 0u];
        uint32_t length = 0u;
        while ((*text)[length]) ++length;
        *bytes = length * (uint32_t)sizeof(uint16_t);
        return;
    }
    if (state && state->owner && id == (int32_t)MODULES_ROW_TEXT) {
        *text = modules_row[language == 9 ? 1u : 0u][modules_row_state(state->owner)];
        uint32_t length = 0u;
        while ((*text)[length]) ++length;
        *bytes = length * (uint32_t)sizeof(uint16_t);
        return;
    }
    if (state && fx_z63_pixel_shift_text(state->owner, language, id, text, bytes))
        return;
    if (state && id >= (int32_t)FX_Z63_AI_TEXT_ROW &&
        id < (int32_t)FX_Z63_AI_TEXT_END) {
        uint32_t li = language == 9 ? 1u : 0u;
        int slot = fx_z63_ai_subject_slot(fx_z63_ai_subject(state->owner));
        uint32_t active = slot >= 0
            ? fx_z63_ai_variant(state->owner, (uint32_t)slot)
            : (uint32_t)Z63_IPU_VARIANT_STOCK;
        uint32_t index = 0u;
        if (id == FX_Z63_AI_TEXT_ROW) {
            *text = ai_row[li];
        } else if (id == FX_Z63_AI_TEXT_TITLE) {
            *text = ai_title[li];
        } else if (id == FX_Z63_AI_TEXT_BACK) {
            *text = back[li];
        } else {
            const uint16_t (*choice)[2][16] = 0;
            uint32_t variant = 0u;
            uint32_t want_slot = (uint32_t)Z63_IPU_SLOT_BIRD;
            if (id == FX_Z63_AI_TEXT_STOCK) {
                choice = ai_stock;
            } else if (id == FX_Z63_AI_TEXT_OPT) {
                choice = ai_opt;
                variant = (uint32_t)Z63_IPU_VARIANT_OPT;
            } else if (id == FX_Z63_AI_TEXT_BIRD_V2) {
                choice = ai_v2;
                variant = (uint32_t)Z63_IPU_VARIANT_BIRD_V2;
            } else if (id == FX_Z63_AI_TEXT_BIRD_V3) {
                choice = ai_v3;
                variant = (uint32_t)Z63_IPU_VARIANT_BIRD_V3;
            } else if (id == FX_Z63_AI_TEXT_BIRD_V3_CAL) {
                choice = ai_v3_cal;
                variant = (uint32_t)Z63_IPU_VARIANT_BIRD_V3_CAL;
            } else if (id == FX_Z63_AI_TEXT_BIRD_V4) {
                choice = ai_v4;
                variant = (uint32_t)Z63_IPU_VARIANT_BIRD_V4;
            }
            if (choice) {
                if (id == FX_Z63_AI_TEXT_STOCK) {
                    index = (slot < 0 || active == (uint32_t)Z63_IPU_VARIANT_STOCK)
                                ? 0u : 1u;
                } else if (id == FX_Z63_AI_TEXT_OPT) {
                    index = (slot >= 0 && (uint32_t)slot != want_slot &&
                             active == variant) ? 0u : 1u;
                } else {
                    index = ((uint32_t)slot == want_slot && active == variant)
                                ? 0u : 1u;
                }
                *text = choice[li][index];
            } else {
                *text = back[li];
            }
        }
        uint32_t length = 0u;
        while ((*text)[length]) ++length;
        *bytes = length * (uint32_t)sizeof(uint16_t);
        return;
    }
    if (state && id >= (int32_t)THEME_TITLE_TEXT && id < (int32_t)GUIDE_TEXT_END) {
        uint32_t tli = language == 9 ? 1u : 0u;
        *text = id < (int32_t)THEME_TEXT_END ? theme_text(state, (uint32_t)id, tli)
              : id < (int32_t)CLEANUP_TEXT_END ? cleanup_text(state, (uint32_t)id, tli)
              : id < (int32_t)ORIENT_TEXT_END ? orient_text((uint32_t)id, tli)
                                              : guide_text(state, (uint32_t)id, tli);
        uint32_t length = 0u;
        while ((*text)[length]) ++length;
        *bytes = length * (uint32_t)sizeof(uint16_t);
        return;
    }
    if (id >= (int32_t)FENESTRA_TEXT && id < (int32_t)VIDEO_HELP_END && state) {
        uint32_t li = language == 9 ? 1u : 0u;
        if (id >= (int32_t)FX_Z63_AF_OVERLAY_TEXT_BASE &&
            id < (int32_t)(FX_Z63_AF_OVERLAY_TEXT_BASE + FX_Z63_AF_OVERLAY_TEXT_COUNT)) {
            (void)fx_z63_af_overlay_menu_text(language, id, text, bytes);
            return;
        } else if (id >= (int32_t)EXT_TEXT_BASE && id < (int32_t)EXT_TEXT_END) {
            uint32_t slot_idx = (uint32_t)id - EXT_TEXT_BASE;
            if (slot_idx < Z63_GATE_MAX_FEATURES &&
                state->owner->ext_rows[slot_idx].in_use &&
                state->owner->ext_rows[slot_idx].visible) {
                *text = ext_feature_label(state->owner->ext_rows[slot_idx].desc.id_code, li);
            } else {
                *text = u"";
            }
        } else if (id >= (int32_t)VIDEO_HELP) {
            static const uint16_t *const help[] = {
                u"画质与文件大小均衡。", u"码率较低，文件较小。", u"低码率，适合代理剪辑。",
                u"后期调色时选用 S-Log3。", u"后期调色时选用 Log3G10。",
            };
            *text = help[(uint32_t)id - VIDEO_HELP];
        } else if (id >= (int32_t)CAT_ROW_TEXT_BASE && id < (int32_t)CAT_ROW_TEXT_END) {
            uint32_t slot_idx = (uint32_t)id - CAT_ROW_TEXT_BASE;
            const z63_fenestra_adapter_t *ad = &state->owner->fenestra_adapter;
            if (slot_idx < ad->gate.count && ad->gate.entries[slot_idx].registered) {
                uint16_t *buf = state->category_buf[slot_idx];
                uint32_t pos = append_u16(buf, CATEGORY_BUF_CHARS, 0u,
                                          ext_feature_label(
                                              ad->gate.entries[slot_idx].desc.id_code, li));
                int on = z63_fenestra_adapter_feature_enabled(
                    ad, ad->gate.entries[slot_idx].desc.id_code);
                (void)append_u16(buf, CATEGORY_BUF_CHARS, pos,
                                 feature_onoff[li][on ? 1u : 0u]);
                *text = buf;
            } else {
                *text = u"";
            }
        } else if (id == H265_TITLE_TEXT) {
            *text = h265_title;
        } else if (id == NRAW_TITLE_TEXT) {
            *text = nraw_title;
        } else if (id == DESQ_TITLE_TEXT) {
            *text = desq_title;
        } else if (id == WAV_TITLE_TEXT) {
            *text = wav_title;
        } else if (id == LOG_TITLE_TEXT) {
            *text = log_title;
        } else if (id == NLONR_TITLE_TEXT) {
            *text = nlonr_title;
        } else if (id == VA_TITLE_TEXT) {
            *text = va_title;
        } else if (id == PRORES_TITLE_TEXT) {
            *text = prores_title;
        } else if (id == H265_ROW_TEXT) {
            uint32_t tier = h265_current(state);
            *text = h265_row[tier < 5u ? tier : 0u];
        } else if (id == NRAW_ROW_TEXT) {
            uint32_t tier = nraw_current(state);
            *text = nraw_row[tier <= FX_Z63_NRAW_HIGH ? tier : FX_Z63_NRAW_HIGH];
        } else if (id == DESQ_ROW_TEXT) {
            uint32_t ratio = fx_z63_item51_desq_ratio(state->owner);
            *text = desq_row[ratio < FX_Z63_DESQ_COUNT ? ratio : 0u];
        } else if (id == WAV_ROW_TEXT) {
            uint32_t selected = fx_z63_wav_shutter_selected(state->owner);
            *text = wav_row[selected <= FX_Z63_WAV_SHUTTER_PRESETS ? selected : 0u];
        } else if (id == LOG_ROW_TEXT) {
            uint32_t type = log_current(state);
            *text = log_row[type < FX_Z63_LOG_COUNT ? type : FX_Z63_LOG_NLOG];
        } else if (id == BL_TITLE_TEXT) {
            *text = bl_title[li];
        } else if (id == BL_ROW_TEXT) {
            uint32_t on = fx_z63_item51_blacklevel_stills(state->owner);
            *text = bl_row[li][on ? 1u : 0u];
        } else if (id == BL_OFF_TEXT) {
            uint32_t on = fx_z63_item51_blacklevel_stills(state->owner);
            *text = bl_choice[li][0u][on ? 1u : 0u];
        } else if (id == BL_ON_TEXT) {
            uint32_t on = fx_z63_item51_blacklevel_stills(state->owner);
            *text = bl_choice[li][1u][on ? 0u : 1u];
        } else if (id == PRORES_ROW_TEXT) {
            uint32_t grade = prores_current(state);
            *text = prores_row[grade < 4u ? grade : 0u];
        } else if (id >= (int32_t)H265_OPT_TEXT && id < (int32_t)H265_OPT_TEXT + 5) {
            uint32_t index = (uint32_t)id - H265_OPT_TEXT;
            *text = h265_choice[index][h265_current(state) == index ? 0u : 1u];
        } else if (id >= (int32_t)PRORES_OPT_TEXT && id < (int32_t)PRORES_OPT_TEXT + 4) {
            uint32_t index = (uint32_t)id - PRORES_OPT_TEXT;
            *text = prores_choice[index];
        } else if (id >= (int32_t)NRAW_OPT_TEXT && id < (int32_t)NRAW_OPT_TEXT + 4) {
            uint32_t index = (uint32_t)id - NRAW_OPT_TEXT;
            *text = nraw_choice[index][nraw_current(state) == nraw_option_tier[index] ? 0u : 1u];
        } else if (id >= (int32_t)DESQ_OPT_TEXT && id < (int32_t)DESQ_OPT_TEXT + 8) {
            uint32_t index = (uint32_t)id - DESQ_OPT_TEXT;
            *text = desq_choice[index][
                fx_z63_item51_desq_ratio(state->owner) == index ? 0u : 1u];
        } else if (id >= (int32_t)WAV_OPT_TEXT && id < (int32_t)WAV_OPT_TEXT + 5) {
            uint32_t index = (uint32_t)id - WAV_OPT_TEXT;
            *text = wav_choice[index][
                fx_z63_wav_shutter_selected(state->owner) == index ? 0u : 1u];
        } else if (id >= (int32_t)LOG_OPT_TEXT && id < (int32_t)LOG_OPT_TEXT + (int32_t)FX_Z63_LOG_COUNT) {
            uint32_t index = (uint32_t)id - LOG_OPT_TEXT;
            *text = log_choice[index][1];
        } else if (id >= (int32_t)NLONR_OPT_TEXT &&
                   id < (int32_t)NLONR_OPT_TEXT + (int32_t)FX_Z63_NLOG_NR_COUNT) {
            uint32_t index = (uint32_t)id - NLONR_OPT_TEXT;
            *text = nlonr_choice[index][
                nlog_nr_current(state) == nlonr_option_level[index] ? 0u : 1u];
        } else if (id >= (int32_t)VA_OPT_TEXT &&
                   id < (int32_t)VA_OPT_TEXT + (int32_t)FX_Z63_VIEW_ASSIST_COUNT) {
            uint32_t index = (uint32_t)id - VA_OPT_TEXT;
            *text = va_choice[index][va_current(state) == index ? 0u : 1u];
        } else if (id == SDR_MODE_TEXT) {
            *text = sdr_mode[fx_z63_photo_tools_sdr_heif(state->owner) ? 0u : 1u];
        } else if (id == SDR_TITLE_TEXT) {
            *text = sdr_title[li];
        } else if (id >= (int32_t)SDR_OPT_TEXT && id < (int32_t)SDR_OPT_TEXT + 2) {
            uint32_t index = (uint32_t)id - SDR_OPT_TEXT;
            uint32_t heif = fx_z63_photo_tools_sdr_heif(state->owner) ? 1u : 0u;
            *text = sdr_choice[index][(index == heif) ? 0u : 1u];
        } else if (id == AREA_43_TEXT) {
            *text = area_43_choice[
                fx_z63_photo_tools_image_area(state->owner) == FX_Z63_PHOTO_AREA_43 ? 0u : 1u];
        } else if (id == AREA_239_TEXT) {
            *text = area_239_choice[
                fx_z63_photo_tools_image_area(state->owner) == FX_Z63_PHOTO_AREA_239 ? 0u : 1u];
        } else if (id == AREA_XPAN_TEXT) {
            *text = area_xpan_choice[
                fx_z63_photo_tools_image_area(state->owner) == FX_Z63_PHOTO_AREA_6524 ? 0u : 1u];
        } else if (id == RAW_UNCROP_ROW_TEXT) {
            *text = raw_uncropped_row[li][
                fx_z63_photo_tools_raw_uncropped(state->owner) ? 1u : 0u];
        } else if (id >= (int32_t)OG_OPT_TEXT &&
                   id < (int32_t)OG_OPT_TEXT + (int32_t)FX_Z63_ITEM51_OG_TEXT_COUNT) {
            uint32_t index = (uint32_t)id - OG_OPT_TEXT;
            *text = opengate_row[index];
        } else {
            switch (id) {
            case FENESTRA_TEXT:
                *text = title;
                break;
            case MASTER_SWITCH_TEXT: {
                int on = atomic_load_explicit(&state->owner->fenestra_master_on,
                                              memory_order_acquire) != 0u;
                *text = switch_txt[li][on ? 1u : 0u];
                break;
            }
            case MASTER_STATUS_TEXT: {
                const z63_fenestra_adapter_t *ad = &state->owner->fenestra_adapter;
                if (!ad->gate.master_on) {
                    uint32_t bad = ad->gate.failed_rollback_mask != 0u ? 1u : 0u;
                    *text = status_off[li][bad];
                } else {
                    uint32_t visible = visible_feature_mask(ad);
                    uint32_t armed = popcount32(ad->gate.armed_mask & visible);
                    uint32_t total = popcount32(visible);
                    uint32_t warn = ((ad->gate.failed_arm_mask | ad->gate.failed_row_mask) &
                                     visible) != 0u;
                    uint32_t pos = 0u;
                    pos = append_u16(state->status_buf, 64u, pos,
                                     warn ? status_warn_prefix[li] : status_on_prefix[li]);
                    pos = append_u32(state->status_buf, 64u, pos, armed);
                    pos = append_u16(state->status_buf, 64u, pos, status_slash);
                    pos = append_u32(state->status_buf, 64u, pos, total);
                    (void)append_u16(state->status_buf, 64u, pos,
                                     ad->font_armed ? status_misans : status_stock_font[li]);
                    *text = state->status_buf;
                }
                break;
            }
            case RESTORE_FACTORY_TEXT:
                *text = restore_txt[li];
                break;
            case CAT_PHOTO_TEXT:
                *text = category_entry[0u][li];
                break;
            case CAT_VIDEO_TEXT:
                *text = category_entry[1u][li];
                break;
            case CAT_FOCUS_TEXT:
                *text = category_entry[2u][li];
                break;
            case CAT_SYSTEM_TEXT:
                *text = category_entry[3u][li];
                break;
            case CAT_PHOTO_TITLE_TEXT:
                *text = category_title[0u][li];
                break;
            case CAT_VIDEO_TITLE_TEXT:
                *text = category_title[1u][li];
                break;
            case CAT_FOCUS_TITLE_TEXT:
                *text = category_title[2u][li];
                break;
            case CAT_SYSTEM_TITLE_TEXT:
                *text = category_title[3u][li];
                break;
            case BACK_TEXT:
            default:
                *text = back[li];
                break;
            }
        }
        uint32_t length = 0u;
        while ((*text)[length]) ++length;
        *bytes = length * (uint32_t)sizeof(uint16_t);
        return;
    }
    fx_z63_text_original(language, id, text, bytes);
}

/* All Fenestra-added text IDs (>= stock text count) use fid 2 (ZH_CN), which
 * the C2.01 Port replaces with the MiSans HIF when master switch is on. */
int fx_z63_menu_font(int32_t language, int32_t id) {
    FxZ63PortState *owner = fx_z63_port_state();
    if (owner && id >= (int32_t)FENESTRA_TEXT &&
        atomic_load_explicit(&owner->font_active, memory_order_acquire))
        return (int)Z63_FONT_FID_ZH_CN;
    return fx_z63_font_original(language, id);
}

uint64_t fx_z63_menu_navigate(uint32_t page) {
    if (page == PRORES_OPTION_PAGE || page == LOG_OPTION_PAGE) return 0u;
#if defined(__aarch64__)
    FxZ63Menu *state = menu_state();
    if (state && (page == FENESTRA_PAGE || page == PHOTO_CATEGORY_PAGE ||
                  page == VIDEO_CATEGORY_PAGE || page == FOCUS_CATEGORY_PAGE ||
                  page == SYSTEM_CATEGORY_PAGE || modules_page(page)))
        return ((uint64_t (*)(uint32_t, uint32_t))(uintptr_t)0x403be714u)(2u, page);
    if (state && fx_z63_item51_master(&state->owner->item51)) {
        int enabled = 0;
        if (state->video_installed) {
            enabled =
                (page == H265_OPTION_PAGE &&
                 fx_z63_fenestra_feature_allowed(state->owner, "h265_quality")) ||
                (page == NRAW_OPTION_PAGE &&
                 fx_z63_fenestra_feature_allowed(state->owner, "nraw_tier")) ||
                (page == DESQ_OPTION_PAGE &&
                 fx_z63_fenestra_feature_allowed(state->owner, "desqueeze")) ||
                (page == NLONR_OPTION_PAGE &&
                 fx_z63_fenestra_feature_allowed(state->owner, "item51.nlog_nr")) ||
                (page == ORIENT_OPTION_PAGE &&
                 (state->video_feature_mask & FX_Z63_VIDEO_FEATURE_ORIENT) != 0u);
        }
        if (!enabled && state->monitor_installed) {
            enabled = (page == VA_OPTION_PAGE &&
                       fx_z63_fenestra_feature_allowed(state->owner, "item51.view_assist")) ||
                      (page == BL_OPTION_PAGE && state->bl_installed);
        }
        if (enabled)
            return ((uint64_t (*)(uint32_t, uint32_t))(uintptr_t)0x403be714u)(2u, page);
    }
    if (state && page == FX_Z63_AI_MODEL_PAGE && fx_z63_ai_allowed(state->owner))
        return ((uint64_t (*)(uint32_t, uint32_t))(uintptr_t)0x403be714u)(2u, page);
    if (state && fx_z63_af_overlay_allowed(state->owner) &&
        page == FX_Z63_AF_OVERLAY_PAGE)
        return ((uint64_t (*)(uint32_t, uint32_t))(uintptr_t)0x403be714u)(2u, page);
    if (state && (page == FX_Z63_PIXEL_PAGE || page == FX_Z63_PIXEL_FRAMES_PAGE) &&
        fx_z63_pixel_shift_allowed(state->owner))
        return ((uint64_t (*)(uint32_t, uint32_t))(uintptr_t)0x403be714u)(2u, page);
    if (state && state->sound_installed &&
        fx_z63_wav_shutter_allowed(state->owner) && page == WAV_OPTION_PAGE)
        return ((uint64_t (*)(uint32_t, uint32_t))(uintptr_t)0x403be714u)(2u, page);
    if (state && page == THEME_PAGE && fx_z63_theme_allowed(state->owner))
        return ((uint64_t (*)(uint32_t, uint32_t))(uintptr_t)0x403be714u)(2u, page);
    if (state && page == CLEANUP_PAGE && fx_z63_cleanup_allowed(state->owner))
        return ((uint64_t (*)(uint32_t, uint32_t))(uintptr_t)0x403be714u)(2u, page);
    if (state && page == GUIDE_PAGE && fx_z63_guide_allowed(state->owner))
        return ((uint64_t (*)(uint32_t, uint32_t))(uintptr_t)0x403be714u)(2u, page);
    if (custom_option_page(page) || page == FX_Z63_PHOTO_SDR_PAGE || page == THEME_PAGE ||
        page == CLEANUP_PAGE || page == GUIDE_PAGE ||
        page == WAV_OPTION_PAGE ||
        page == FX_Z63_AI_MODEL_PAGE || page == FX_Z63_AF_OVERLAY_PAGE ||
        page == FX_Z63_PIXEL_PAGE || page == FX_Z63_PIXEL_FRAMES_PAGE ||
        page == PHOTO_CATEGORY_PAGE || page == VIDEO_CATEGORY_PAGE ||
        page == FOCUS_CATEGORY_PAGE || page == SYSTEM_CATEGORY_PAGE || modules_page(page))
        return 0u;
#else
    if (page == FX_Z63_AI_MODEL_PAGE || page == FX_Z63_AF_OVERLAY_PAGE ||
        page == FX_Z63_PIXEL_PAGE || page == FX_Z63_PIXEL_FRAMES_PAGE)
        return 0u;
#endif
    return fx_z63_navigate_original(page);
}

int fx_z63_menu_snapshot(FxZ63DebugMenu *out) {
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    FxNativePage *page = setup();
    out->page_identity = page ? (uint64_t)page->identity : 0u;
    out->descriptor = (uint64_t)atomic_load_explicit(descriptor(), memory_order_acquire);
    FxZ63Menu *state = menu_state();
    if (state) {
        out->installed = 1u;
        out->rows = state->descriptor.count;
        out->catalog = state->owner
            ? (uint32_t)atomic_load_explicit(&state->owner->fenestra_master_on, memory_order_acquire)
            : 0u;
    }
    return 1;
}
