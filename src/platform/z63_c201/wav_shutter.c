/* Card WAV shutter sound: strict parse at selection, stock fallback on any
 * missing sink, busy state, or disabled gate.
 *
 * On the camera the clip is played by the PCM substitution handlers in
 * shutter_sound/ (entry stubs and C handlers, behaviour as the camera-tested
 * shutter.wlm, modes 0 and 4 only). At attach the Port copies
 * them into the kept cave page SHS_CAVE and writes a B over the first
 * instruction of the audio API and of the PCM submit function: the audio
 * driver calls those from tasks that may not map the Port's own memory, so the
 * handlers cannot live in the Port image. A 48 kHz 16-bit mono or stereo clip
 * is copied, as 48 kHz stereo and at most 1.5 s, into a state block in the
 * audio pool, and the handlers hand it to the audio driver in place of the
 * stock shutter PCM (full clip after the stock 50 ms gap; each burst frame
 * cuts a clip that still plays and starts it again). The choice is kept in
 * A:\FENESTRA\SND\SHUT.CFG and restored at power-on. */
#include "wav_shutter.h"
#include "fenestra_gate.h"
#include "fenestra_memory.h"
#include "port.h"
#include "storage_paths.h"
#include "../../card_boot_native.h"
#include "module_api.h"

extern uint64_t fx_z63_wav_stock_play(uint64_t, uint64_t, uint64_t, uint64_t,
                                      uint64_t, uint64_t, uint64_t, uint64_t);

#if defined(__aarch64__)
static const char *const wav_paths[FX_Z63_WAV_SHUTTER_PRESETS] = {
    FX_Z63_CONFIG_DIR "\\SND\\SHUT1.WAV",
    FX_Z63_CONFIG_DIR "\\SND\\SHUT2.WAV",
    FX_Z63_CONFIG_DIR "\\SND\\SHUT3.WAV",
    FX_Z63_CONFIG_DIR "\\SND\\SHUT4.WAV",
};
#endif

static _Atomic(FxZ63WavShutterSink) wav_sink;

#if defined(__aarch64__)
extern int32_t fx_z63_journal_native_open(const char *, uint32_t, uint32_t);
extern uint32_t fx_z63_journal_native_write(int32_t, const void *, uint32_t,
                                            uint32_t *, void *);

#define SHS_CFG_PATH FX_Z63_CONFIG_DIR "\\SND\\SHUT.CFG"
#define SHS_MODULE_PATH FX_Z63_CONFIG_DIR "\\PLUGINS\\shutter.wlm"
#define SHS_MAGIC UINT32_C(0x32444e53)      /* "SND2", checked by the handlers */
#define SHS_CALLS 64u
#define SHS_CAP UINT32_C(288000)            /* 1.5 s of 48 kHz 16-bit stereo */
#define SHS_POOL_SIZE UINT64_C(0x40d32e44)  /* audio pool free bytes (pool) */
#define SHS_POOL_ALLOC UINT64_C(0x40d32d00) /* audio pool allocate (bytes, pool) */

typedef struct {                            /* offsets used by shutter_sound/shs.h */
    uint32_t magic, mode, armed, cap;       /* mode 0 off, 4 full clip after the gap */
    uint8_t *pcm;                           /* 16: block + 0x840 */
    uint32_t bytes, api_hits, swaps, last_w1, last_w2, skips, calls, bps;
    uint64_t t1;                            /* 56: counter when the clip started */
    struct { uint32_t kind, a, b, c; uint64_t p, lr; } call[SHS_CALLS];
} FxZ63ShsState;
_Static_assert(__builtin_offsetof(FxZ63ShsState, pcm) == 16 &&
               __builtin_offsetof(FxZ63ShsState, bytes) == 24 &&
               __builtin_offsetof(FxZ63ShsState, swaps) == 32 &&
               __builtin_offsetof(FxZ63ShsState, skips) == 44 &&
               __builtin_offsetof(FxZ63ShsState, calls) == 48 &&
               __builtin_offsetof(FxZ63ShsState, bps) == 52 &&
               __builtin_offsetof(FxZ63ShsState, t1) == 56 &&
               __builtin_offsetof(FxZ63ShsState, call) == 64 &&
               sizeof(FxZ63ShsState) == 0x840, "shutter_sound/shs.h layout");

