/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Port host for the pixel-shift merge core (psmerge/psmerge_core.c, from psmerge.wlm). The fxh_*
 * functions below use the same card functions psmerge.wlm got through its bindings (sdk.c), with
 * the same path rules: reads anywhere on A:, writes only below A:\FENESTRA. The jobs run on the
 * merge task, the only caller of the core (it is built with FP/SIMD on; this file is not). */
#include <stdatomic.h>
#include <stdint.h>
#include "psmerge_builtin.h"
#include "psmerge/psm_host.h"
#include "pixel_shift.h"
#include "port.h"
#include "fenestra_memory.h"
#include "module_api.h"
#include "../../card_boot_native.h"

#if defined(__aarch64__)
int32_t fx_z63_card_open(const char *path, uint32_t flags);
uint32_t fx_z63_card_read(int32_t fd, void *data, uint32_t bytes, uint32_t *actual);
uint32_t fx_z63_card_close(int32_t fd);
uint32_t fx_z63_card_remove(const char *path);
extern int fx_card_port_card_mounted(void);

#define FW_CARD_WRITE UINT64_C(0x402e37e0)
#define FW_CARD_SEEK64 UINT64_C(0x402e38bc)
#define REQ_NEWEST 1u
#define REQ_ALL 2u
#define REQ_FRAMES 3u
#define STATUS_BYTES 96u

static struct FxZ63PortState *pm_port;
static _Atomic uint32_t pm_ready, pm_running, pm_request, pm_presses[2], pm_status_seq;
static char pm_status[2][STATUS_BYTES];
static char pm_frames[FX_Z63_PIXEL_MAX_FRAMES][FX_Z63_PIXEL_PATH_BYTES];
static const char *pm_frame_list[FX_Z63_PIXEL_MAX_FRAMES];
static uint32_t pm_frame_count;

/* ---- host for the core ---- */
static int full_path(char *out, uint32_t cap, const char *path)
{
    uint32_t n = 0u;
    int absolute = (path[0] == 'A' || path[0] == 'B') && path[1] == ':' &&
                   (path[2] == '\\' || path[2] == '/');
    if (!absolute) {
        static const char root[] = "A:\\FENESTRA\\";
        for (; root[n]; ++n) out[n] = root[n];
    }
    for (uint32_t i = 0u; path[i]; ++i) {
        if (n + 2u > cap) return 0;
        out[n++] = path[i] == '/' ? '\\' : path[i];
    }
    out[n] = 0;
    return 1;
}

int fxh_open(const char *path, int mode)
{
    char full[160];
    if (!path || !full_path(full, sizeof full, path)) return -1;
    int32_t fd = fx_z63_card_open(full, mode == HOST_WRITE ? 0x301u : 0u);
    return fd < 0 ? -1 : fd;
}

int fxh_read(int fd, void *buf, uint32_t len)
{
    uint32_t done = 0u;
    if (fx_z63_card_read(fd, buf, len, &done) || done > len) return -1;
    return (int)done;
}

int fxh_write(int fd, const void *buf, uint32_t len)
{
    uint32_t done = 0u;
    uint32_t (*write)(int32_t, const void *, uint32_t, uint32_t *, uint32_t) =
        (uint32_t (*)(int32_t, const void *, uint32_t, uint32_t *, uint32_t))(uintptr_t)FW_CARD_WRITE;
    if (write(fd, buf, len, &done, 0u) || done > len) return -1;
    return (int)done;
}

static int seek64(int fd, int64_t offset, uint32_t whence, uint64_t *at)
{
    uint32_t (*seek)(int32_t, int64_t, uint32_t, uint64_t *) =
        (uint32_t (*)(int32_t, int64_t, uint32_t, uint64_t *))(uintptr_t)FW_CARD_SEEK64;
    return seek(fd, offset, whence, at) != 0u;   /* BOOL, not a status */
}

int64_t fxh_seek(int fd, int64_t offset)
{
    uint64_t at = 0u;
    if (!seek64(fd, offset, 0u, &at) || at > (uint64_t)INT64_MAX) return -1;
    return (int64_t)at;
}

int64_t fxh_size(int fd)
{
    uint64_t at = 0u, end = 0u;
    if (!seek64(fd, 0, 1u, &at) || !seek64(fd, 0, 2u, &end) || end > (uint64_t)INT64_MAX) return -1;
    (void)seek64(fd, (int64_t)at, 0u, &at);
    return (int64_t)end;
}

int fxh_close(int fd) { return fx_z63_card_close(fd) ? -1 : 0; }

int fxh_remove(const char *path)
{
    char full[160];
    if (!path || !full_path(full, sizeof full, path)) return -1;
    uint32_t r = fx_z63_card_remove(full);
    return r == UINT32_MAX ? -1 : (int)r;
}

