/* Built-in card cleanup (清理存储卡): the camera-tested cleanup.wlm core
 * (cleanup/cleanup_core.c, GPL-3.0-or-later, unchanged) run by the Port.
 *
 * Setup > 清理存储卡 opens a page: choose the cards, count, delete (two presses
 * within ~60 s, after a count), what stays, Back. A worker task does the
 * listing and deleting; the menu only sets requests and reads the results.
 * Kept on each card: FENESTRA, NLOADER, SAPPLED*.BIN, *.ZPLUGIN, NIKON,
 * NIKON001.DSC; DCIM is emptied, not removed. Log: A:\FENESTRA\CLEANUP.LOG. */
#include "cleanup_builtin.h"
#include "fenestra_gate.h"
#include "item51.h"
#include "port.h"
#include "storage_paths.h"
#include "../../card_boot_native.h"

#include <stdatomic.h>

int cleanup_supported(void);
char *cleanup_scan(char drive, char *log, uint32_t *files, uint32_t *dirs, uint64_t *bytes,
                   uint32_t *present);
char *cleanup_delete(char drive, int (*remove)(const char *), void (*sleep_ms)(uint32_t),
                     char *log, uint32_t *files, uint32_t *dirs, uint32_t *failures);

enum { REQ_NONE = 0u, REQ_COUNT, REQ_DELETE };
#define ARM_TICKS 600u                         /* x 100 ms: the second press must come within ~60 s */

static _Atomic uint32_t cl_phase = FX_Z63_CLEANUP_NO_WORKER;
static _Atomic uint32_t cl_target;
static _Atomic uint32_t cl_req;
static _Atomic uint32_t cl_tick;
static _Atomic uint32_t cl_armed_at;
static _Atomic uint32_t cl_any;
static _Atomic uint32_t cl_deleted, cl_failed;
static FxZ63CleanupCard cl_card[2];
static _Atomic uint32_t cl_card_seq;           /* odd while cl_card is being written */

int fx_z63_cleanup_allowed(const FxZ63PortState *port)
{
    return port && fx_z63_item51_master(&port->item51) &&
        fx_z63_fenestra_feature_allowed(port, FX_Z63_CLEANUP_FEATURE_ID);
}

uint32_t fx_z63_cleanup_phase(void) { return atomic_load_explicit(&cl_phase, memory_order_acquire); }
uint32_t fx_z63_cleanup_target(void) { return atomic_load_explicit(&cl_target, memory_order_acquire); }
uint32_t fx_z63_cleanup_any(void) { return atomic_load_explicit(&cl_any, memory_order_acquire); }

void fx_z63_cleanup_card(uint32_t k, FxZ63CleanupCard *out)
{
    if (!out) return;
    *out = (FxZ63CleanupCard){0};
    if (k > 1u) return;
    for (uint32_t tries = 0u; tries < 4u; ++tries) {
        uint32_t s = atomic_load_explicit(&cl_card_seq, memory_order_acquire);
        if (s & 1u) continue;
        FxZ63CleanupCard c = cl_card[k];
        atomic_thread_fence(memory_order_acquire);
        if (atomic_load_explicit(&cl_card_seq, memory_order_relaxed) == s) { *out = c; return; }
    }
}

void fx_z63_cleanup_result(uint32_t *deleted, uint32_t *failed)
{
    if (deleted) *deleted = atomic_load_explicit(&cl_deleted, memory_order_acquire);
    if (failed) *failed = atomic_load_explicit(&cl_failed, memory_order_acquire);
}

static int busy(uint32_t phase)
{
    return phase == FX_Z63_CLEANUP_COUNTING || phase == FX_Z63_CLEANUP_DELETING ||
           phase == FX_Z63_CLEANUP_UNSUPPORTED || phase == FX_Z63_CLEANUP_NO_WORKER;
}