/* Written by build_z63_card_port.py: the cave page, the two handler entries
 * (audio API, PCM submit) and the handler bytes linked at cave + 0x40. */
extern const struct { uint64_t cave, entry[2]; uint32_t bytes, reserved; } fx_z63_shs_layout;
extern const uint8_t fx_z63_shs_blob[];

static const struct { uint64_t site; uint32_t stock; } shs_sites[2] = {
    {UINT64_C(0x40e4043c), UINT32_C(0xf81c0ffe)},  /* audio API: str x30,[sp,#-0x40]! */
    {UINT64_C(0x40d28024), UINT32_C(0xd10243ff)},  /* PCM submit: sub sp,sp,#0x90 */
};
#define SHS_PORT_MAGIC UINT32_C(0x31535846)       /* "FXS1" at cave + 0x10 */
static _Atomic uint32_t shs_installed;            /* 1 installed, 2 refused */

static uint32_t shs_rd32(uint64_t at) { return *(volatile const uint32_t *)(uintptr_t)at; }
static uint64_t shs_rd64(uint64_t at) { return *(volatile const uint64_t *)(uintptr_t)at; }
static uint32_t shs_b(uint64_t from, uint64_t to)
{
    return UINT32_C(0x14000000) | ((uint32_t)((int64_t)(to - from) / 4) & UINT32_C(0x3ffffff));
}

static int shs_hook(void)
{
    unsigned hooked = 0u;
    int ok = 1;
    for (; ok && hooked < 2u; ++hooked)
        ok = fx_z63_port_text_word(shs_sites[hooked].site, shs_sites[hooked].stock,
                                   shs_b(shs_sites[hooked].site, fx_z63_shs_layout.entry[hooked])) == FX_OK;
    if (!ok)
        while (hooked--)
            fx_z63_port_text_restore(shs_sites[hooked].site);
    return ok;
}

/* Copies the handlers into the cave and hooks both functions; 1 when in place.
 * The copy is made once per power-on (the cave may hold power-on garbage: the
 * run-time words are cleared before any branch can reach the handlers); after
 * a rollback (state 3) only the two branches are written again, and the state
 * block published before stays in use. */
static int shs_install(void)
{
    uint32_t state = atomic_load_explicit(&shs_installed, memory_order_acquire);
    if (state == 1u || state == 2u)
        return state == 1u;
    int ok = 1;
    if (state == 0u) {
        const uint64_t cave = fx_z63_shs_layout.cave;
        const uint32_t bytes = fx_z63_shs_layout.bytes;
        static const uint8_t zero[0x40];
        ok = bytes && bytes <= 0x1000u - 0x40u;
        for (unsigned i = 0u; ok && i < 2u; ++i)
            ok = shs_rd32(shs_sites[i].site) == shs_sites[i].stock;
        ok = ok && fx_z63_port_cave_write(cave, zero, sizeof(zero)) == FX_OK;
        ok = ok && fx_z63_port_cave_write(cave + 0x40u, fx_z63_shs_blob, bytes) == FX_OK;
        for (uint32_t i = 0u; ok && i < bytes; ++i)
            ok = *(volatile const uint8_t *)(uintptr_t)(cave + 0x40u + i) == fx_z63_shs_blob[i];
    }
    ok = ok && shs_hook();
    if (ok && state == 0u) {
        uint32_t magic = SHS_PORT_MAGIC;
        (void)fx_z63_port_cave_write(fx_z63_shs_layout.cave + 0x10u, &magic, 4u);
    }
    atomic_store_explicit(&shs_installed, ok ? 1u : state == 0u ? 2u : 3u, memory_order_release);
    return ok;
}

/* Rollback: the stock first instructions back; the cave and block stay. */
static void shs_unhook(void)
{
    if (atomic_load_explicit(&shs_installed, memory_order_acquire) != 1u)
        return;
    for (unsigned i = 0u; i < 2u; ++i)
        fx_z63_port_text_restore(shs_sites[i].site);
    atomic_store_explicit(&shs_installed, 3u, memory_order_release);
}

static volatile FxZ63ShsState *shs_published(void)
{
    uint32_t state = atomic_load_explicit(&shs_installed, memory_order_acquire);
    if ((state != 1u && state != 3u) || shs_rd32(fx_z63_shs_layout.cave + 8u) != 1u)
        return 0;
    return (volatile FxZ63ShsState *)(uintptr_t)shs_rd64(fx_z63_shs_layout.cave);
}