int fxh_save(const char *path, const void *buf, uint32_t len)
{
    int fd = fxh_open(path, HOST_WRITE);
    if (fd < 0) return -1;
    uint32_t done = 0u;
    while (done < len) {
        int n = fxh_write(fd, (const uint8_t *)buf + done, len - done);
        if (n <= 0) break;
        done += (uint32_t)n;
    }
    return fxh_close(fd) == 0 && done == len ? 0 : -1;
}

char *fxh_put(char *o, const char *s) { while (*s) *o++ = *s++; *o = 0; return o; }

char *fxh_num(char *o, uint64_t v)
{
    char t[24];
    uint32_t n = 0u;
    do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v);
    while (n) *o++ = t[--n];
    *o = 0;
    return o;
}

void fxh_sleep(uint32_t ms) { (void)fx_card_boot_wait_ms(0, ms); }

/* The feature switched off (Fenestra page or master switch), or the card gone: stop the job. */
int fxh_stopping(void)
{
    return !pm_port || !fx_z63_pixel_shift_allowed(pm_port) || !fx_card_port_card_mounted();
}

void fxh_row(uint32_t row, const char *utf8)
{
    if (row != 2u || !utf8) return;
    uint32_t seq = atomic_load_explicit(&pm_status_seq, memory_order_relaxed) + 1u;
    char *out = pm_status[seq & 1u];
    uint32_t n = 0u;
    while (utf8[n] && n + 1u < STATUS_BYTES) { out[n] = utf8[n]; ++n; }
    while (n && (out[n] & 0xc0) == 0x80) --n;      /* no cut UTF-8 sequence */
    if (n && (unsigned char)out[n - 1u] >= 0xc0) --n;
    out[n] = 0;
    atomic_store_explicit(&pm_status_seq, seq, memory_order_release);
}

uint32_t fxh_presses(uint32_t row)
{
    return row < 2u ? atomic_load_explicit(&pm_presses[row], memory_order_acquire) : 0u;
}

void *psm_host_alloc(uint32_t bytes, uint32_t pool)
{
    return pool ? 0 : fx_card_boot_allocate(0, bytes);
}

void psm_host_release(void *p) { if (p) fx_card_boot_release(0, p); }

/* ---- menu side ---- */
int fx_z63_psmerge_available(void) { return atomic_load_explicit(&pm_ready, memory_order_acquire) == 1u; }
int fx_z63_psmerge_running(void) { return atomic_load_explicit(&pm_running, memory_order_acquire) != 0u; }

void fx_z63_psmerge_press(uint32_t row, uint32_t wait_ms)
{
    if (row > 1u || !fx_z63_psmerge_available() || !pm_port || !fx_z63_pixel_shift_allowed(pm_port))
        return;
    uint32_t seq = atomic_load_explicit(&pm_status_seq, memory_order_acquire);
    int running = fx_z63_psmerge_running();
    (void)atomic_fetch_add_explicit(&pm_presses[row], 1u, memory_order_acq_rel);
    if (!running) {
        uint32_t none = 0u;
        (void)atomic_compare_exchange_strong_explicit(&pm_request, &none,
            row ? REQ_ALL : REQ_NEWEST, memory_order_acq_rel, memory_order_acquire);
    }
    for (uint32_t waited = 0u; waited < wait_ms &&
         atomic_load_explicit(&pm_status_seq, memory_order_acquire) == seq; waited += 50u)
        if (fx_card_boot_wait_ms(0, 50u) != FX_OK) break;
}

uint32_t fx_z63_psmerge_status(uint16_t *out, uint32_t cap)
{
    uint32_t seq = atomic_load_explicit(&pm_status_seq, memory_order_acquire);
    if (!out || cap < 2u || !seq) return 0u;
    const unsigned char *s = (const unsigned char *)pm_status[seq & 1u];
    uint32_t n = 0u;
    while (*s && n + 1u < cap) {
        uint32_t c = *s++;
        if (c >= 0xe0u && (s[0] & 0xc0u) == 0x80u && (s[1] & 0xc0u) == 0x80u) {
            c = (c & 0x0fu) << 12 | (uint32_t)(s[0] & 0x3fu) << 6 | (uint32_t)(s[1] & 0x3fu);
            s += 2;
        } else if (c >= 0xc0u && (s[0] & 0xc0u) == 0x80u) {
            c = (c & 0x1fu) << 6 | (uint32_t)(s[0] & 0x3fu);
            s += 1;
        } else if (c >= 0x80u) {
            c = '?';
        }
        out[n++] = (uint16_t)c;
    }
    out[n] = 0u;
    return n;
}

