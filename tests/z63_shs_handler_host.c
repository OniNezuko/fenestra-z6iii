/* Host-side tests for shs_handler.c (SPEC.md section 7, SPEC_MODES.md section C).
 * Build: clang -std=c11 -DSHS_HOST_TEST test_host.c shs_handler.c -o test_host.exe
 * Second base: add -DSHS_CAVE_BASE=0x41780000 -DSHS_TEST_EXPECT_BASE=0x41780000 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "shs.h"

/* C.14: the header base the handlers ask for must follow SHS_CAVE_BASE */
#ifndef SHS_TEST_EXPECT_BASE
#define SHS_TEST_EXPECT_BASE 0x417fc000u
#endif
_Static_assert(SHS_CAVE_BASE == SHS_TEST_EXPECT_BASE, "SHS_CAVE_BASE setting");

/* ---------------- test doubles ---------------- */
static struct shs_cave_hdr g_hdr;
static uint64_t g_now;
static uint64_t g_freq;
static int g_stops;
static uint64_t g_cave_asked;   /* last base passed to the header accessor */
static int g_cave_wrong;        /* accesses with a base other than expected */

const volatile struct shs_cave_hdr *shs_test_cave(uint64_t base)
{
    g_cave_asked = base;
    if (base != SHS_TEST_EXPECT_BASE)
        g_cave_wrong++;
    return &g_hdr;
}
uint64_t shs_test_cntvct(void) { return g_now; }
uint64_t shs_test_cntfrq(void) { return g_freq; }
void shs_test_fw_stop(void) { g_stops++; }

/* block + room for the window the pcm pointer must fall in */
static _Alignas(64) unsigned char g_mem[0x880 + 64];
#define B ((struct shs_block *)g_mem)

#define FREQ 24000000ull
#define MS(n) ((uint64_t)(n) * (FREQ / 1000))
#define CB    SHS_ENGINE_CB
#define W1    SHS_CALLER_W1
#define W2    SHS_CALLER_W2
#define W3    SHS_CALLER_W3

/* junk in the upper halves of the argument registers */
#define HI 0xa5a5a5a500000000ull

static uint64_t pcm_addr(void)
{
    return ((uint64_t)(uintptr_t)g_mem + 0x840 + 63) & ~63ull;
}

static void setup(uint32_t mode, uint32_t bytes, uint32_t cap)
{
    memset(g_mem, 0, sizeof g_mem);
    B->magic = SHS_MAGIC;
    B->mode = mode;
    B->cap = cap;
    B->pcm = pcm_addr();
    B->bytes = bytes;
    B->bps = 192000;
    memset(&g_hdr, 0, sizeof g_hdr);
    g_hdr.block = (uint64_t)(uintptr_t)g_mem;
    g_hdr.valid = 1;
    g_hdr.done = 0x31535846;
    g_now = 1000000;
    g_freq = FREQ;
    g_stops = 0;
}

static void fill_frame(struct shs_frame *f)
{
    for (int i = 0; i < 9; i++)
        f->x[i] = 0x1111111100000000ull * (uint64_t)(i + 1) + 0x100u + (uint64_t)i;
    f->lr = 0x40000000;
}

/* ---------------- tiny test framework ---------------- */
static int g_fail_total, g_cur_fail, g_tests;