static void shs_flush(const volatile void *p, uint32_t n)
{
    uintptr_t at = (uintptr_t)p & ~(uintptr_t)63u, end = (uintptr_t)p + n;
    for (; at < end; at += 64u) __asm__ volatile("dc civac, %0" : : "r"(at) : "memory");
    __asm__ volatile("dsb sy" : : : "memory");
}

/* The state block, taken once per power-on from the audio pool (as the module
 * did) and published to the handlers: the pointer first, then valid = 1. 0
 * while the handlers are not installed or neither pool has room yet. */
static volatile FxZ63ShsState *shs_block(void)
{
    if (!shs_install())
        return 0;
    volatile FxZ63ShsState *have = shs_published();
    if (have)
        return have;
    uint32_t need = (uint32_t)sizeof(FxZ63ShsState) + 64u + SHS_CAP;
    uint32_t (*pool_size)(uint32_t) = (uint32_t (*)(uint32_t))(uintptr_t)SHS_POOL_SIZE;
    void *(*alloc)(uint32_t, uint32_t) = (void *(*)(uint32_t, uint32_t))(uintptr_t)SHS_POOL_ALLOC;
    uint32_t pool = pool_size(0u) >= need ? 0u : 1u;
    if (pool_size(pool) < need)
        return 0;
    uint8_t *block = alloc(need, pool);
    if (!block)
        return 0;
    fx_memset(block, 0, need);
    volatile FxZ63ShsState *st = (volatile FxZ63ShsState *)block;
    st->pcm = (uint8_t *)(((uintptr_t)block + sizeof(FxZ63ShsState) + 63u) & ~(uintptr_t)63u);
    st->cap = SHS_CAP;
    st->magic = SHS_MAGIC;
    shs_flush(block, need);
    uint64_t pointer = (uint64_t)(uintptr_t)block;
    uint32_t one = 1u;
    if (fx_z63_port_cave_write(fx_z63_shs_layout.cave, &pointer, 8u) != FX_OK ||
        fx_z63_port_cave_write(fx_z63_shs_layout.cave + 8u, &one, 4u) != FX_OK)
        return 0;
    return st;
}

static void shs_disarm(void)
{
    volatile FxZ63ShsState *st = shs_published();
    if (st && st->mode) {
        st->mode = 0u;
        (void)fx_card_boot_wait_ms(0, 300u);   /* a handler that armed may still read the buffer */
    }
}

/* Copies the parsed clip into the block as 48 kHz stereo; 1 when armed. */
static int shs_arm(const wav_shutter_view *view)
{
    if (!view || !view->pcm || view->sample_rate_hz != 48000u ||
        (view->channels != 1u && view->channels != 2u))
        return 0;
    volatile FxZ63ShsState *st = shs_block();
    if (!st)
        return 0;
    shs_disarm();
    uint8_t *out = st->pcm;
    uint32_t cap = st->cap, n = 0u;
    fx_memset(out, 0, cap);
    if (view->channels == 2u) {
        n = view->pcm_bytes < cap ? (uint32_t)view->pcm_bytes : cap;
        n -= n % 192u;
        fx_memcpy(out, view->pcm, n);
    } else {
        uint32_t frames = (uint32_t)(view->pcm_bytes / 2u);
        if (frames > cap / 4u) frames = cap / 4u;
        frames -= frames % 48u;
        for (uint32_t i = 0u; i < frames; ++i) {
            out[4u * i] = out[4u * i + 2u] = view->pcm[2u * i];
            out[4u * i + 1u] = out[4u * i + 3u] = view->pcm[2u * i + 1u];
        }
        n = frames * 4u;
    }
    shs_flush(out, cap);
    st->bps = 192000u;
    st->bytes = n;
    st->mode = n ? 4u : 0u;
    shs_flush(st, (uint32_t)sizeof(FxZ63ShsState));
    return n != 0u;
}

