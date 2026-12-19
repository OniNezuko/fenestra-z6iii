/* Built-in interface themes (界面风格): the theme loader of
 * z6iii-theme-loader (theme/theme_core.c, MPL-2.0, unchanged) run by the
 * Port instead of by theme.wlm.
 *
 * A worker task waits for the camera UI, lists A:\FENESTRA\THEMES\*.Z6T and
 * applies the theme saved in A:\FENESTRA\THEME.CFG (the module's file, same
 * format). The Setup menu row 界面风格 opens a page listing the themes; a
 * choice is applied by the worker and saved. Code words and the handler pages
 * (0x416fd000, 0x416fe000) are written through the Port-owned patch helpers,
 * so no module can take them. While A:\FENESTRA\PLUGINS\theme.wlm is on the
 * card the module keeps the theme and the built-in stays off. */
#include "theme_builtin.h"
#include "fenestra_gate.h"
#include "item51.h"
#include "module_api.h"
#include "port.h"
#include "storage_paths.h"
#include "../../card_boot_native.h"
#include "theme/common/host.h"

#include <stdatomic.h>

uint32_t theme_list(const struct host *a);
const char *theme_label(uint32_t i);
uint32_t theme_key(uint32_t i);
int32_t theme_now(void);
int32_t theme_apply_at(const struct host *a, uint32_t i, uint32_t *warn);
char *theme_reason(char *o, int32_t q, uint32_t warn);
void theme_note(const char *line);
void theme_log_save(const struct host *a);

#define THEME_MODULE_PATH FX_Z63_CONFIG_DIR "\\PLUGINS\\theme.wlm"
#define THEME_CFG_MAGIC UINT32_C(0x4654365a)    /* 'Z6TF', as theme.wlm wrote it */
#define THEME_CAVE_BEGIN UINT64_C(0x416f6000)
#define THEME_CAVE_END UINT64_C(0x41800000)

static _Atomic uint32_t theme_state_word;
static _Atomic uint32_t theme_gen;
static _Atomic uint32_t theme_req;           /* 0 none, index + 1, or RELOAD/RESTORE/ORIGINAL */
static _Atomic uint32_t theme_started;
static _Atomic int32_t theme_cur = -1;
static _Atomic uint32_t theme_n;
static char theme_names[FX_Z63_THEME_MAX][FX_Z63_THEME_NAME_CHARS];
static char theme_why[96];

int fx_z63_theme_allowed(const FxZ63PortState *port)
{
    return port && fx_z63_item51_master(&port->item51) &&
        fx_z63_fenestra_feature_allowed(port, FX_Z63_THEME_FEATURE_ID);
}

uint32_t fx_z63_theme_generation(void)
{
    return atomic_load_explicit(&theme_gen, memory_order_acquire);
}

uint32_t fx_z63_theme_count(void)
{
    uint32_t n = atomic_load_explicit(&theme_n, memory_order_acquire);
    return n <= FX_Z63_THEME_MAX ? n : 0u;
}

const char *fx_z63_theme_name(uint32_t index)
{
    return index < fx_z63_theme_count() ? theme_names[index] : "";
}

int32_t fx_z63_theme_current(void)
{
    return atomic_load_explicit(&theme_cur, memory_order_acquire);
}

uint32_t fx_z63_theme_state(void)
{
    return atomic_load_explicit(&theme_state_word, memory_order_acquire);
}

const char *fx_z63_theme_detail(void)
{
    return theme_why;
}

void fx_z63_theme_request(uint32_t index)
{
    if (!atomic_load_explicit(&theme_started, memory_order_acquire))
        return;
    atomic_store_explicit(&theme_req, index >= FX_Z63_THEME_ORIGINAL ? index : index + 1u,
                          memory_order_release);
}

void fx_z63_theme_arm(FxZ63PortState *port)
{
    (void)port;
    fx_z63_theme_request(FX_Z63_THEME_RESTORE);
}

void fx_z63_theme_rollback(FxZ63PortState *port)
{
    (void)port;
    fx_z63_theme_request(FX_Z63_THEME_ORIGINAL);
}

#if defined(__aarch64__)
static FxZ63PortState *theme_port;
extern int32_t fx_z63_journal_native_open(const char *, uint32_t, uint32_t);
extern uint32_t fx_z63_journal_native_write(int32_t, const void *, uint32_t,
                                            uint32_t *, void *);
#define THEME_CARD_SEEK UINT64_C(0x402e38bc)  /* camera.card.seek64 */

static struct host theme_host;

static void publish(uint32_t state)
{
    atomic_store_explicit(&theme_state_word, state, memory_order_release);
    atomic_fetch_add_explicit(&theme_gen, 1u, memory_order_acq_rel);
}