#define CHECK(cond) do { if (!(cond)) { \
    printf("    check failed (line %d): %s\n", __LINE__, #cond); g_cur_fail++; } } while (0)

static void run(const char *name, void (*fn)(void))
{
    g_cur_fail = 0;
    fn();
    g_tests++;
    printf("%-62s %s\n", name, g_cur_fail ? "FAIL" : "PASS");
    if (g_cur_fail)
        g_fail_total++;
}

/* ---------------- call helpers ---------------- */
/* API call; asserts the frame comes back bit-for-bit identical. */
static void api(uint32_t w0, uint32_t w1, uint64_t x3, uint64_t x30)
{
    struct shs_frame f, keep;
    fill_frame(&f);
    f.x[0] = HI | w0;
    f.x[1] = HI | w1;
    f.x[3] = x3;
    f.lr = x30;
    keep = f;
    shs_api_c(&f);
    CHECK(memcmp(&f, &keep, sizeof f) == 0);
}

/* PCM call; returns the frame after the handler. */
static struct shs_frame pcm(uint64_t x0, uint32_t w1, uint32_t w2, uint32_t w3, uint32_t w4)
{
    struct shs_frame f;
    fill_frame(&f);
    f.x[0] = x0;
    f.x[1] = HI | w1;
    f.x[2] = HI | w2;
    f.x[3] = HI | w3;
    f.x[4] = HI | w4;
    shs_pcm_c(&f);
    return f;
}

/* PCM frame unchanged apart from nothing: compare against an untouched one */
static int pcm_untouched(const struct shs_frame *f, uint64_t x0, uint32_t w1,
                         uint32_t w2, uint32_t w3, uint32_t w4)
{
    struct shs_frame e;
    fill_frame(&e);
    e.x[0] = x0;
    e.x[1] = HI | w1;
    e.x[2] = HI | w2;
    e.x[3] = HI | w3;
    e.x[4] = HI | w4;
    return memcmp(f, &e, sizeof e) == 0;
}

/* only x0/x1/x2 may differ from the input frame */
static int pcm_rest_kept(const struct shs_frame *f, uint32_t w3, uint32_t w4)
{
    struct shs_frame e;
    fill_frame(&e);
    if (f->x[3] != (HI | w3) || f->x[4] != (HI | w4))
        return 0;
    for (int i = 5; i < 9; i++)
        if (f->x[i] != e.x[i])
            return 0;
    return f->lr == e.lr;
}

static const uint64_t X0 = 0x2000000000001000ull; /* stock PCM address */

/* ---------------- tests ---------------- */
static void t01_untrusted(void)
{
    static unsigned char snap[sizeof g_mem];
    for (int v = 0; v < 3; v++) {
        setup(4, 9600, 288000);
        if (v == 0) g_hdr.valid = 0;
        if (v == 1) g_hdr.block = 0;
        if (v == 2) B->magic = 0x12345678;
        B->armed = 2; /* would swap if trusted */
        memcpy(snap, g_mem, sizeof g_mem);
        api(1, 0, CB, W1);
        api(0, 0, CB, W1);
        struct shs_frame f = pcm(X0, 4800, 1, 0, 0);
        CHECK(pcm_untouched(&f, X0, 4800, 1, 0, 0));
        CHECK(memcmp(snap, g_mem, sizeof g_mem) == 0);
        CHECK(g_stops == 0);
    }
    /* valid word other than 1 also fails the check */
    setup(4, 9600, 288000);
    g_hdr.valid = 2;
    api(1, 0, CB, W1);
    CHECK(B->calls == 0 && B->armed == 0);
}

static void t02_mode0(void)
{
    setup(0, 9600, 288000);
    api(1, 0, CB, W1);
    api(0, 0, CB, W1);
    api(0, 0, CB, W2);
    api(0, 0, CB, W3);
    struct shs_frame f = pcm(X0, 4800, 1, 7, 8);
    CHECK(pcm_untouched(&f, X0, 4800, 1, 7, 8));
    CHECK(B->calls == 5);
    CHECK(B->armed == 0 && B->api_hits == 0 && B->swaps == 0 && B->skips == 0);
    CHECK(B->t1 == 0 && B->last_w1 == 0 && B->last_w2 == 0);
    CHECK(B->call[0].kind == 1u && B->call[4].kind == 2u);
    CHECK(g_stops == 0);
    /* an unknown mode value is treated as off */
    setup(5, 9600, 288000);
    api(1, 0, CB, W1);
    CHECK(B->armed == 0 && B->calls == 1 && B->call[0].kind == (1u | 5u << 8));
}

static void t03_w1_pair(void)
{
    setup(4, 9600, 288000);
    g_now = 5000000;
    api(1, 0, CB, W1);
    CHECK(B->armed == 1 && B->api_hits == 1);
    /* recorder entry of the API call */
    CHECK(B->call[0].kind == (1u | 4u << 8 | 0u << 16));
    CHECK(B->call[0].a == 1 && B->call[0].b == 0);
    CHECK(B->call[0].tick == 5000000u);
    CHECK(B->call[0].q0 == CB && B->call[0].q1 == W1);

    g_now = 5000100;
    struct shs_frame f = pcm(X0, 4800, 1, 3, 4);
    CHECK(f.x[0] == pcm_addr() + 288000 - 4800);
    CHECK(f.x[1] == (HI | 4800) && f.x[2] == (HI | 1)); /* unchanged */
    CHECK(pcm_rest_kept(&f, 3, 4));
    CHECK(B->swaps == 1 && B->armed == 0 && B->skips == 0);
    CHECK(B->last_w1 == 4800 && B->last_w2 == 1);
    CHECK(B->t1 == 0);
    /* recorder entry of the PCM call: armed as before the call */
    CHECK(B->call[1].kind == (2u | 4u << 8 | 1u << 16));
    CHECK(B->call[1].a == 4800 && B->call[1].b == 1 && B->call[1].tick == 5000100u);
    CHECK(B->call[1].q0 == X0 && B->call[1].q1 == (3ull | 4ull << 32));

    g_now = 6000000;
    api(2, 0, CB, W1);
    CHECK(B->armed == 2 && B->api_hits == 2);
    g_now = 6000500;
    f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[0] == pcm_addr() && f.x[1] == 9600 && f.x[2] == 1);
    CHECK(pcm_rest_kept(&f, 0, 0));
    CHECK(B->t1 == 6000500 && B->swaps == 2 && B->armed == 0);
    CHECK(g_stops == 0);
    CHECK(B->calls == 4);
}

static void t04_w1_oneshot(void)
{
    setup(4, 9600, 288000);
    api(0, 0, CB, W1);
    CHECK(B->armed == 3 && B->api_hits == 1);
    CHECK(g_stops == 0);
    CHECK((B->call[0].kind & SHS_REC_STOPPED) == 0);
    g_now = 1234567;
    struct shs_frame f = pcm(X0, 9600, 1, 0, 0);
    CHECK(f.x[0] == pcm_addr() && f.x[1] == 9600 && f.x[2] == 1);
    CHECK(B->t1 == 1234567 && B->swaps == 1 && B->armed == 0);
}

