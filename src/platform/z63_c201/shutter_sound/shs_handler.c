/* Shutter-sound handlers: logic. Called from shs_entry.S with a pointer to
 * the saved register frame. No globals: the only memory written is the
 * state block and the frame (on the caller's stack). */
#include "shs.h"

typedef volatile struct shs_block vblock;
typedef volatile struct shs_rec vrec;

/* 5.1: return the trusted state block or 0. The valid word is read with
 * acquire so that the address read after it is the one the Port published
 * before setting the word. */
__attribute__((always_inline))
static inline vblock *shs_trusted(void)
{
    const volatile struct shs_cave_hdr *h = shs_hw_cave();
    if (__atomic_load_n(&h->valid, __ATOMIC_ACQUIRE) != SHS_HDR_VALID)
        return 0;
    uint64_t addr = h->block;
    if (addr == 0)
        return 0;
    vblock *b = (vblock *)(uintptr_t)addr;
    if (b->magic != SHS_MAGIC)
        return 0;
    return b;
}

/* 4.1: write one recorder entry at calls % 64, then bump calls. */
__attribute__((always_inline))
static inline vrec *shs_record(vblock *b, uint32_t kind, uint32_t a,
                               uint32_t bb, uint64_t q0, uint64_t q1)
{
    uint32_t n = b->calls;
    vrec *r = &b->call[n % SHS_REC_COUNT];
    r->kind = kind;
    r->a = a;
    r->b = bb;
    r->tick = (uint32_t)shs_hw_cntvct();
    r->q0 = q0;
    r->q1 = q1;
    b->calls = n + 1u;
    return r;
}

__attribute__((always_inline))
static inline uint32_t shs_kind(uint32_t tag, uint32_t mode, uint32_t armed)
{
    return tag | (mode << 8) | (armed << 16);
}

/* Addendum B: modes 1, 3 and 4 play; 0, 2 and anything else are off. */
__attribute__((always_inline))
static inline int shs_mode_on(uint32_t mode)
{
    return mode == SHS_MODE_STOCK || mode == SHS_MODE_FULL_NOW ||
           mode == SHS_MODE_PLAY;
}

__attribute__((always_inline))
static inline void shs_arm(vblock *b, uint32_t phase)
{
    b->armed = phase;
    b->api_hits = b->api_hits + 1u;
}

/* 5.3: true if a clip started at t1 is still playing now.
 * finished  <=>  floor(el * bps / freq) >= bytes  <=>  el * bps >= bytes * freq
 * (freq > 0, all integers). Both products are formed in 128 bits, so any
 * el (full 64-bit range) and any u32 bps/bytes/freq is exact. */
__attribute__((always_inline))
static inline int shs_still_playing(vblock *b)
{
    uint64_t t1 = b->t1;
    if (t1 == 0)
        return 0;
    uint64_t freq = shs_hw_cntfrq();
    if (freq == 0)
        return 0;
    uint64_t el = shs_hw_cntvct() - t1;
    unsigned __int128 played = (unsigned __int128)el * b->bps;
    unsigned __int128 need = (unsigned __int128)b->bytes * freq;
    return played < need;
}

/* 5.2 audio API handler (addendum B.1). Never changes the frame.
 * disable_tail_calls: the firmware stop function is reached with BLR (it
 * returns here, then the stub), never with a BR tail call, so a BTI landing
 * pad ("bti c") at 0x40e407bc would also accept it. Costs a 16-byte frame. */
__attribute__((disable_tail_calls))
SHS_CODE void shs_api_c(struct shs_frame *f)
{
    vblock *b = shs_trusted();
    if (!b)
        return;

    uint32_t mode = b->mode;
    uint32_t armed = b->armed;
    uint32_t w0 = (uint32_t)f->x[0];
    uint32_t w1 = (uint32_t)f->x[1];
    uint64_t x3 = f->x[3];
    uint64_t lr = f->lr;

    vrec *r = shs_record(b, shs_kind(1u, mode, armed), w0, w1, x3, lr);

    if (!shs_mode_on(mode) || x3 != SHS_ENGINE_CB)
        return;

    if (lr == SHS_CALLER_W1) {
        if (w0 == 1u || w0 == 2u) {
            shs_arm(b, w0);
            return;
        }
        shs_arm(b, 3u);
        /* the stop check runs in modes 3 and 4, not in mode 1 */
        if (mode != SHS_MODE_STOCK && shs_still_playing(b)) {
            r->kind = r->kind | SHS_REC_STOPPED;
            shs_hw_fw_stop();
        }
    } else if (lr == SHS_CALLER_W2) {
        if (w1 == 0u)
            shs_arm(b, 3u);
    } else if (lr == SHS_CALLER_W3) {
        shs_arm(b, 3u);
    }
}

/* Point the submission at len bytes from addr: one chunk, or two when
 * len / 4 > 0xffff. w1/w2 are written as 32-bit values (upper halves 0). */
