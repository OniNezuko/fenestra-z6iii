/* Host-side tests for shs_handler.c (spec section 7).
 * Build: clang -std=c11 -DSHS_HOST_TEST test_host.c shs_handler.c -o test_host.exe */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "shs.h"

/* ---------------- test doubles ---------------- */
static struct shs_cave_hdr g_hdr;
static uint64_t g_now;
static uint64_t g_freq;
static int g_stops;

const volatile struct shs_cave_hdr *shs_test_cave(void) { return &g_hdr; }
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

int main(void)
{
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
    printf("%d tests, %d failed\n", g_tests, g_fail_total);
    return g_fail_total ? 1 : 0;
}