static void t05_burst(void)
{
    setup(4, 9600, 288000);
    api(0, 0, CB, W1);
    g_now = 100000000;
    pcm(X0, 9600, 1, 0, 0);
    uint64_t start = B->t1;
    CHECK(start == 100000000);

    /* 1 s clip, next frame 50 ms later: still playing -> stop once */
    B->bytes = 192000;
    g_now = start + MS(50);
    api(0, 0, CB, W1);
    CHECK(g_stops == 1);
    CHECK(B->armed == 3 && B->api_hits == 2);
    CHECK(B->call[2].kind == (1u | 4u << 8 | 0u << 16 | SHS_REC_STOPPED));
    struct shs_frame f = pcm(X0, 9600, 1, 0, 0);
    CHECK(f.x[0] == pcm_addr() && f.x[1] == 192000 && f.x[2] == 1);
    CHECK(B->t1 == start + MS(50) && B->swaps == 2);

    /* 2 s after the last start: finished -> no stop */
    g_now = B->t1 + MS(2000);
    api(0, 0, CB, W1);
    CHECK(g_stops == 1);
    CHECK((B->call[4].kind & SHS_REC_STOPPED) == 0);
    CHECK(B->armed == 3);

    /* exactly at the end of the clip counts as finished; one tick before not */
    setup(4, 192000, 288000);
    B->t1 = 1000;
    g_now = 1000 + FREQ;        /* (FREQ * 192000) / FREQ = 192000 >= bytes */
    api(0, 0, CB, W1);
    CHECK(g_stops == 0);
    g_now = 1000 + FREQ - 1;
    api(0, 0, CB, W1);
    CHECK(g_stops == 1);
    /* W1 with w0 1 or 2 never stops */
    api(1, 0, CB, W1);
    api(2, 0, CB, W1);
    CHECK(g_stops == 1);
}

static void t06_w2(void)
{
    setup(4, 9600, 288000);
    api(0, 0, CB, W2);
    CHECK(B->armed == 3 && B->api_hits == 1);
    struct shs_frame f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[0] == pcm_addr() && f.x[1] == 9600 && f.x[2] == 1);
    CHECK(B->swaps == 1 && B->armed == 0);

    api(0, 1, CB, W2);
    CHECK(B->armed == 0 && B->api_hits == 1 && B->calls == 3);
    api(0, 2, CB, W2);
    api(0, 0x80000000u, CB, W2);
    CHECK(B->armed == 0 && B->api_hits == 1 && B->calls == 5);
    f = pcm(X0, 4800, 1, 0, 0);
    CHECK(pcm_untouched(&f, X0, 4800, 1, 0, 0));
    CHECK(B->swaps == 1 && B->calls == 6);
    /* W2 never stops even with a clip playing */
    B->bytes = 192000;
    B->t1 = g_now;
    api(0, 0, CB, W2);
    CHECK(g_stops == 0);
}

static void t07_w3(void)
{
    setup(4, 9600, 288000);
    api(0, 0, CB, W3);
    CHECK(B->armed == 3 && B->api_hits == 1);
    struct shs_frame f = pcm(X0, 9600, 1, 0x55, 1);
    CHECK(f.x[0] == pcm_addr() && f.x[1] == 9600 && f.x[2] == 1);
    CHECK(pcm_rest_kept(&f, 0x55, 1));
    CHECK(B->call[1].q1 == (0x55ull | 1ull << 32));
    CHECK(B->swaps == 1);
    /* W3 never stops */
    B->bytes = 192000;
    api(0, 0, CB, W3);
    CHECK(g_stops == 0);
}

static void t08_not_engine(void)
{
    setup(4, 9600, 288000);
    api(1, 0, CB + 4, W1);
    api(0, 0, 0, W1);
    api(0, 0, CB, 0x40e40400);
    api(1, 0, CB, 0x40e405a8);
    CHECK(B->calls == 4 && B->armed == 0 && B->api_hits == 0);
    CHECK(B->call[0].q0 == CB + 4 && B->call[2].q1 == 0x40e40400);
    struct shs_frame f = pcm(X0, 4800, 1, 0, 0);
    CHECK(pcm_untouched(&f, X0, 4800, 1, 0, 0));
    CHECK(B->swaps == 0 && g_stops == 0);
}

static void t09_long_clip(void)
{
    setup(4, 288000, 576000);
    api(0, 0, CB, W3);
    struct shs_frame f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[0] == pcm_addr() && f.x[2] == 2 && f.x[1] == 144000);
    /* boundary: bytes/4 == 0xffff -> 1 chunk; 0x10000 -> 2 chunks */
    setup(4, 0xffff * 4, 576000);
    api(0, 0, CB, W3);
    f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[2] == 1 && f.x[1] == 0xffff * 4);
    setup(4, 0x10000 * 4, 576000);
    api(0, 0, CB, W3);
    f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[2] == 2 && f.x[1] == 0x10000 * 2);
}

static void t10_skips(void)
{
    setup(4, 0, 288000);
    api(0, 0, CB, W3);
    g_now = 777;
    struct shs_frame f = pcm(X0, 4800, 1, 0, 0);
    CHECK(pcm_untouched(&f, X0, 4800, 1, 0, 0));
    CHECK(B->skips == 1 && B->swaps == 0 && B->armed == 0 && B->t1 == 777);

    setup(4, 288000 - 4800 + 4, 288000);
    api(1, 0, CB, W1);
    f = pcm(X0, 4800, 1, 0, 0);
    CHECK(pcm_untouched(&f, X0, 4800, 1, 0, 0));
    CHECK(B->skips == 1 && B->swaps == 0 && B->armed == 0);
    /* exactly fitting is allowed */
    setup(4, 288000 - 4800, 288000);
    api(1, 0, CB, W1);
    f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[0] == pcm_addr() + 288000 - 4800 && B->swaps == 1 && B->skips == 0);
    /* stock is 64-bit: huge w1*w2 does not wrap into a fit */
    setup(4, 9600, 288000);
    api(1, 0, CB, W1);
    f = pcm(X0, 0x80000000u, 2, 0, 0);
    CHECK(B->skips == 1 && B->swaps == 0 && f.x[0] == X0);
}