/* The Port's own "merge selected" row: the picked frames, merged when they are one group. */
static int frames_runner(struct FxZ63PortState *port, void *context)
{
    (void)context;
    if (!port || !fx_z63_psmerge_available() || fx_z63_psmerge_running() ||
        atomic_load_explicit(&pm_request, memory_order_acquire))
        return FX_STATE;
    FxZ63PixelShift *state = &port->pixel_shift;
    uint32_t mask = atomic_load_explicit(&state->selected_mask, memory_order_acquire), n = 0u;
    for (uint32_t i = 0u; i < state->frame_count && i < FX_Z63_PIXEL_MAX_FRAMES; ++i) {
        if (!(mask & (1u << i))) continue;
        memcpy(pm_frames[n], state->frames[i].path, FX_Z63_PIXEL_PATH_BYTES);
        pm_frames[n][FX_Z63_PIXEL_PATH_BYTES - 1u] = 0;
        pm_frame_list[n] = pm_frames[n];
        ++n;
    }
    if (!n) return FX_STATE;
    pm_frame_count = n;
    atomic_store_explicit(&state->busy, 1u, memory_order_release);
    atomic_store_explicit(&state->merge_state, FX_Z63_PIXEL_MERGE_RUNNING, memory_order_release);
    atomic_store_explicit(&pm_request, REQ_FRAMES, memory_order_release);
    return FX_OK;
}

static void merge_worker(uintptr_t context)
{
    (void)context;
    int inited = 0;
    for (;;) {
        (void)fx_card_boot_wait_ms(0, 100u);
        uint32_t request = atomic_exchange_explicit(&pm_request, 0u, memory_order_acq_rel);
        if (!request) continue;
        atomic_store_explicit(&pm_running, 1u, memory_order_release);
        int status = 0;
        if (!fx_z63_pixel_shift_allowed(pm_port)) {
            fxh_row(2u, "状态: 功能已关闭");
            status = -1;
        } else if (!fx_card_port_card_mounted()) {
            fxh_row(2u, "状态: 没有存储卡");
            status = -1;
        } else if (!psm_core_supported()) {
            fxh_row(2u, "状态: 固件不符, 不可用");
            status = -1;
        } else if (!inited && !(inited = psm_core_init())) {
            fxh_row(2u, "状态: 内存不足, 不可用");
            status = -1;
        } else if (request == REQ_FRAMES) {
            status = psm_core_run_frames(pm_frame_list, pm_frame_count);
        } else {
            status = psm_core_run(request == REQ_ALL ? 1u : 0u);
        }
        if (request == REQ_FRAMES && pm_port) {
            FxZ63PixelShift *state = &pm_port->pixel_shift;
            atomic_store_explicit(&state->last_result, status == 0 ? (uint32_t)FX_OK : (uint32_t)FX_IO,
                                  memory_order_release);
            atomic_store_explicit(&state->merge_state,
                                  status == 0 ? FX_Z63_PIXEL_MERGE_DONE :
                                  status == 7 ? FX_Z63_PIXEL_MERGE_CANCELLED : FX_Z63_PIXEL_MERGE_FAILED,
                                  memory_order_release);
            atomic_store_explicit(&state->busy, 0u, memory_order_release);
        }
        atomic_store_explicit(&pm_running, 0u, memory_order_release);
    }
}

void fx_z63_psmerge_prepare(struct FxZ63PortState *port)
{
    if (!port || atomic_load_explicit(&pm_ready, memory_order_acquire))
        return;
    /* psmerge.wlm on the card keeps its own rows; one merge engine at a time. */
    int fd = fx_card_boot_open(0, FX_Z63_PSMERGE_MODULE_PATH, FX_TEXT_READ);
    if (fd >= 0) {
        (void)fx_card_boot_close(0, fd);
        atomic_store_explicit(&pm_ready, 2u, memory_order_release);
        return;
    }
    pm_port = port;
    enum { STACK = 262144u };                      /* as psmerge.wlm */
    void *allocation = fx_card_boot_allocate(0, STACK + 15u);
    if (!allocation) return;
    FxZ63NativeTask task = {.context = 0u, .entry = (uintptr_t)merge_worker, .priority = 33u,
        .stack_bytes = STACK, .stack = ((uintptr_t)allocation + 15u) & ~(uintptr_t)15u,
        .processor = 1u, .affinity = UINT32_MAX};
    int32_t id = fx_z63_native_task_create(&task);
    if (id < 1) { fx_card_boot_release(0, allocation); return; }
    if (fx_z63_native_task_resume(id) != 0) return;
    fx_z63_pixel_shift_set_runner(port, frames_runner, 0);
    atomic_store_explicit(&pm_ready, 1u, memory_order_release);
}
#else
/* Host builds (tests): no engine, so the pixel shift page keeps its own rows only. */
void fx_z63_psmerge_prepare(struct FxZ63PortState *port) { (void)port; }
int fx_z63_psmerge_available(void) { return 0; }
int fx_z63_psmerge_running(void) { return 0; }
void fx_z63_psmerge_press(uint32_t row, uint32_t wait_ms) { (void)row; (void)wait_ms; }
uint32_t fx_z63_psmerge_status(uint16_t *out, uint32_t cap) { (void)out; (void)cap; return 0u; }
#endif
