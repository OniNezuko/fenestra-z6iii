/* Built-in handheld guide (手持引导): the camera-tested guide core
 * (guide/guide_core.c and guide/cave/, GPL-3.0-or-later, unchanged) run by
 * the Port instead of guide.wlm.
 *
 * Setup > 手持引导 opens a page: guide on/off, steady pixel shift on/off,
 * save the last burst (A:\FENESTRA\GUIDEn.BIN), status, Back. A worker task
 * does what guide.wlm's main loop did: it waits for the menu, checks the
 * firmware, applies A:\FENESTRA\GUIDE.CFG about 5 s later, carries out the
 * menu's requests and every minute checks that the stabiliser chip still
 * holds its values. Code words go through fx_z63_port_patch (recorded and put
 * back); the guide's cave and state pages are 0x417e0000..0x417fa000. */
#include "guide_builtin.h"
#include "fenestra_gate.h"
#include "item51.h"
#include "module_api.h"
#include "port.h"
#include "storage_paths.h"
#include "guide/host.h"
#include "../../card_boot_native.h"

#include <stdatomic.h>

int guide_clean(const struct host *a);
void guide_toggle(const struct host *a);
void guide_ps_toggle(const struct host *a);
void guide_check(const struct host *a);
int32_t guide_save(const struct host *a);
void guide_stop(const struct host *a);
int guide_is_on(void);
int guide_is_partly(void);
int guide_ps_on(void);
uint32_t guide_shots(void);
const char *guide_message(void);

#define GD_MODULE_PATH FX_Z63_CONFIG_DIR "\\PLUGINS\\guide.wlm"
#define GD_CFG "GUIDE.CFG"

enum { REQ_NONE = 0u, REQ_TOGGLE, REQ_PS, REQ_SAVE };

static _Atomic uint32_t gd_phase = FX_Z63_GUIDE_NOT_STARTED;
static _Atomic uint32_t gd_req;
static _Atomic uint32_t gd_busy;
static _Atomic uint32_t gd_off_wanted;     /* the gate switched the feature off */
static _Atomic uint32_t gd_on, gd_partly, gd_ps, gd_shots;
static _Atomic int32_t gd_saved;
static char gd_msg[96];
static _Atomic uint32_t gd_msg_seq;        /* odd while gd_msg is being written */

int fx_z63_guide_allowed(const struct FxZ63PortState *port)
{
    return port && fx_z63_item51_master(&port->item51) &&
        fx_z63_fenestra_feature_allowed(port, FX_Z63_GUIDE_FEATURE_ID) &&
        fx_z63_guide_phase() != FX_Z63_GUIDE_MODULE;
}

uint32_t fx_z63_guide_phase(void) { return atomic_load_explicit(&gd_phase, memory_order_acquire); }
int fx_z63_guide_on(void) { return (int)atomic_load_explicit(&gd_on, memory_order_acquire); }
int fx_z63_guide_partly(void) { return (int)atomic_load_explicit(&gd_partly, memory_order_acquire); }
int fx_z63_guide_ps_on(void) { return (int)atomic_load_explicit(&gd_ps, memory_order_acquire); }
int fx_z63_guide_busy(void) { return atomic_load_explicit(&gd_busy, memory_order_acquire) != 0u; }
uint32_t fx_z63_guide_shots(void) { return atomic_load_explicit(&gd_shots, memory_order_acquire); }
int32_t fx_z63_guide_saved(void) { return atomic_load_explicit(&gd_saved, memory_order_acquire); }

void fx_z63_guide_message(char *out, uint32_t bytes)
{
    if (!out || !bytes) return;
    out[0] = 0;
    for (uint32_t tries = 0u; tries < 4u; ++tries) {
        uint32_t s = atomic_load_explicit(&gd_msg_seq, memory_order_acquire);
        if (s & 1u) continue;
        uint32_t i = 0u;
        for (; i + 1u < bytes && i < sizeof gd_msg && gd_msg[i]; ++i) out[i] = gd_msg[i];
        out[i] = 0;
        atomic_thread_fence(memory_order_acquire);
        if (atomic_load_explicit(&gd_msg_seq, memory_order_relaxed) == s) return;
    }
    out[0] = 0;
}

static void request(uint32_t r, uint32_t wait_ms)
{
    if (fx_z63_guide_phase() != FX_Z63_GUIDE_READY) return;
    atomic_store_explicit(&gd_busy, 1u, memory_order_release);
    atomic_store_explicit(&gd_req, r, memory_order_release);
    for (uint32_t t = 0u; t < wait_ms && fx_z63_guide_busy(); t += 50u)
        (void)fx_card_boot_wait_ms(0, 50u);
}