static void t11_pcm_window(void)
{
    uint64_t base = (uint64_t)(uintptr_t)g_mem;
    uint64_t bad[] = { base + 0x83c, base + 0x880, 0, base };
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        setup(4, 9600, 288000);
        B->pcm = bad[i];
        api(2, 0, CB, W1);
        struct shs_frame f = pcm(X0, 4800, 1, 0, 0);
        CHECK(pcm_untouched(&f, X0, 4800, 1, 0, 0));
        CHECK(B->armed == 0 && B->swaps == 0 && B->skips == 0 && B->t1 == 0);
        CHECK(B->last_w1 == 4800 && B->last_w2 == 1);
    }
    /* edges of the window are accepted */
    setup(4, 9600, 288000);
    B->pcm = base + 0x87c;
    api(2, 0, CB, W1);
    struct shs_frame f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[0] == base + 0x87c && B->swaps == 1);
    /* mode switched off between arming and the PCM call: cleared, no swap */
    setup(4, 9600, 288000);
    api(2, 0, CB, W1);
    B->mode = 0;
    f = pcm(X0, 4800, 1, 0, 0);
    CHECK(pcm_untouched(&f, X0, 4800, 1, 0, 0) && B->armed == 0 && B->swaps == 0);
}

static void t12_wrap(void)
{
    setup(0, 9600, 288000);
    for (uint32_t i = 0; i < 64; i++)
        api(i, 0, CB, W1);
    CHECK(B->calls == 64 && B->call[0].a == 0 && B->call[63].a == 63);
    pcm(X0, 1234, 5, 0, 0);
    CHECK(B->calls == 65);
    CHECK(B->call[0].kind == 2u && B->call[0].a == 1234 && B->call[0].b == 5);
    CHECK(B->call[1].a == 1);
    for (uint32_t i = 0; i < 70; i++)
        api(1000 + i, 0, CB, W1);
    CHECK(B->calls == 135 && B->call[135 % 64 - 1].a == 1069);
    /* calls wraps at 2^32 without leaving the table */
    B->calls = 0xffffffffu;
    api(42, 0, CB, W1);
    CHECK(B->calls == 0 && B->call[63].a == 42);
}

static void t13_freq0(void)
{
    setup(4, 192000, 288000);
    B->t1 = g_now;
    g_now += MS(10);
    g_freq = 0;
    api(0, 0, CB, W1);
    CHECK(g_stops == 0 && B->armed == 3 && B->api_hits == 1);
    CHECK((B->call[0].kind & SHS_REC_STOPPED) == 0);
}

static void t14_no_overflow(void)
{
    /* elapsed 2^40 ticks with large bps/bytes: must be judged finished */
    setup(4, 0xfffffffcu, 288000);
    B->bps = 0xffffffffu;
    B->t1 = 1;
    g_now = 1 + (1ull << 40);
    api(0, 0, CB, W1);
    CHECK(g_stops == 0);
    /* elapsed 2^40 with nominal rate, clip longer than that: still playing */
    setup(4, 0xfffffffcu, 288000);
    B->bps = 1;
    g_freq = 0xffffffffu;
    B->t1 = 1;
    g_now = 1 + (1ull << 40);
    api(0, 0, CB, W1);
    CHECK(g_stops == 1);
    /* counter before t1 (would be a negative elapsed): wraps huge -> finished */
    setup(4, 9600, 288000);
    B->t1 = g_now + 100;
    api(0, 0, CB, W1);
    CHECK(g_stops == 0);
}

/* ---------------- SPEC_MODES.md section C ---------------- */
static void c01_m1_sound1(void)
{
    setup(1, 9600, 288000);
    api(1, 0, CB, W1);
    CHECK(B->armed == 1 && B->api_hits == 1);
    CHECK(B->call[0].kind == (1u | 1u << 8));
    struct shs_frame f = pcm(X0, 4800, 1, 3, 4);
    CHECK(f.x[0] == pcm_addr());
    CHECK(f.x[1] == (HI | 4800) && f.x[2] == (HI | 1)); /* unchanged */
    CHECK(pcm_rest_kept(&f, 3, 4));
    CHECK(B->swaps == 1 && B->armed == 0 && B->skips == 0 && B->t1 == 0);
    CHECK(B->last_w1 == 4800 && B->last_w2 == 1);
    CHECK(B->call[1].kind == (2u | 1u << 8 | 1u << 16));
}

static void c02_m1_sound2(void)
{
    setup(1, 9600, 288000);
    api(2, 0, CB, W1);
    CHECK(B->armed == 2 && B->api_hits == 1);
    struct shs_frame f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[0] == pcm_addr() + 4800);
    CHECK(f.x[1] == (HI | 4800) && f.x[2] == (HI | 1));
    CHECK(pcm_rest_kept(&f, 0, 0));
    CHECK(B->swaps == 1 && B->armed == 0 && B->t1 == 0 && g_stops == 0);
    /* sound 1 then sound 2 of a two-piece shot: pieces one for one */
    setup(1, 9600, 288000);
    api(1, 0, CB, W1);
    f = pcm(X0, 2400, 2, 0, 0);
    CHECK(f.x[0] == pcm_addr() && f.x[1] == (HI | 2400) && f.x[2] == (HI | 2));
    api(2, 0, CB, W1);
    f = pcm(X0, 2400, 2, 0, 0);
    CHECK(f.x[0] == pcm_addr() + 4800 && B->swaps == 2);
}