static void snapshot(uint32_t count)
{
    if (count > FX_Z63_THEME_MAX) count = FX_Z63_THEME_MAX;
    atomic_store_explicit(&theme_n, 0u, memory_order_release);
    for (uint32_t i = 0u; i < count; ++i) {
        const char *s = theme_label(i);
        uint32_t k = 0u;
        for (; s && s[k] && k + 1u < FX_Z63_THEME_NAME_CHARS; ++k) theme_names[i][k] = s[k];
        theme_names[i][k] = 0;
    }
    atomic_store_explicit(&theme_n, count, memory_order_release);
    atomic_store_explicit(&theme_cur, theme_now(), memory_order_release);
}

static int full_path(char *out, uint32_t cap, const char *path)
{
    static const char root[] = FX_Z63_CONFIG_DIR "\\";
    uint32_t n = 0u;
    for (; root[n]; ++n) out[n] = root[n];
    for (uint32_t i = 0u; path[i]; ++i) {
        if (n + 2u > cap) return 0;
        out[n++] = path[i] == '/' ? '\\' : path[i];
    }
    out[n] = 0;
    return 1;
}

static int h_open(const char *path, int mode)
{
    char full[96];
    if (!path || !full_path(full, sizeof full, path)) return -1;
    if (mode == HOST_WRITE) return fx_z63_journal_native_open(full, 0x301u, 0u);
    return fx_card_boot_open(0, full, FX_TEXT_READ);
}

static int h_read(int fd, void *buf, uint32_t len)
{
    uint32_t done = 0u;
    if (fx_card_boot_read_native(0, fd, buf, len, &done) != 0u || done > len || done > 0x7fffffffu)
        return -1;
    return (int)done;
}

static int h_write(int fd, const void *buf, uint32_t len)
{
    uint32_t done = 0u;
    if (fx_z63_journal_native_write(fd, buf, len, &done, 0) != 0u || done > len || done > 0x7fffffffu)
        return -1;
    return (int)done;
}

static int h_seek(int fd, int64_t offset)
{
    uint64_t at = 0u;
    uint32_t (*seek)(int32_t, int64_t, uint32_t, uint64_t *) =
        (uint32_t (*)(int32_t, int64_t, uint32_t, uint64_t *))(uintptr_t)THEME_CARD_SEEK;
    if (!seek(fd, offset, 0u, &at) || at > 0x7fffffffu) return -1;
    return (int)at;
}

static int h_close(int fd) { return fx_card_boot_close(0, fd) ? -1 : 0; }

static int32_t h_menu(const char *t, const char *const *r, uint32_t n, uint32_t s)
{
    (void)t; (void)r; (void)n; (void)s;
    return HOST_BACK;
}

static void h_sleep(uint32_t ms) { (void)fx_card_boot_wait_ms(0, ms); }

/* Up to 64 bytes inside one line: a handler page, or firmware code words. */
static int h_patch(void *address, const void *bytes, uint32_t len)
{
    uint64_t at = (uint64_t)(uintptr_t)address;
    if (!bytes || !len || (len & 3u) || len > 64u || (at & 3u)) return -1;
    if (at >= THEME_CAVE_BEGIN && at < THEME_CAVE_END)
        return fx_z63_port_cave_write(at, bytes, len) == FX_OK ? 0 : -1;
    const uint8_t *b = (const uint8_t *)bytes;
    for (uint32_t i = 0u; i < len; i += 4u) {
        uint32_t want = (uint32_t)b[i] | (uint32_t)b[i + 1u] << 8 |
                        (uint32_t)b[i + 2u] << 16 | (uint32_t)b[i + 3u] << 24;
        uint32_t now = *(volatile const uint32_t *)(uintptr_t)(at + i);
        if (fx_z63_port_text_word(at + i, now, want) != FX_OK) return -1;
    }
    return 0;
}

static uint32_t cfg_load(void)
{
    uint32_t v[3] = {0u, 0u, 0u};
    int fd = h_open("THEME.CFG", HOST_READ);
    if (fd < 0) return 0u;
    int n = h_read(fd, v, sizeof v);
    (void)h_close(fd);
    return n == (int)sizeof v && v[0] == THEME_CFG_MAGIC && v[2] == ~v[1] ? v[1] : 0u;
}

static void cfg_save(uint32_t key)
{
    uint32_t v[3] = {THEME_CFG_MAGIC, key, ~key};
    int fd = h_open("THEME.CFG", HOST_WRITE);
    if (fd < 0) return;
    (void)h_write(fd, v, sizeof v);
    (void)h_close(fd);
}

static int32_t apply_index(uint32_t index, uint32_t count, int save)
{
    uint32_t warn = 0u;
    publish(FX_Z63_THEME_APPLYING);
    int32_t q = theme_apply_at(&theme_host, index, &warn);
    char *e = theme_reason(theme_why, q, warn);
    if (e) *e = 0; else theme_why[0] = 0;
    if (!q && save) cfg_save(theme_key(index));
    snapshot(count);
    publish(q ? FX_Z63_THEME_FAILED : FX_Z63_THEME_APPLIED);
    return q;
}