static void shs_save(uint32_t preset)
{
    char digit = (char)('0' + (preset <= FX_Z63_WAV_SHUTTER_PRESETS ? preset : 0u));
    int32_t fd = fx_z63_journal_native_open(SHS_CFG_PATH, 0x301u, 0u);  /* 0x101 does not rewrite an existing file */
    if (fd < 0)
        return;
    uint32_t done = 0u;
    (void)fx_z63_journal_native_write(fd, &digit, 1u, &done, 0);
    (void)fx_card_boot_close(0, fd);
}
#else
static void shs_unhook(void) {}
static int shs_arm(const wav_shutter_view *view) { (void)view; return 1; }
static void shs_disarm(void) {}
static void shs_save(uint32_t preset) { (void)preset; }
#endif

static int wav_take(FxZ63WavShutter *state, int spin)
{
    uint32_t tries = 0u;
    while (atomic_exchange_explicit(&state->lock, 1u, memory_order_acquire)) {
        if (!spin || ++tries >= 200000u)
            return 0;
#if defined(__aarch64__)
        __asm__ volatile("yield");
#endif
    }
    return 1;
}

static void wav_give(FxZ63WavShutter *state)
{
    atomic_store_explicit(&state->lock, 0u, memory_order_release);
}

static void wav_clear_view(FxZ63WavShutter *state)
{
    state->file_bytes = 0u;
    state->view.pcm = 0;
    state->view.pcm_bytes = 0u;
    state->view.sample_rate_hz = 0u;
    state->view.frame_count = 0u;
    state->view.duration_ms_floor = 0u;
    state->view.channels = 0u;
    state->view.bytes_per_frame = 0u;
}

#if defined(__aarch64__)
/* In pieces shorter than one 512-byte sector, through a stack buffer. Camera
 * 2026-12-11: a read covering whole sectors is transferred by the card driver
 * straight into the caller's memory and the CPU then saw stale cache lines; a
 * read covering no whole sector is copied from the driver's own buffer and was
 * right every time. A second pass in pieces of another size must agree. */
static int wav_read_pass(uint32_t preset, uint8_t *buffer, uint32_t capacity,
                         uint32_t *out_bytes, uint32_t piece, int verify)
{
    int fd = fx_card_boot_open(0, wav_paths[preset - 1u], FX_TEXT_READ);
    if (fd < 0)
        return 0;
    uint8_t bounce[256];
    uint32_t total = 0u;
    int ok = 1;
    for (;;) {
        uint32_t chunk = 0u;
        uint32_t want = (verify ? *out_bytes : capacity) - total;
        if (want > piece)
            want = piece;
        if (!want)
            break;
        uint32_t rc = fx_card_boot_read_native(0, fd, bounce, want, &chunk);
        if (rc != 0u || chunk > want) { ok = 0; break; }
        if (verify) {
            for (uint32_t i = 0u; i < chunk; ++i)
                if (buffer[total + i] != bounce[i]) { ok = 0; break; }
            if (!ok) break;
        } else {
            fx_memcpy(buffer + total, bounce, chunk);
        }
        total += chunk;
        if (chunk == 0u || total == capacity)
            break;
    }
    (void)fx_card_boot_close(0, fd);
    if (!ok || total == 0u || (verify && total != *out_bytes))
        return 0;
    *out_bytes = total;
    return 1;
}

static int wav_read_preset(uint32_t preset, uint8_t *buffer,
                           uint32_t capacity, uint32_t *out_bytes)
{
    if (!buffer || !out_bytes || preset == 0u ||
        preset > FX_Z63_WAV_SHUTTER_PRESETS)
        return 0;
    uint32_t bytes = 0u;
    if (!wav_read_pass(preset, buffer, capacity, &bytes, 256u, 0) ||
        !wav_read_pass(preset, buffer, capacity, &bytes, 200u, 1))
        return 0;
    *out_bytes = bytes;
    return 1;
}
#else
extern int fx_test_z63_wav_read(uint32_t preset, uint8_t *buffer,
                                uint32_t capacity, uint32_t *out_bytes);
static int wav_read_preset(uint32_t preset, uint8_t *buffer,
                           uint32_t capacity, uint32_t *out_bytes)
{
    return fx_test_z63_wav_read(preset, buffer, capacity, out_bytes);
}
#endif

int fx_z63_wav_shutter_allowed(const FxZ63PortState *port)
{
    return port && fx_z63_item51_master(&port->item51) &&
        fx_z63_fenestra_feature_allowed(port, FX_Z63_WAV_SHUTTER_FEATURE_ID);
}