static void c03_m1_no_room(void)
{
    setup(1, 9600, 9600);
    api(2, 0, CB, W1);
    struct shs_frame f = pcm(X0, 4800, 2, 0, 0);  /* 9600 + 9600 > 9600 */
    CHECK(pcm_untouched(&f, X0, 4800, 2, 0, 0));
    CHECK(B->skips == 1 && B->swaps == 0 && B->armed == 0);
    CHECK(B->last_w1 == 4800 && B->last_w2 == 2);
    /* exactly fitting is allowed: 4800 + 4800 = cap */
    setup(1, 9600, 9600);
    api(2, 0, CB, W1);
    f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[0] == pcm_addr() + 4800 && B->swaps == 1 && B->skips == 0);
    /* phase 1 with stock > cap */
    setup(1, 9600, 9600);
    api(1, 0, CB, W1);
    f = pcm(X0, 9604, 1, 0, 0);
    CHECK(pcm_untouched(&f, X0, 9604, 1, 0, 0) && B->skips == 1);
    /* stock near 2^64: 2 * stock must not wrap into a fit */
    setup(1, 9600, 288000);
    api(2, 0, CB, W1);
    f = pcm(X0, 0xffffffffu, 0xffffffffu, 0, 0);
    CHECK(f.x[0] == X0 && B->skips == 1 && B->swaps == 0);
    setup(1, 9600, 288000);
    api(2, 0, CB, W1);
    f = pcm(X0, 0x80000000u, 1, 0, 0);            /* 2 * 2^31 = 2^32 */
    CHECK(f.x[0] == X0 && B->skips == 1);
    /* stock = 2^63 + 127056: 2 * stock mod 2^64 = 254112 would "fit" */
    setup(1, 9600, 288000);
    api(2, 0, CB, W1);
    f = pcm(X0, 0xb505224cu, 0xb504c41cu, 0, 0);
    CHECK(f.x[0] == X0 && B->skips == 1 && B->swaps == 0);
}

static void c04_m1_oneshot_no_stop(void)
{
    setup(1, 192000, 288000);
    B->t1 = g_now;
    g_now += MS(10);                 /* a 1 s clip started 10 ms ago */
    uint64_t t1 = B->t1;
    api(0, 0, CB, W1);
    CHECK(B->armed == 3 && B->api_hits == 1);
    CHECK(g_stops == 0 && (B->call[0].kind & SHS_REC_STOPPED) == 0);
    struct shs_frame f = pcm(X0, 9600, 1, 0, 0);
    CHECK(f.x[0] == pcm_addr());                         /* phase 1 */
    CHECK(f.x[1] == (HI | 9600) && f.x[2] == (HI | 1));
    CHECK(B->swaps == 1 && B->t1 == t1);
}

static void c05_m1_w3(void)
{
    setup(1, 9600, 288000);
    api(0, 0, CB, W3);
    CHECK(B->armed == 3 && B->api_hits == 1);
    struct shs_frame f = pcm(X0, 9600, 1, 0x55, 1);
    CHECK(f.x[0] == pcm_addr());
    CHECK(f.x[1] == (HI | 9600) && f.x[2] == (HI | 1));  /* w1 9600, w2 1 */
    CHECK(pcm_rest_kept(&f, 0x55, 1));
    CHECK(B->swaps == 1 && B->armed == 0);
    /* W2 with w1 = 0 also gives phase 1 in mode 1; w1 = 1 does not arm */
    api(0, 0, CB, W2);
    CHECK(B->armed == 3);
    f = pcm(X0, 9600, 1, 0, 0);
    CHECK(f.x[0] == pcm_addr() && B->swaps == 2);
    api(0, 1, CB, W2);
    CHECK(B->armed == 0 && B->api_hits == 2);
    /* wrong callback / unknown caller do not arm in mode 1 either */
    api(1, 0, CB + 4, W1);
    api(1, 0, CB, 0x40e40400);
    CHECK(B->armed == 0 && B->api_hits == 2);
}

static void c06_m3_sound1(void)
{
    setup(3, 115200, 288000);
    api(1, 0, CB, W1);
    CHECK(B->armed == 1 && B->api_hits == 1);
    g_now = 5000000;
    struct shs_frame f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[0] == pcm_addr() && f.x[1] == 115200 && f.x[2] == 1);
    CHECK(pcm_rest_kept(&f, 0, 0));
    CHECK(B->t1 == 5000000 && B->swaps == 1 && B->armed == 0);
    /* bytes 0: phase 1 counts a skip (and sets t1) */
    setup(3, 0, 288000);
    api(1, 0, CB, W1);
    g_now = 777;
    f = pcm(X0, 4800, 1, 0, 0);
    CHECK(pcm_untouched(&f, X0, 4800, 1, 0, 0));
    CHECK(B->skips == 1 && B->swaps == 0 && B->t1 == 777);
    /* long clip from the first piece: two chunks */
    setup(3, 288000, 288000);
    api(0, 0, CB, W3);
    f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[0] == pcm_addr() && f.x[1] == 144000 && f.x[2] == 2);
}