static uint32_t theme_listed;   /* worker only: count, valid once listed */
static int theme_have_list;

static void list_themes(void)
{
    publish(FX_Z63_THEME_LISTING);
    theme_listed = theme_list(&theme_host);
    theme_have_list = 1;
    theme_why[0] = 0;
    snapshot(theme_listed);
    publish(FX_Z63_THEME_APPLIED);
}

/* The saved choice (THEME.CFG), or nothing when none is saved or it is gone. */
static void restore_saved(void)
{
    uint32_t saved = cfg_load();
    if (!saved) return;
    for (uint32_t i = 0u; i < theme_listed; ++i) {
        if (theme_key(i) != saved) continue;
        int32_t now = theme_now();
        if (now >= 0 && (uint32_t)now == i) return;          /* already shown */
        /* the firmware's own tables may still be settling: retry a refusal for a while */
        for (uint32_t k = 0u; k < 20u; ++k) {
            if (apply_index(i, theme_listed, 0) != -4) break;
            h_sleep(500u);
        }
        return;
    }
}

static void theme_worker(void *context)
{
    (void)context;
    for (uint32_t t = 0u; t < 1800u && !fx_z63_ui_ready(); ++t)   /* up to ~3 minutes */
        h_sleep(100u);
    if (!fx_z63_ui_ready()) { publish(FX_Z63_THEME_OFF); return; }
    if (fx_z63_theme_allowed(theme_port)) {
        list_themes();
        restore_saved();
    } else {
        publish(FX_Z63_THEME_OFF);
    }
    for (;;) {
        h_sleep(100u);
        uint32_t r = atomic_exchange_explicit(&theme_req, 0u, memory_order_acq_rel);
        if (!r) continue;
        int allowed = fx_z63_theme_allowed(theme_port);
        if (r == FX_Z63_THEME_ORIGINAL) {
            /* feature off: the original look, the saved choice stays */
            if (theme_have_list && theme_now() >= 0 && (uint32_t)theme_now() != theme_listed)
                (void)apply_index(theme_listed, theme_listed, 0);
            publish(FX_Z63_THEME_OFF);
            continue;
        }
        if (!allowed) continue;
        if (r == FX_Z63_THEME_RELOAD) { list_themes(); continue; }
        if (r == FX_Z63_THEME_RESTORE) {
            if (!theme_have_list) list_themes();
            else publish(FX_Z63_THEME_APPLIED);
            restore_saved();
            continue;
        }
        if (!theme_have_list) list_themes();
        uint32_t index = r - 1u;
        if (index > theme_listed) continue;
        int32_t now = theme_now();
        if (now >= 0 && (uint32_t)now == index) {
            cfg_save(theme_key(index));
            snapshot(theme_listed);
            publish(FX_Z63_THEME_APPLIED);
            continue;
        }
        (void)apply_index(index, theme_listed, 1);
    }
}

void fx_z63_theme_prepare(FxZ63PortState *port)
{
    if (!port || atomic_load_explicit(&theme_started, memory_order_acquire))
        return;
    int fd = fx_card_boot_open(0, THEME_MODULE_PATH, FX_TEXT_READ);
    if (fd >= 0) {                      /* the module keeps the theme */
        (void)fx_card_boot_close(0, fd);
        return;
    }
    theme_port = port;
    theme_host = (struct host){
        .open = h_open, .read = h_read, .write = h_write, .seek = h_seek, .close = h_close,
        .dir_names = 0, .menu = h_menu, .sleep_ms = h_sleep, .patch_code = h_patch,
        .autorun_listed = 1, .autorun = 1, .card_root = {'A', ':', '\\', 0}, .folder = "FENESTRA",
    };
    enum { STACK = 32768u };
    void *allocation = fx_card_boot_allocate(0, STACK + 15u);
    if (!allocation) return;
    FxZ63NativeTask task = {.context = 0u, .entry = (uintptr_t)theme_worker, .priority = 33u,
        .stack_bytes = STACK, .stack = ((uintptr_t)allocation + 15u) & ~(uintptr_t)15u,
        .processor = 1u, .affinity = UINT32_MAX};
    int32_t id = fx_z63_native_task_create(&task);
    if (id < 1) { fx_card_boot_release(0, allocation); return; }
    atomic_store_explicit(&theme_started, 1u, memory_order_release);
    publish(FX_Z63_THEME_WAITING);
    if (fx_z63_native_task_resume(id) != 0) {
        atomic_store_explicit(&theme_started, 0u, memory_order_release);
        publish(FX_Z63_THEME_OFF);
    }
}
#else
void fx_z63_theme_prepare(FxZ63PortState *port) { (void)port; }
#endif