void fx_z63_cleanup_next_target(void)
{
    uint32_t phase = fx_z63_cleanup_phase();
    if (busy(phase)) return;
    uint32_t t = fx_z63_cleanup_target();
    atomic_store_explicit(&cl_target, t >= 2u ? 0u : t + 1u, memory_order_release);
    atomic_store_explicit(&cl_any, 0u, memory_order_release);
    atomic_store_explicit(&cl_phase, FX_Z63_CLEANUP_IDLE, memory_order_release);
}

static void wait_while(uint32_t phase, uint32_t wait_ms)
{
    for (uint32_t t = 0u; t < wait_ms && fx_z63_cleanup_phase() == phase; t += 50u)
        (void)fx_card_boot_wait_ms(0, 50u);
}

void fx_z63_cleanup_count(uint32_t wait_ms)
{
    uint32_t phase = fx_z63_cleanup_phase();
    if (busy(phase)) return;
    atomic_store_explicit(&cl_phase, FX_Z63_CLEANUP_COUNTING, memory_order_release);
    atomic_store_explicit(&cl_req, REQ_COUNT, memory_order_release);
    wait_while(FX_Z63_CLEANUP_COUNTING, wait_ms);
}

void fx_z63_cleanup_delete_press(uint32_t wait_ms)
{
    uint32_t phase = fx_z63_cleanup_phase();
    if (phase == FX_Z63_CLEANUP_COUNTED && fx_z63_cleanup_any()) {
        atomic_store_explicit(&cl_armed_at, atomic_load_explicit(&cl_tick, memory_order_acquire),
                              memory_order_release);
        atomic_store_explicit(&cl_phase, FX_Z63_CLEANUP_ARMED, memory_order_release);
        return;
    }
    if (phase != FX_Z63_CLEANUP_ARMED) return;
    atomic_store_explicit(&cl_phase, FX_Z63_CLEANUP_DELETING, memory_order_release);
    atomic_store_explicit(&cl_req, REQ_DELETE, memory_order_release);
    wait_while(FX_Z63_CLEANUP_DELETING, wait_ms);
}

#if defined(__aarch64__)
extern int fx_card_port_card_mounted(void);
extern int32_t fx_z63_journal_native_open(const char *, uint32_t, uint32_t);
extern uint32_t fx_z63_journal_native_write(int32_t, const void *, uint32_t, uint32_t *, void *);
extern uint32_t fx_z63_journal_native_remove(const char *);

static char cl_log[2048];
static const char cl_drives[2] = {'A', 'B'};

static void sleep_ms(uint32_t ms) { (void)fx_card_boot_wait_ms(0, ms); }

/* Only plain card paths below a drive root; the core never hands over a kept entry. */
static int remove_file(const char *path)
{
    if (!path || (path[0] != 'A' && path[0] != 'B') || path[1] != ':' || path[2] != '\\' || !path[3] ||
        !fx_card_port_card_mounted())
        return -1;
    uint32_t r = fx_z63_journal_native_remove(path);
    return r == UINT32_MAX ? -1 : (int)r;
}

static void save_log(uint32_t bytes)
{
    int32_t fd = fx_z63_journal_native_open(FX_Z63_CONFIG_DIR "\\CLEANUP.LOG", 0x301u, 0u);
    if (fd < 0) return;
    uint32_t done = 0u;
    (void)fx_z63_journal_native_write(fd, cl_log, bytes, &done, 0);
    (void)fx_card_boot_close(0, fd);
}

static int wanted(uint32_t target, uint32_t k) { return target == 0u || target == k + 1u; }

static void do_count(void)
{
    uint32_t target = fx_z63_cleanup_target(), any = 0u;
    char *e = cl_log;
    FxZ63CleanupCard got[2] = {{0}, {0}};
    for (uint32_t k = 0u; k < 2u; ++k) {
        if (!wanted(target, k)) continue;
        e = cleanup_scan(cl_drives[k], e, &got[k].files, &got[k].dirs, &got[k].bytes, &got[k].present);
        if (got[k].present && (got[k].files || got[k].dirs)) any = 1u;
    }
    save_log((uint32_t)(e - cl_log));
    atomic_fetch_add_explicit(&cl_card_seq, 1u, memory_order_acq_rel);
    cl_card[0] = got[0];
    cl_card[1] = got[1];
    atomic_fetch_add_explicit(&cl_card_seq, 1u, memory_order_acq_rel);
    atomic_store_explicit(&cl_any, any, memory_order_release);
    /* the cards may have been switched while counting: then the count is stale */
    if (fx_z63_cleanup_target() == target)
        atomic_store_explicit(&cl_phase, FX_Z63_CLEANUP_COUNTED, memory_order_release);
}