static void c07_m3_rest(void)
{
    setup(3, 115200, 288000);
    api(1, 0, CB, W1);
    g_now = 5000000;
    pcm(X0, 4800, 1, 0, 0);
    CHECK(B->t1 == 5000000);
    api(2, 0, CB, W1);
    CHECK(B->armed == 2 && g_stops == 0);
    g_now = 5000000 + MS(50) + MS(1) / 2;   /* +50.5 ms */
    struct shs_frame f = pcm(X0, 4800, 1, 3, 4);
    CHECK(f.x[0] == pcm_addr() + 9696);
    CHECK(f.x[1] == 105504 && f.x[2] == 1);
    CHECK(pcm_rest_kept(&f, 3, 4));
    CHECK(B->t1 == 5000000 && B->swaps == 2 && B->armed == 0 && B->skips == 0);
    CHECK(B->last_w1 == 4800 && B->last_w2 == 1);
    /* played is rounded down to 4: raw 9698 -> 9696 */
    setup(3, 115200, 288000);
    B->t1 = 1000;
    g_now = 1000 + 9698ull * 125;           /* 125 ticks per byte */
    api(2, 0, CB, W1);
    f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[0] == pcm_addr() + 9696 && f.x[1] == 105504);
    /* at t1 exactly: the whole clip from the start */
    setup(3, 115200, 288000);
    B->t1 = g_now;
    api(2, 0, CB, W1);
    f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[0] == pcm_addr() && f.x[1] == 115200 && f.x[2] == 1);
}

static void c08_m3_rest_two_chunks(void)
{
    setup(3, 288000, 288000);
    B->t1 = g_now;
    g_now += MS(10);                        /* played 1920 */
    api(2, 0, CB, W1);
    struct shs_frame f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[0] == pcm_addr() + 1920);
    CHECK(f.x[2] == 2 && f.x[1] == (288000 - 1920) / 2);
    CHECK(B->swaps == 1);
    /* chunk boundary: rest 262136 (/4 = 0xfffe) one chunk, 262144 two */
    setup(3, 288000, 288000);
    B->t1 = 1000;
    g_now = 1000 + (288000ull - 262136) * 125;
    api(2, 0, CB, W1);
    f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[2] == 1 && f.x[1] == 262136 && f.x[0] == pcm_addr() + 288000 - 262136);
    setup(3, 288000, 288000);
    B->t1 = 1000;
    g_now = 1000 + (288000ull - 262144) * 125;
    api(2, 0, CB, W1);
    f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[2] == 2 && f.x[1] == 131072);
}

static void c09_m3_ended(void)
{
    setup(3, 9600, 288000);                 /* 50 ms clip */
    B->t1 = g_now;
    uint64_t t1 = B->t1;
    g_now += MS(100);
    api(2, 0, CB, W1);
    struct shs_frame f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[0] == pcm_addr() + 288000 - 4800);
    CHECK(f.x[1] == (HI | 4800) && f.x[2] == (HI | 1));
    CHECK(B->swaps == 1 && B->skips == 0 && B->t1 == t1);
    /* exactly at the end: ended */
    setup(3, 9600, 288000);
    B->t1 = 1000;
    g_now = 1000 + MS(50);
    api(2, 0, CB, W1);
    f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[0] == pcm_addr() + 288000 - 4800 && B->swaps == 1);
    /* no room for the tail: pass through, skips + 1 */
    setup(3, 288000, 288000);
    B->t1 = g_now;
    g_now += MS(2000);
    api(2, 0, CB, W1);
    f = pcm(X0, 4800, 1, 0, 0);
    CHECK(pcm_untouched(&f, X0, 4800, 1, 0, 0));
    CHECK(B->skips == 1 && B->swaps == 0 && B->armed == 0);
}

static void c10_m3_freq0(void)
{
    setup(3, 192000, 288000);
    B->t1 = g_now;
    g_now += MS(10);
    g_freq = 0;
    api(2, 0, CB, W1);
    struct shs_frame f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[0] == pcm_addr() + 288000 - 4800);
    CHECK(f.x[1] == (HI | 4800) && f.x[2] == (HI | 1));
    CHECK(B->swaps == 1 && B->skips == 0);
    /* and no stop call with freq 0 in mode 3 */
    api(0, 0, CB, W1);
    CHECK(g_stops == 0 && B->armed == 3);
}

static void c11_m3_short_rest(void)
{
    setup(3, 9600, 288000);
    B->t1 = 1000;
    g_now = 1000 + 9596ull * 125;           /* played 9596: 4 bytes left */
    api(2, 0, CB, W1);
    struct shs_frame f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[0] == pcm_addr() + 288000 - 4800);
    CHECK(f.x[1] == (HI | 4800) && f.x[2] == (HI | 1));
    CHECK(B->swaps == 1);
    /* 8 bytes left: played 9592, rest 8 */
    setup(3, 9600, 288000);
    B->t1 = 1000;
    g_now = 1000 + 9592ull * 125;
    api(2, 0, CB, W1);
    f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[0] == pcm_addr() + 9592 && f.x[1] == 8 && f.x[2] == 1);
    /* 12 bytes left: rest rounded down to 8 */
    setup(3, 9600, 288000);
    B->t1 = 1000;
    g_now = 1000 + 9588ull * 125;
    api(2, 0, CB, W1);
    f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[0] == pcm_addr() + 9588 && f.x[1] == 8 && f.x[2] == 1);
}

static void c12_m3_stop(void)
{
    setup(3, 192000, 288000);
    api(0, 0, CB, W1);                      /* t1 = 0: no stop */
    CHECK(g_stops == 0 && B->armed == 3);
    g_now = 100000000;
    struct shs_frame f = pcm(X0, 9600, 1, 0, 0);
    CHECK(f.x[0] == pcm_addr() && f.x[1] == 192000 && f.x[2] == 1); /* phase 1 */
    CHECK(B->t1 == 100000000);
    g_now += MS(50);
    api(0, 0, CB, W1);
    CHECK(g_stops == 1);
    CHECK(B->call[2].kind == (1u | 3u << 8 | SHS_REC_STOPPED));
    CHECK(B->armed == 3 && B->api_hits == 2);
    f = pcm(X0, 9600, 1, 0, 0);
    CHECK(f.x[0] == pcm_addr() && f.x[1] == 192000 && B->t1 == g_now);
    /* ended: no stop */
    g_now += MS(1000);
    api(0, 0, CB, W1);
    CHECK(g_stops == 1 && (B->call[4].kind & SHS_REC_STOPPED) == 0);
    /* W1 sound 1/2, W2, W3 never stop in mode 3 */
    B->t1 = g_now;
    api(1, 0, CB, W1);
    api(2, 0, CB, W1);
    api(0, 0, CB, W2);
    api(0, 0, CB, W3);
    CHECK(g_stops == 1);
}