void fx_z63_guide_press_toggle(uint32_t wait_ms) { request(REQ_TOGGLE, wait_ms); }
void fx_z63_guide_press_ps(uint32_t wait_ms) { request(REQ_PS, wait_ms); }
void fx_z63_guide_press_save(uint32_t wait_ms) { request(REQ_SAVE, wait_ms); }

void fx_z63_guide_arm(struct FxZ63PortState *port)
{
    (void)port;
    atomic_store_explicit(&gd_off_wanted, 0u, memory_order_release);
}

void fx_z63_guide_rollback(struct FxZ63PortState *port)
{
    (void)port;
    atomic_store_explicit(&gd_off_wanted, 1u, memory_order_release);
}

#if defined(__aarch64__)
extern int32_t fx_z63_journal_native_open(const char *, uint32_t, uint32_t);
extern uint32_t fx_z63_journal_native_write(int32_t, const void *, uint32_t, uint32_t *, void *);
extern int fx_card_port_card_mounted(void);

/* ---- the host the guide core calls: files in A:\FENESTRA, sleeping, code ---- */
static int gd_path(char *out, uint32_t cap, const char *name)
{
    static const char dir[] = FX_Z63_CONFIG_DIR "\\";
    uint32_t o = 0u;
    for (const char *s = dir; *s; ++s) { if (o + 1u >= cap) return 0; out[o++] = *s; }
    for (const char *s = name; *s; ++s) {
        char c = *s == '/' ? '\\' : *s;
        if (c == ':' || o + 1u >= cap) return 0;
        if (c == '.' && s[1] == '.') return 0;
        out[o++] = c;
    }
    out[o] = 0;
    return o > sizeof dir - 1u;
}

static int h_open(const char *path, int mode)
{
    char full[96];
    if (!path || !gd_path(full, sizeof full, path) || !fx_card_port_card_mounted()) return -1;
    if (mode == HOST_WRITE) return fx_z63_journal_native_open(full, 0x301u, 0u);
    return fx_card_boot_open(0, full, FX_TEXT_READ);
}

static int h_read(int fd, void *buf, uint32_t len)
{
    uint32_t got = 0u;
    if (fd < 0 || !buf) return -1;
    if (fx_card_boot_read_native(0, fd, buf, len, &got) || got > len) return -1;
    return (int)got;
}

static int h_write(int fd, const void *buf, uint32_t len)
{
    uint32_t done = 0u;
    if (fd < 0 || !buf) return -1;
    if (fx_z63_journal_native_write(fd, buf, len, &done, 0) || done > len) return -1;
    return (int)done;
}

static int h_seek(int fd, int64_t offset) { (void)fd; (void)offset; return -1; }
static int h_close(int fd) { return fd < 0 || fx_card_boot_close(0, fd) ? -1 : 0; }
static void h_sleep(uint32_t ms) { (void)fx_card_boot_wait_ms(0, ms); }

static int h_patch(void *address, const void *bytes, uint32_t len)
{
    uint32_t words[16];
    if (!len || (len & 3u) || len > sizeof words) return -1;
    const uint8_t *b = bytes;
    for (uint32_t i = 0u; i < len / 4u; ++i)
        words[i] = (uint32_t)b[4 * i] | (uint32_t)b[4 * i + 1] << 8 |
                   (uint32_t)b[4 * i + 2] << 16 | (uint32_t)b[4 * i + 3] << 24;
    return fx_z63_port_patch((uint64_t)(uintptr_t)address, words, len / 4u) == FX_OK ? 0 : -1;
}

static struct host gd_host;
static struct FxZ63PortState *gd_port;

/* Switched off on the Fenestra page, or by the gate's rollback. */
static int off_wanted(void)
{
    return atomic_load_explicit(&gd_off_wanted, memory_order_acquire) || !fx_z63_guide_allowed(gd_port);
}

static void publish(void)
{
    atomic_store_explicit(&gd_on, (uint32_t)(guide_is_on() != 0), memory_order_release);
    atomic_store_explicit(&gd_partly, (uint32_t)(guide_is_partly() != 0), memory_order_release);
    atomic_store_explicit(&gd_ps, (uint32_t)(guide_ps_on() != 0), memory_order_release);
    atomic_store_explicit(&gd_shots, guide_shots(), memory_order_release);
    const char *m = guide_message();
    atomic_fetch_add_explicit(&gd_msg_seq, 1u, memory_order_acq_rel);
    uint32_t i = 0u;
    for (; m && m[i] && i + 1u < sizeof gd_msg; ++i) gd_msg[i] = m[i];
    gd_msg[i] = 0;
    atomic_fetch_add_explicit(&gd_msg_seq, 1u, memory_order_acq_rel);
}