static void do_delete(void)
{
    uint32_t target = fx_z63_cleanup_target(), total = 0u, bad = 0u;
    char *e = cl_log;
    for (uint32_t k = 0u; k < 2u; ++k) {
        if (!wanted(target, k)) continue;
        uint32_t files = 0u, dirs = 0u, present = 0u, df = 0u, dd = 0u, fails = 0u;
        uint64_t bytes = 0u;
        e = cleanup_scan(cl_drives[k], e, &files, &dirs, &bytes, &present);
        if (!present) continue;                      /* no card in that slot now */
        e = cleanup_delete(cl_drives[k], remove_file, sleep_ms, e, &df, &dd, &fails);
        total += df;
        bad += fails;
    }
    save_log((uint32_t)(e - cl_log));
    atomic_store_explicit(&cl_deleted, total, memory_order_release);
    atomic_store_explicit(&cl_failed, bad, memory_order_release);
    atomic_store_explicit(&cl_any, 0u, memory_order_release);
    atomic_store_explicit(&cl_phase, FX_Z63_CLEANUP_DONE, memory_order_release);
}

static void cleanup_worker(void *context)
{
    (void)context;
    if (!cleanup_supported()) {
        atomic_store_explicit(&cl_phase, FX_Z63_CLEANUP_UNSUPPORTED, memory_order_release);
        return;
    }
    atomic_store_explicit(&cl_phase, FX_Z63_CLEANUP_IDLE, memory_order_release);
    for (;;) {
        sleep_ms(100u);
        uint32_t tick = atomic_fetch_add_explicit(&cl_tick, 1u, memory_order_acq_rel) + 1u;
        if (fx_z63_cleanup_phase() == FX_Z63_CLEANUP_ARMED &&
            tick - atomic_load_explicit(&cl_armed_at, memory_order_acquire) > ARM_TICKS) {
            uint32_t want = FX_Z63_CLEANUP_ARMED;
            (void)atomic_compare_exchange_strong(&cl_phase, &want, FX_Z63_CLEANUP_COUNTED);
        }
        uint32_t r = atomic_exchange_explicit(&cl_req, REQ_NONE, memory_order_acq_rel);
        if (r == REQ_NONE) continue;
        if (!fx_card_port_card_mounted()) {
            atomic_store_explicit(&cl_phase, FX_Z63_CLEANUP_IDLE, memory_order_release);
            continue;
        }
        if (r == REQ_COUNT) do_count();
        else if (r == REQ_DELETE) do_delete();
    }
}

static _Atomic uint32_t cl_started;

void fx_z63_cleanup_prepare(FxZ63PortState *port)
{
    if (!port || atomic_exchange_explicit(&cl_started, 1u, memory_order_acq_rel)) return;
    enum { STACK = 32768u };
    void *allocation = fx_card_boot_allocate(0, STACK + 15u);
    if (!allocation) return;
    FxZ63NativeTask task = {.context = 0u, .entry = (uintptr_t)cleanup_worker, .priority = 33u,
        .stack_bytes = STACK, .stack = ((uintptr_t)allocation + 15u) & ~(uintptr_t)15u,
        .processor = 1u, .affinity = UINT32_MAX};
    int32_t id = fx_z63_native_task_create(&task);
    if (id < 1) { fx_card_boot_release(0, allocation); return; }
    if (fx_z63_native_task_resume(id) != 0)
        atomic_store_explicit(&cl_phase, FX_Z63_CLEANUP_NO_WORKER, memory_order_release);
}
#else
void fx_z63_cleanup_prepare(FxZ63PortState *port) { (void)port; }
#endif