uint32_t fx_z63_wav_shutter_selected(const FxZ63PortState *port)
{
    if (!port || !fx_z63_wav_shutter_allowed(port))
        return 0u;
    uint32_t selected = atomic_load_explicit(&port->wav_shutter.selected,
                                             memory_order_acquire);
    return selected <= FX_Z63_WAV_SHUTTER_PRESETS ? selected : 0u;
}

static int wav_select(FxZ63PortState *port, uint32_t preset, int save);

int fx_z63_wav_shutter_select(FxZ63PortState *port, uint32_t preset)
{
    return wav_select(port, preset, 1);
}

static int wav_apply(FxZ63PortState *port, uint32_t preset, int save);

static int wav_select(FxZ63PortState *port, uint32_t preset, int save)
{
    if (!port || !fx_z63_wav_shutter_allowed(port))
        return 0;
    return wav_apply(port, preset, save);
}

/* wav_select without the allowed() check, for the gate's arm (which runs
 * before the feature reads as allowed). */
static int wav_apply(FxZ63PortState *port, uint32_t preset, int save)
{
    if (!port || preset > FX_Z63_WAV_SHUTTER_PRESETS)
        return 0;
    FxZ63WavShutter *state = &port->wav_shutter;
    if (!wav_take(state, 1))
        return 0;
    int ok = 0;
    if (preset == 0u) {
        shs_disarm();
        wav_clear_view(state);
        atomic_store_explicit(&state->selected, 0u, memory_order_release);
        state->last_result = WAV_SHUTTER_OK;
        ok = 1;
    } else {
        if (!state->file)
            state->file = (uint8_t *)fx_card_boot_allocate(
                0, WAV_SHUTTER_MAX_FILE_BYTES + 1u);
        if (state->file) {
            uint32_t bytes = 0u;
            if (wav_read_preset(preset, state->file,
                                WAV_SHUTTER_MAX_FILE_BYTES + 1u, &bytes)) {
                wav_shutter_view view;
                wav_shutter_result result =
                    wav_shutter_parse(state->file, bytes, &view);
                if (result == WAV_SHUTTER_OK && !shs_arm(&view))
                    result = WAV_SHUTTER_UNSUPPORTED;   /* not 48 kHz, or no audio memory */
                state->last_result = result;
                if (result == WAV_SHUTTER_OK) {
                    state->view = view;
                    state->file_bytes = bytes;
                    atomic_store_explicit(&state->selected, preset,
                                          memory_order_release);
                    ok = 1;
                } else {
                    shs_disarm();
                    wav_clear_view(state);
                    atomic_store_explicit(&state->selected, 0u,
                                          memory_order_release);
                }
            } else {
                state->last_result = WAV_SHUTTER_INVALID_ARGUMENT;
                shs_disarm();
                wav_clear_view(state);
                atomic_store_explicit(&state->selected, 0u, memory_order_release);
            }
        } else {
            state->last_result = WAV_SHUTTER_LIMIT;
        }
    }
    wav_give(state);
    if (ok && save)
        shs_save(preset);
    return ok;
}

#if defined(__aarch64__)
/* Checked once per power-on, before the first install (the gate's arm can
 * run before prepare): while shutter.wlm is on the card the sites are its. */
extern int fx_card_port_card_mounted(void);

/* from_arm: before the card is mounted, answer "module" (do nothing) and
 * leave the check to prepare. */
static int shs_module_on_card(int from_arm)
{
    static _Atomic uint32_t checked;          /* 1 no module, 2 module */
    uint32_t c = atomic_load_explicit(&checked, memory_order_acquire);
    if (!c && from_arm && !fx_card_port_card_mounted())
        return 1;
    if (!c) {
        int fd = fx_card_boot_open(0, SHS_MODULE_PATH, FX_TEXT_READ);
        c = fd >= 0 ? 2u : 1u;
        if (fd >= 0)
            (void)fx_card_boot_close(0, fd);
        if (c == 2u && atomic_load_explicit(&shs_installed, memory_order_acquire) == 0u)
            atomic_store_explicit(&shs_installed, 2u, memory_order_release);
        atomic_store_explicit(&checked, c, memory_order_release);
    }
    return c == 2u;
}
#endif

/* Power-on: restore the saved choice once the audio pool has room (the module
 * waited up to 10 s for it). Runs on the card worker after the gate boot. */