static void c13_modes_off(void)
{
    static const uint32_t off[] = { 2, 5, 6, 0x104, 0xffffffffu };
    for (unsigned i = 0; i < sizeof off / sizeof off[0]; i++) {
        setup(off[i], 192000, 288000);
        B->t1 = g_now;                      /* "playing" */
        g_now += MS(10);
        api(1, 0, CB, W1);
        api(2, 0, CB, W1);
        api(0, 0, CB, W1);
        api(0, 0, CB, W2);
        api(0, 0, CB, W3);
        CHECK(B->armed == 0 && B->api_hits == 0 && g_stops == 0);
        CHECK(B->calls == 5 && B->call[0].kind == (1u | off[i] << 8));
        struct shs_frame f = pcm(X0, 4800, 1, 0, 0);
        CHECK(pcm_untouched(&f, X0, 4800, 1, 0, 0));
        /* armed left over from an earlier mode: cleared, nothing swapped */
        for (uint32_t a = 1; a <= 3; a++) {
            B->armed = a;
            f = pcm(X0, 4800, 1, 0, 0);
            CHECK(pcm_untouched(&f, X0, 4800, 1, 0, 0) && B->armed == 0);
        }
        CHECK(B->swaps == 0 && B->skips == 0 && B->calls == 9);
    }
}

static void c14_cave_base(void)
{
    g_cave_asked = 0;
    g_cave_wrong = 0;
    setup(4, 9600, 288000);
    api(1, 0, CB, W1);
    CHECK(g_cave_asked == SHS_TEST_EXPECT_BASE);
    g_cave_asked = 0;
    pcm(X0, 4800, 1, 0, 0);
    CHECK(g_cave_asked == SHS_TEST_EXPECT_BASE);
    CHECK(g_cave_wrong == 0);
    CHECK(SHS_CAVE_BASE == SHS_TEST_EXPECT_BASE);
}

/* ---------------- extra mode tests ---------------- */
static void x01_phase_by_mode(void)
{
    /* armed 3 -> phase 2 in mode 4, phase 1 in modes 1 and 3 */
    for (uint32_t m = 1; m <= 4; m++) {
        if (m == 2)
            continue;
        setup(m, 9600, 288000);
        api(0, 0, CB, W3);
        g_now = 4242;
        struct shs_frame f = pcm(X0, 4800, 1, 0, 0);
        if (m == 1)
            CHECK(f.x[0] == pcm_addr() && f.x[1] == (HI | 4800) && B->t1 == 0);
        else
            CHECK(f.x[0] == pcm_addr() && f.x[1] == 9600 && f.x[2] == 1 && B->t1 == 4242);
    }
    /* armed values the API handler never writes: cleared, passed through */
    for (uint32_t m = 1; m <= 4; m++) {
        setup(m, 9600, 288000);
        B->armed = 4;
        struct shs_frame f = pcm(X0, 4800, 1, 0, 0);
        CHECK(pcm_untouched(&f, X0, 4800, 1, 0, 0) && B->armed == 0 && B->swaps == 0);
    }
    /* pcm field outside the window in modes 1 and 3: cleared, no swap */
    setup(1, 9600, 288000);
    B->pcm = (uint64_t)(uintptr_t)g_mem + 0x880;
    api(1, 0, CB, W1);
    struct shs_frame f = pcm(X0, 4800, 1, 0, 0);
    CHECK(pcm_untouched(&f, X0, 4800, 1, 0, 0) && B->armed == 0 && B->swaps == 0);
    setup(3, 9600, 288000);
    B->pcm = (uint64_t)(uintptr_t)g_mem + 0x83c;
    api(1, 0, CB, W1);
    f = pcm(X0, 4800, 1, 0, 0);
    CHECK(pcm_untouched(&f, X0, 4800, 1, 0, 0) && B->t1 == 0 && B->swaps == 0);
}

