/* Shutter-sound handlers: shared layout and hardware accessors.
 *
 * Target build: accessors read the real cave header, the system counter and
 * call the firmware stop function through a register.
 * Host build (-DSHS_HOST_TEST): accessors are test doubles in test_host.c.
 */
#ifndef SHS_H
#define SHS_H

#include <stdint.h>
#include <stddef.h>

/* ---- fixed addresses and values (spec sections 2, 3, 5; addendum A, B) ---- */
/* Cave base: 0x417fc000 in the Port, 0x41780000 in shutter.wlm
 * (build with -DSHS_CAVE_BASE=0x41780000). The code is linked at base + 0x40. */
#ifndef SHS_CAVE_BASE
#define SHS_CAVE_BASE      0x417fc000u
#endif
#define SHS_HDR_VALID      1u
#define SHS_MAGIC          0x32444e53u
#define SHS_MODE_STOCK     1u   /* clip replaces the stock pieces, stock length */
#define SHS_MODE_FULL_NOW  3u   /* whole clip from the first piece */
#define SHS_MODE_PLAY      4u   /* whole clip after the gap (SPEC.md) */
#define SHS_ENGINE_CB      0x40f89678u
#define SHS_CALLER_W1      0x40e40408u
#define SHS_CALLER_W2      0x40e405a4u
#define SHS_CALLER_W3      0x40e40608u
#define SHS_FW_STOP        0x40e407bcu
#define SHS_PCM_WIN_LO     0x840u
#define SHS_PCM_WIN_HI     0x880u
#define SHS_REC_COUNT      64u
#define SHS_REC_STOPPED    (1u << 24)

/* ---- cave header (Port writes, handlers read) ---- */
struct shs_cave_hdr {
    uint64_t block;     /* +0x00 state block address, 0 until published */
    uint32_t valid;     /* +0x08 1 once block is valid */
    uint32_t pad0;      /* +0x0c */
    uint32_t done;      /* +0x10 install marker (unused here) */
};

/* ---- call recorder entry (32 bytes) ---- */
struct shs_rec {
    uint32_t kind;      /* 1|2  | mode<<8 | armed<<16 [| bit24 stop] */
    uint32_t a;         /* API: w0   PCM: w1 */
    uint32_t b;         /* API: w1   PCM: w2 */
    uint32_t tick;      /* low 32 bits of cntvct_el0 */
    uint64_t q0;        /* API: x3   PCM: x0 */
    uint64_t q1;        /* API: x30  PCM: w3 | w4<<32 */
};

/* ---- state block (0x840 bytes, PCM follows) ---- */
struct shs_block {
    uint32_t magic;     /* 0 */
    uint32_t mode;      /* 4 */
    uint32_t armed;     /* 8  (H) */
    uint32_t cap;       /* 12 */
    uint64_t pcm;       /* 16 */
    uint32_t bytes;     /* 24 */
    uint32_t api_hits;  /* 28 (H) */
    uint32_t swaps;     /* 32 (H) */
    uint32_t last_w1;   /* 36 (H) */
    uint32_t last_w2;   /* 40 (H) */
    uint32_t skips;     /* 44 (H) */
    uint32_t calls;     /* 48 (H) */
    uint32_t bps;       /* 52 */
    uint64_t t1;        /* 56 (H) */
    struct shs_rec call[SHS_REC_COUNT]; /* 64 (H) */
};

_Static_assert(sizeof(struct shs_rec) == 32, "rec size");
_Static_assert(offsetof(struct shs_block, pcm) == 16, "pcm off");
_Static_assert(offsetof(struct shs_block, bytes) == 24, "bytes off");
_Static_assert(offsetof(struct shs_block, calls) == 48, "calls off");
_Static_assert(offsetof(struct shs_block, bps) == 52, "bps off");
_Static_assert(offsetof(struct shs_block, t1) == 56, "t1 off");
_Static_assert(offsetof(struct shs_block, call) == 64, "call off");
_Static_assert(sizeof(struct shs_block) == 0x840, "block size");
_Static_assert(offsetof(struct shs_cave_hdr, valid) == 8, "valid off");
_Static_assert(offsetof(struct shs_cave_hdr, done) == 16, "done off");

/* ---- register frame built by shs_entry.S ----
 * x[0..8] = x0..x8 at entry, lr = x30 at entry. The stubs reload x0..x8 and
 * x30 from here, so a handler changes an argument by writing x[n]. */
struct shs_frame {
    uint64_t x[9];
    uint64_t lr;
};
#define SHS_FRAME_SIZE 80
_Static_assert(sizeof(struct shs_frame) == SHS_FRAME_SIZE, "frame size");

void shs_api_c(struct shs_frame *f);
void shs_pcm_c(struct shs_frame *f);

/* ---- placement and hardware accessors ---- */
#ifdef SHS_HOST_TEST

#define SHS_CODE
/* The double gets the base the handler asks for, so a test can check that
 * the handler follows SHS_CAVE_BASE. */
const volatile struct shs_cave_hdr *shs_test_cave(uint64_t base);
uint64_t shs_test_cntvct(void);
uint64_t shs_test_cntfrq(void);
void shs_test_fw_stop(void);

static inline const volatile struct shs_cave_hdr *shs_hw_cave(void) { return shs_test_cave(SHS_CAVE_BASE); }
static inline uint64_t shs_hw_cntvct(void) { return shs_test_cntvct(); }
static inline uint64_t shs_hw_cntfrq(void) { return shs_test_cntfrq(); }
static inline void shs_hw_fw_stop(void) { shs_test_fw_stop(); }

#else /* target */

#define SHS_CODE __attribute__((section(".cave")))

__attribute__((always_inline))
static inline const volatile struct shs_cave_hdr *shs_hw_cave(void)
{
    return (const volatile struct shs_cave_hdr *)(uintptr_t)SHS_CAVE_BASE;
}

__attribute__((always_inline))
static inline uint64_t shs_hw_cntvct(void)
{
    uint64_t v;
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(v));
    return v;
}

__attribute__((always_inline))
static inline uint64_t shs_hw_cntfrq(void)
{
    uint64_t v;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(v));
    return v;
}

/* Firmware "stop current sound" (no args, no result, AAPCS64). Called
 * through a register: the address is an integer constant, never a bl. */
__attribute__((always_inline))
static inline void shs_hw_fw_stop(void)
{
    ((void (*)(void))(uintptr_t)SHS_FW_STOP)();
}

#endif

#endif /* SHS_H */