void fx_z63_wav_shutter_prepare(FxZ63PortState *port)
{
#if defined(__aarch64__)
    if (!port || !fx_z63_wav_shutter_allowed(port))
        return;
    /* The shutter.wlm module (z6iii-shutter-sound) hooks the same two
     * functions. While it is on the card it keeps them and the built-in stays
     * off: its builds up to 2026-12-19 overflow their stack when they find the
     * hooks taken, which stops the camera. */
    if (shs_module_on_card(0))
        return;
    (void)shs_install();
#else
    (void)port;
#endif
}

#if defined(__aarch64__)
/* The preset saved in SHUT.CFG, 0 when none. */
static uint32_t shs_saved(void)
{
    int fd = fx_card_boot_open(0, SHS_CFG_PATH, FX_TEXT_READ);
    if (fd < 0)
        return 0u;
    char digit = 0;
    uint32_t got = 0u;
    uint32_t rc = fx_card_boot_read_native(0, fd, &digit, 1u, &got);
    (void)fx_card_boot_close(0, fd);
    if (rc != 0u || got != 1u || digit < '1' || digit > '0' + (char)FX_Z63_WAV_SHUTTER_PRESETS)
        return 0u;
    return (uint32_t)(digit - '0');
}
#endif

void fx_z63_wav_shutter_boot(FxZ63PortState *port)
{
#if defined(__aarch64__)
    if (!port || !fx_z63_wav_shutter_allowed(port) || !shs_install())
        return;
    uint32_t preset = shs_saved();
    if (!preset)
        return;
    for (uint32_t waited = 0u; !shs_block(); waited += 100u)
        if (waited >= 10000u || fx_card_boot_wait_ms(0, 100u) != FX_OK)
            return;
    (void)wav_select(port, preset, 0);
#else
    (void)port;
#endif
}

/* The gate switched it on (again): hooks back and the saved sound reloaded.
 * Runs before the feature reads as allowed, so no allowed() check. A module
 * still on the card (state 2) keeps the sites. */
void fx_z63_wav_shutter_arm(FxZ63PortState *port)
{
#if defined(__aarch64__)
    if (!port || shs_module_on_card(1) ||
        atomic_load_explicit(&shs_installed, memory_order_acquire) == 2u)
        return;
    if (!fx_z63_item51_master(&port->item51) || !shs_install())
        return;
    uint32_t preset = shs_saved();
    if (preset && shs_block())
        (void)wav_apply(port, preset, 0);
#else
    (void)port;
#endif
}

void fx_z63_wav_shutter_rollback(FxZ63PortState *port)
{
    if (!port)
        return;
    FxZ63WavShutter *state = &port->wav_shutter;
    if (!wav_take(state, 1))
        return;
    shs_disarm();
    shs_unhook();
    if (state->file)
        fx_card_boot_release(0, state->file);
    state->file = 0;
    wav_clear_view(state);
    atomic_store_explicit(&state->selected, 0u, memory_order_release);
    state->last_result = WAV_SHUTTER_OK;
    wav_give(state);
}

void fx_z63_wav_shutter_bind_sink(FxZ63WavShutterSink sink)
{
    atomic_store_explicit(&wav_sink, sink, memory_order_release);
}

uint64_t fx_z63_wav_shutter_play(uint64_t sound_id, uint64_t callback,
                                 uint64_t a2, uint64_t a3, uint64_t a4,
                                 uint64_t a5, uint64_t a6, uint64_t a7)
{
    FxZ63PortState *port = fx_z63_port_state();
    if (port && sound_id == 7u && fx_z63_wav_shutter_allowed(port)) {
        FxZ63WavShutter *state = &port->wav_shutter;
        if (wav_take(state, 0)) {
            int played = 0;
            if (atomic_load_explicit(&state->selected, memory_order_acquire) != 0u &&
                state->view.pcm && state->view.pcm_bytes) {
                FxZ63WavShutterSink sink =
                    atomic_load_explicit(&wav_sink, memory_order_acquire);
                if (sink)
                    played = sink(&state->view, (uint32_t)sound_id);
            }
            wav_give(state);
            if (played)
                return 1u;
        }
    }
    return fx_z63_wav_stock_play(sound_id, callback, a2, a3, a4, a5, a6, a7);
}