__attribute__((always_inline))
static inline void shs_give(struct shs_frame *f, vblock *b, uint64_t addr,
                            uint32_t len)
{
    uint32_t chunks = (len / 4u > 0xffffu) ? 2u : 1u;
    f->x[2] = (uint64_t)chunks;
    f->x[1] = (uint64_t)(len / chunks);
    f->x[0] = addr;
    b->swaps = b->swaps + 1u;
}

/* Addendum B.2, mode 3 phase 2: bytes of the clip played by now,
 *   played = floor(el * bps / freq) rounded down to 4,
 * or bytes when the clip has ended or freq is 0 (the caller then plays the
 * silence tail). el * bps is formed in 128 bits and compared with
 * bytes * freq: floor(el*bps/freq) >= bytes <=> el*bps >= bytes*freq. (If
 * bytes were not a multiple of 4, the spec's test on the rounded value could
 * differ only where bytes - played < 4, whose rest rounds to 0 and also gives
 * the tail.) Otherwise el*bps < bytes*freq < 2^32 * 2^32, so the low 64 bits
 * are the whole product and a 64-bit udiv is exact. freq is CNTFRQ_EL0,
 * whose bits 63:32 are RES0; the cast keeps that bound whatever the accessor
 * returns. Exact for any 64-bit el and any u32 bps and bytes; no helper call. */
__attribute__((always_inline))
static inline uint32_t shs_played(vblock *b, uint32_t bytes)
{
    uint64_t freq = (uint32_t)shs_hw_cntfrq();
    if (freq == 0)
        return bytes;
    uint64_t el = shs_hw_cntvct() - b->t1;
    unsigned __int128 p = (unsigned __int128)el * b->bps;
    if (p >= (unsigned __int128)bytes * freq)
        return bytes;
    return (uint32_t)((uint64_t)p / freq) & ~3u;
}

/* 5.4 PCM submit handler (addendum B.2). May rewrite frame x0, x1, x2. */
SHS_CODE void shs_pcm_c(struct shs_frame *f)
{
    vblock *b = shs_trusted();
    if (!b)
        return;

    uint32_t mode = b->mode;
    uint32_t armed = b->armed;
    uint64_t x0 = f->x[0];
    uint32_t w1 = (uint32_t)f->x[1];
    uint32_t w2 = (uint32_t)f->x[2];
    uint32_t w3 = (uint32_t)f->x[3];
    uint32_t w4 = (uint32_t)f->x[4];

    shs_record(b, shs_kind(2u, mode, armed), w1, w2, x0,
               (uint64_t)w3 | ((uint64_t)w4 << 32));

    if (armed == 0u)
        return;
    b->armed = 0u;
    b->last_w1 = w1;
    b->last_w2 = w2;

    uint64_t base = (uint64_t)(uintptr_t)b;
    uint64_t pcm = b->pcm;
    if (pcm < base + SHS_PCM_WIN_LO || pcm >= base + SHS_PCM_WIN_HI)
        return;
    if (!shs_mode_on(mode))
        return;

    /* armed 1 -> phase 1, 2 -> phase 2, 3 -> phase 2 in mode 4, else 1 */
    uint32_t phase = armed;
    if (armed == 3u)
        phase = (mode == SHS_MODE_PLAY) ? 2u : 1u;
    if (phase != 1u && phase != 2u)
        return; /* not a value the API handler writes: leave the call alone */

    uint64_t stock = (uint64_t)w1 * w2;
    uint32_t cap = b->cap;
    uint32_t bytes = b->bytes;

    if (mode == SHS_MODE_STOCK) {
        /* piece p of the clip at the stock length: offset (p-1)*stock.
         * offset + stock = p * stock; tested as stock > cap first so that
         * p * stock (p <= 2, stock <= cap < 2^32) cannot wrap. */
        if (stock > cap || phase * stock > cap)
            goto skip;
        f->x[0] = pcm + (phase - 1u) * stock;
        b->swaps = b->swaps + 1u;
        return;
    }

    if (phase == (mode == SHS_MODE_PLAY ? 2u : 1u)) {
        /* whole clip: mode 4 phase 2, mode 3 phase 1 */
        b->t1 = shs_hw_cntvct();
        if (bytes == 0u)
            goto skip;
        shs_give(f, b, pcm, bytes);
        return;
    }

    if (mode == SHS_MODE_FULL_NOW) {
        /* mode 3 phase 2: the rest of the clip from where it is by now */
        uint32_t played = shs_played(b, bytes);
        if (played < bytes) {
            uint32_t rest = (bytes - played) & ~7u;
            if (rest != 0u) {
                shs_give(f, b, pcm + played, rest);
                return;
            }
        }
    }

    /* silence tail: mode 4 phase 1; mode 3 phase 2 once the clip is over */
    if ((uint64_t)bytes + stock > cap)
        goto skip;
    f->x[0] = pcm + cap - stock;
    b->swaps = b->swaps + 1u;
    return;
skip:
    b->skips = b->skips + 1u;
}