static void x02_m3_no_overflow(void)
{
    /* 2^40 ticks at 400000 B/s, 1 MHz: ended long ago */
    setup(3, 0xfffffff8u, 0xffffffffu);
    B->bps = 400000;
    g_freq = 1000000;
    B->t1 = 1;
    g_now = 1 + (1ull << 40);
    api(2, 0, CB, W1);
    struct shs_frame f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[0] == X0 && B->skips == 1 && B->swaps == 0);   /* tail has no room */
    /* el * bps = 2^64 + 2^40: a 64-bit product would wrap to 2^40 and look
     * like 45812 bytes played; the clip has ended */
    setup(3, 0xfffffff8u, 0xffffffffu);
    B->bps = (1u << 24) + 1u;
    B->t1 = 1;
    g_now = 1 + (1ull << 40);
    api(2, 0, CB, W1);
    f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[0] == X0 && B->skips == 1 && B->swaps == 0);
    /* elapsed 2^40, slow rate, huge clip: still playing, exact played */
    setup(3, 0xfffffff8u, 0xffffffffu);
    B->bps = 1;
    g_freq = 0xffffffffu;
    B->t1 = 1;
    g_now = 1 + (1ull << 40);               /* 2^40 / (2^32 - 1) = 256.x */
    api(2, 0, CB, W1);
    f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[0] == pcm_addr() + 256);
    CHECK(f.x[2] == 2 && f.x[1] == (0xfffffff8u - 256u) / 2u);
    /* 400000 B/s at 1 MHz, a clip of almost 2^32 bytes 8 bytes before
     * its end: played = 0xfffffff0, rest 8 */
    setup(3, 0xfffffff8u, 0xffffffffu);
    B->bps = 400000;
    g_freq = 1000000;
    B->t1 = 1;
    g_now = 1 + 10737418200ull;             /* played = 4294967280 */
    api(2, 0, CB, W1);
    f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[0] == pcm_addr() + 4294967280ull && f.x[1] == 8 && f.x[2] == 1);
    /* counter before t1: elapsed wraps huge -> ended -> tail */
    setup(3, 9600, 288000);
    B->t1 = g_now + 100;
    api(2, 0, CB, W1);
    f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[0] == pcm_addr() + 288000 - 4800);
    /* t1 = 0 (no clip started yet): the formula with now - 0 */
    setup(3, 9600, 288000);
    g_now = 1000000;                        /* 8000 bytes "played" */
    api(2, 0, CB, W1);
    f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[0] == pcm_addr() + 8000 && f.x[1] == 1600 && B->t1 == 0);
    setup(3, 9600, 288000);
    g_now = 1000000000;                     /* ended */
    api(2, 0, CB, W1);
    f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[0] == pcm_addr() + 288000 - 4800 && B->t1 == 0);
}

static void x03_mode4_unchanged(void)
{
    /* mode 4 still stops while playing in W1 one-call shots; mode 1 never */
    setup(4, 192000, 288000);
    B->t1 = g_now;
    g_now += MS(50);
    api(0, 0, CB, W1);
    CHECK(g_stops == 1);
    setup(1, 192000, 288000);
    B->t1 = g_now;
    g_now += MS(50);
    api(0, 0, CB, W1);
    CHECK(g_stops == 0);
    /* mode 4 phase 2 does not play "the rest": always the whole clip */
    setup(4, 115200, 288000);
    B->t1 = g_now;
    g_now += MS(50);
    api(2, 0, CB, W1);
    struct shs_frame f = pcm(X0, 4800, 1, 0, 0);
    CHECK(f.x[0] == pcm_addr() && f.x[1] == 115200 && B->t1 == g_now);
}

int main(void)
{
    printf("SHS_CAVE_BASE = 0x%llx\n", (unsigned long long)SHS_CAVE_BASE);
    run("1  untrusted header/block/magic: no change, no record", t01_untrusted);
    run("2  mode 0: recorded only, args unchanged", t02_mode0);
    run("3  W1 pair: phase 1 silence tail, phase 2 clip", t03_w1_pair);
    run("4  W1 one-call shot: arms 3, no stop with t1=0", t04_w1_oneshot);
    run("5  burst: stop while playing, none after it ended", t05_burst);
    run("6  W2: w1=0 arms 3, w1=1 does not", t06_w2);
    run("7  W3: arms 3, clip, w3/w4 kept", t07_w3);
    run("8  wrong callback / unknown caller: recorded, not armed", t08_not_engine);
    run("9  long clip: two chunks", t09_long_clip);
    run("10 skips: bytes 0 (phase 2), tail too short (phase 1)", t10_skips);
    run("11 pcm field outside window: cleared, no swap", t11_pcm_window);
    run("12 recorder wraps after 64 entries", t12_wrap);
    run("13 freq 0: no stop call", t13_freq0);
    run("14 extra: stop check exact for elapsed >= 2^40", t14_no_overflow);
    run("C1  mode 1, W1 sound 1: x0 = pcm, w1/w2 kept", c01_m1_sound1);
    run("C2  mode 1, W1 sound 2: x0 = pcm + stock", c02_m1_sound2);
    run("C3  mode 1, phase 2 past cap: skip; 64-bit stock", c03_m1_no_room);
    run("C4  mode 1, one-call shot: phase 1, no stop", c04_m1_oneshot_no_stop);
    run("C5  mode 1, W3 (and W2): phase 1", c05_m1_w3);
    run("C6  mode 3, W1 sound 1: whole clip, t1 set", c06_m3_sound1);
    run("C7  mode 3, phase 2 at +50.5 ms: rest of the clip", c07_m3_rest);
    run("C8  mode 3, phase 2 long rest: two chunks", c08_m3_rest_two_chunks);
    run("C9  mode 3, phase 2 after the end: tail / skip", c09_m3_ended);
    run("C10 mode 3, phase 2 with freq 0: tail", c10_m3_freq0);
    run("C11 mode 3, phase 2 with < 8 bytes left: tail", c11_m3_short_rest);
    run("C12 mode 3, W1 sound 0 while playing: stop once", c12_m3_stop);
    run("C13 modes 2, 5, ...: off", c13_modes_off);
    run("C14 header read at SHS_CAVE_BASE", c14_cave_base);
    run("X1  extra: phase by mode, odd armed, window in modes 1/3", x01_phase_by_mode);
    run("X2  extra: mode 3 played exact for elapsed >= 2^40", x02_m3_no_overflow);
    run("X3  extra: mode 4 stop / whole clip unchanged", x03_mode4_unchanged);
    printf("%d tests, %d failed\n", g_tests, g_fail_total);
    return g_fail_total ? 1 : 0;
}
