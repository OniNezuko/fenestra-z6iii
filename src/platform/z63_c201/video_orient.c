/* Portrait video, built into the Port (Nikon Z6III C2.01).
 *
 * Same handler as the camera-tested vorient.wlm (video_orient_cave.S), in the
 * Port-owned page VO_CAVE. At attach the Port reads VORIENT.CFG, copies the
 * handler to VO_CAVE + 0x40, writes the mode word and puts a B over the first
 * instruction of the tkhd matrix copy. The mode word is read by the handler
 * for every movie, so a change applies to the next clip. */
#include "video_orient.h"
#include "fenestra_gate.h"
#include "fenestra_memory.h"
#include "module_api.h"
#include "port.h"
#include "storage_paths.h"
#include "../../card_boot_native.h"
#include <stdatomic.h>

#if defined(__aarch64__)
extern int32_t fx_z63_journal_native_open(const char *, uint32_t, uint32_t);
extern uint32_t fx_z63_journal_native_write(int32_t, const void *, uint32_t,
                                            uint32_t *, void *);
#endif

#define VO_CFG_PATH FX_Z63_CONFIG_DIR "\\VORIENT.CFG"
#define VO_MODULE_PATH FX_Z63_CONFIG_DIR "\\PLUGINS\\vorient.wlm"
#define VO_SITE UINT64_C(0x40ce5b70)          /* tkhd matrix copy: sub sp, sp, #0x30 */
#define VO_SITE_STOCK UINT32_C(0xd100c3ff)
#define VO_MAGIC UINT32_C(0x31565846)         /* "FXV1" at cave + 0x10 */

/* Written by build_z63_card_port.py: the cave page, the entry, the handler
 * bytes linked at cave + 0x40. */
extern const struct { uint64_t cave, entry; uint32_t bytes, reserved; } fx_z63_vo_layout;
extern const uint8_t fx_z63_vo_blob[];

static _Atomic uint32_t vo_state;             /* FX_Z63_VO_* */
static _Atomic uint32_t vo_mode;

int fx_z63_video_orient_allowed(const FxZ63PortState *port)
{
    return port && fx_z63_fenestra_feature_allowed(port, FX_Z63_VIDEO_ORIENT_FEATURE_ID);
}

uint32_t fx_z63_video_orient_mode(void)
{
    return atomic_load_explicit(&vo_mode, memory_order_acquire);
}

uint32_t fx_z63_video_orient_state(void)
{
    return atomic_load_explicit(&vo_state, memory_order_acquire);
}

#if defined(__aarch64__)
static _Atomic uint32_t vo_copied;            /* handler copied this power-on */

static uint32_t vo_rd32(uint64_t at) { return *(volatile const uint32_t *)(uintptr_t)at; }

static int vo_publish_mode(uint32_t mode)
{
    if (!atomic_load_explicit(&vo_copied, memory_order_acquire))
        return 1;                               /* written with the copy */
    return fx_z63_port_cave_write(fx_z63_vo_layout.cave + 0x0cu, &mode, 4u) == FX_OK;
}

/* 1 when the hook is in place. */
static int vo_install(void)
{
    uint32_t state = atomic_load_explicit(&vo_state, memory_order_acquire);
    if (state == FX_Z63_VO_INSTALLED)
        return 1;
    if (state == FX_Z63_VO_MODULE || state == FX_Z63_VO_REFUSED)
        return 0;
    const uint64_t cave = fx_z63_vo_layout.cave, entry = fx_z63_vo_layout.entry;
    const uint32_t bytes = fx_z63_vo_layout.bytes;
    uint32_t site = vo_rd32(VO_SITE);
    uint32_t want = UINT32_C(0x14000000) |
                    ((uint32_t)((int64_t)(entry - VO_SITE) / 4) & UINT32_C(0x3ffffff));
    int ok = bytes && bytes <= 0x1000u - 0x40u && (site == VO_SITE_STOCK || site == want);
    if (ok && !atomic_load_explicit(&vo_copied, memory_order_acquire)) {
        /* Run-time words first (mode, no magic), then the handler. */
        uint8_t head[0x40];
        fx_memset(head, 0, sizeof(head));
        uint32_t mode = fx_z63_video_orient_mode();
        fx_memcpy(head + 0x0cu, &mode, 4u);
        ok = fx_z63_port_cave_write(cave, head, sizeof(head)) == FX_OK &&
             fx_z63_port_cave_write(cave + 0x40u, fx_z63_vo_blob, bytes) == FX_OK;
        for (uint32_t i = 0u; ok && i < bytes; ++i)
            ok = *(volatile const uint8_t *)(uintptr_t)(cave + 0x40u + i) == fx_z63_vo_blob[i];
        if (ok) {
            uint32_t magic = VO_MAGIC;
            ok = fx_z63_port_cave_write(cave + 0x10u, &magic, 4u) == FX_OK;
        }
        if (ok)
            atomic_store_explicit(&vo_copied, 1u, memory_order_release);
    }
    if (ok && site != want)
        ok = fx_z63_port_text_word(VO_SITE, VO_SITE_STOCK, want) == FX_OK;
    atomic_store_explicit(&vo_state, ok ? FX_Z63_VO_INSTALLED : FX_Z63_VO_REFUSED,
                          memory_order_release);
    return ok;
}