static void save_cfg(void)
{
    char c[4] = {(char)('0' + (guide_is_on() != 0)), (char)('0' + (guide_ps_on() != 0)), '\r', '\n'};
    int fd = h_open(GD_CFG, HOST_WRITE);
    if (fd < 0) return;
    (void)h_write(fd, c, 4u);
    (void)h_close(fd);
}

static int load_cfg(char c[2])
{
    int fd = h_open(GD_CFG, HOST_READ);
    if (fd < 0) return 0;
    int n = h_read(fd, c, 2u);
    (void)h_close(fd);
    return n == 2;
}

static void guide_worker(void *context)
{
    (void)context;
    for (uint32_t t = 0u; !fx_z63_ui_ready() && t < 1800u; ++t) h_sleep(100u);
    if (!fx_z63_ui_ready()) {
        atomic_store_explicit(&gd_phase, FX_Z63_GUIDE_NO_WORKER, memory_order_release);
        return;
    }
    if (!guide_clean(&gd_host)) {
        publish();
        atomic_store_explicit(&gd_phase, FX_Z63_GUIDE_UNUSABLE, memory_order_release);
        return;
    }
    char c[2] = {'0', '0'};
    if (load_cfg(c) && c[0] == '1') {
        h_sleep(5000u);                         /* the stabiliser task and chip are up by then */
        if (!off_wanted()) {
            guide_toggle(&gd_host);
            if (guide_is_on() && c[1] == '0' && guide_ps_on()) guide_ps_toggle(&gd_host);
        }
    }
    publish();
    atomic_store_explicit(&gd_phase, FX_Z63_GUIDE_READY, memory_order_release);
    for (uint32_t tick = 1u;; ++tick) {
        h_sleep(100u);
        if ((guide_is_on() || guide_is_partly()) && off_wanted()) {
            guide_stop(&gd_host);
            publish();
        }
        uint32_t r = atomic_exchange_explicit(&gd_req, REQ_NONE, memory_order_acq_rel);
        if (r == REQ_TOGGLE) { guide_toggle(&gd_host); save_cfg(); }
        else if (r == REQ_PS) {
            if (guide_is_on()) { guide_ps_toggle(&gd_host); save_cfg(); }
        } else if (r == REQ_SAVE) {
            int32_t n = guide_save(&gd_host);
            atomic_store_explicit(&gd_saved, n ? n : -1, memory_order_release);
        }
        if (tick % 600u == 0u) guide_check(&gd_host);   /* did the chip load its own values again? */
        if (r != REQ_NONE || tick % 10u == 0u) publish();
        if (r != REQ_NONE) atomic_store_explicit(&gd_busy, 0u, memory_order_release);
    }
}

static _Atomic uint32_t gd_started;

void fx_z63_guide_prepare(struct FxZ63PortState *port)
{
    if (!port || atomic_exchange_explicit(&gd_started, 1u, memory_order_acq_rel)) return;
    int fd = fx_card_boot_open(0, GD_MODULE_PATH, FX_TEXT_READ);
    if (fd >= 0) {
        (void)fx_card_boot_close(0, fd);
        atomic_store_explicit(&gd_phase, FX_Z63_GUIDE_MODULE, memory_order_release);
        return;
    }
    gd_host = (struct host){.open = h_open, .read = h_read, .write = h_write, .seek = h_seek,
        .close = h_close, .dir_names = 0, .menu = 0, .sleep_ms = h_sleep, .patch_code = h_patch,
        .autorun_listed = 1, .autorun = 1, .card_root = "A:\\", .folder = "FENESTRA"};
    gd_port = port;
    enum { STACK = 65536u };
    void *allocation = fx_card_boot_allocate(0, STACK + 15u);
    if (!allocation) return;
    FxZ63NativeTask task = {.context = 0u, .entry = (uintptr_t)guide_worker, .priority = 33u,
        .stack_bytes = STACK, .stack = ((uintptr_t)allocation + 15u) & ~(uintptr_t)15u,
        .processor = 1u, .affinity = UINT32_MAX};
    int32_t id = fx_z63_native_task_create(&task);
    if (id < 1) { fx_card_boot_release(0, allocation); return; }
    atomic_store_explicit(&gd_phase, FX_Z63_GUIDE_WAITING, memory_order_release);
    if (fx_z63_native_task_resume(id) != 0)
        atomic_store_explicit(&gd_phase, FX_Z63_GUIDE_NO_WORKER, memory_order_release);
}
#else
void fx_z63_guide_prepare(struct FxZ63PortState *port) { (void)port; }
#endif