static void vo_save(uint32_t mode)
{
    char line[3] = {(char)('0' + mode), '\r', '\n'};
    int32_t fd = fx_z63_journal_native_open(VO_CFG_PATH, 0x301u, 0u);  /* 0x101 does not rewrite an existing file */
    if (fd < 0)
        return;
    uint32_t done = 0u;
    (void)fx_z63_journal_native_write(fd, line, 3u, &done, 0);
    (void)fx_card_boot_close(0, fd);
}
#endif

#if defined(__aarch64__)
static _Atomic uint32_t vo_checked;           /* 1 card checked, 2 the module is there */

/* Once per power-on, before anything is installed: is vorient.wlm on the
 * card (then it keeps the site), and the saved mode. The gate's arm can run
 * before prepare, so both call this. */
extern int fx_card_port_card_mounted(void);

/* from_arm: before the card is mounted the answer is "not yet" (prepare
 * decides later); prepare itself checks as it always did. */
static int vo_card_checked(int from_arm)
{
    uint32_t c = atomic_load_explicit(&vo_checked, memory_order_acquire);
    if (c)
        return c == 1u;
    if (from_arm && !fx_card_port_card_mounted())
        return 0;
    int fd = fx_card_boot_open(0, VO_MODULE_PATH, FX_TEXT_READ);
    if (fd >= 0) {
        (void)fx_card_boot_close(0, fd);
        atomic_store_explicit(&vo_state, FX_Z63_VO_MODULE, memory_order_release);
        atomic_store_explicit(&vo_checked, 2u, memory_order_release);
        return 0;
    }
    fd = fx_card_boot_open(0, VO_CFG_PATH, FX_TEXT_READ);
    if (fd >= 0) {
        char digit = 0;
        uint32_t got = 0u;
        uint32_t rc = fx_card_boot_read_native(0, fd, &digit, 1u, &got);
        (void)fx_card_boot_close(0, fd);
        if (rc == 0u && got == 1u && digit >= '0' && digit < '0' + (char)FX_Z63_VO_COUNT)
            atomic_store_explicit(&vo_mode, (uint32_t)(digit - '0'), memory_order_release);
    }
    atomic_store_explicit(&vo_checked, 1u, memory_order_release);
    return 1;
}
#endif

void fx_z63_video_orient_prepare(FxZ63PortState *port)
{
#if defined(__aarch64__)
    if (!port || !vo_card_checked(0))
        return;
    if (fx_z63_video_orient_allowed(port))
        (void)vo_install();
#else
    (void)port;
#endif
}

/* Called by the gate while it switches the feature on, before the feature
 * reads as allowed: no allowed() check here. */
void fx_z63_video_orient_arm(FxZ63PortState *port)
{
#if defined(__aarch64__)
    uint32_t state = atomic_load_explicit(&vo_state, memory_order_acquire);
    /* Unhooked by a rollback, or never installed because it was off at power-on. */
    if (port && (state == FX_Z63_VO_UNHOOKED || state == FX_Z63_VO_NOT_STARTED) &&
        vo_card_checked(1)) {
        atomic_store_explicit(&vo_state, FX_Z63_VO_NOT_STARTED, memory_order_release);
        (void)vo_install();
    }
#else
    (void)port;
#endif
}

void fx_z63_video_orient_rollback(FxZ63PortState *port)
{
    (void)port;
#if defined(__aarch64__)
    if (atomic_load_explicit(&vo_state, memory_order_acquire) != FX_Z63_VO_INSTALLED)
        return;
    fx_z63_port_text_restore(VO_SITE);
    atomic_store_explicit(&vo_state, FX_Z63_VO_UNHOOKED, memory_order_release);
#endif
}

int fx_z63_video_orient_select(FxZ63PortState *port, uint32_t mode)
{
    if (mode >= FX_Z63_VO_COUNT || !fx_z63_video_orient_allowed(port))
        return 0;
    atomic_store_explicit(&vo_mode, mode, memory_order_release);
#if defined(__aarch64__)
    if (!vo_publish_mode(mode))
        return 0;
    vo_save(mode);
#endif
    return 1;
}
