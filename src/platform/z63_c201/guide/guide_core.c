/* "Handheld guide" for the Nikon Z6III, firmware C2.01. GPL-3.0-or-later.
 *
 * Turns the guide (cave/gcave.c) on and off, shows what it has seen, and saves its last burst.
 * Part of the Fenestra native module guide.wlm (main.c gives the rows); the code below is that of the
 * camera-tested NLoader program (build 26), with its menu replaced by guide_* entry points at the end.
 * Code words are written with the Port's z63.code.patch: the hooked firmware words are recorded and put
 * back by the Port when the module stops; the cave and state pages are kept cave pages.
 *
 * ON:  checks that the firmware code it hooks is the C2.01 code and untouched, that the memory it wants
 *      is unused (never loaded by the firmware) and that the writable address of the state page is the
 *      same memory, then writes the handlers, the state and three branches. Everything is in RAM;
 *      nothing is written to flash. It stays on across the power switch and goes away when the
 *      battery is taken out.
 * OFF: takes the three branches out and marks the state off. The handlers' bytes stay in the unused
 *      memory, where nothing reaches them.
 */
#include "host.h"
#include "gstate.h"
#include "fw_guide.h"
#include "gcave_blob.h"

void *memset(void *d, int c, unsigned long n);              /* from the Fenestra SDK runtime */
void *memcpy(void *d, const void *s, unsigned long n);

static uint32_t rd32(uint64_t a) { return *(volatile const uint32_t *)(uintptr_t)a; }
static uint64_t ticks(void) { uint64_t v; __asm__ volatile("mrs %0, cntvct_el0" : "=r"(v)); return v; }
static uint64_t tick_hz(void) { uint64_t v; __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(v)); return v; }
static char *put(char *o, const char *s) { while (*s) *o++ = *s++; return o; }
static char *num(char *o, uint32_t u)
{
    char t[12]; int k = 0;
    do { t[k++] = (char)('0' + u % 10); u /= 10; } while (u);
    while (k) *o++ = t[--k];
    return o;
}
static char *snum(char *o, int32_t v) { if (v < 0) { *o++ = '-'; return num(o, (uint32_t)-v); } return num(o, (uint32_t)v); }
/* The last message for the status row (the NLoader program showed it as a page). */
static char g_msg[96];
static __attribute__((noinline)) void page(const struct host *a, const char *l0, const char *l1)
{
    (void)a;
    char *o = g_msg, *end = g_msg + sizeof g_msg - 1;
    for (const char *s = l0; *s && o < end; ) *o++ = *s++;
    if (l1 && *l1) { for (const char *s = " - "; *s && o < end; ) *o++ = *s++; for (const char *s = l1; *s && o < end; ) *o++ = *s++; }
    *o = 0;
}

static char g_log[1536]; static uint32_t g_len;
static void logline(const char *s) { for (; *s && g_len < sizeof g_log - 3; ++s) g_log[g_len++] = *s; g_log[g_len++] = '\r'; g_log[g_len++] = '\n'; }
static void flush(const struct host *a)
{
    int fd = a->open("GUIDE.LOG", HOST_WRITE);
    if (fd < 0) return;
    uint32_t done = 0;
    while (done < g_len) { int w = a->write(fd, g_log + done, g_len - done); if (w <= 0) break; done += (uint32_t)w; }
    a->close(fd);
}
static void logval(const char *what, int32_t v) { char b[64], *o = put(b, what); o = snum(o, v); *o = 0; logline(b); }

#define GCAVE_FLAG   (GCAVE + 0x08)
#define GCAVE_MAGIC  (GCAVE + 0x10)
#define RW ((volatile struct gstate *)(uintptr_t)GSTATE_RW)

static uint32_t b_to(uint64_t from, uint64_t to) { return 0x14000000u | (uint32_t)(((to - from) >> 2) & 0x3ffffffu); }
#define NSITES 11
static uint64_t site_at(int i) { return i == 0 ? GDE_SMP_AT : i == 1 ? GDE_ENQ_AT : i == 2 ? GDE_FLIP_AT : i == 3 ? GDE_FOFF_AT : i == 4 ? GDE_FON_AT : i == 5 ? GDE_SETA_AT : i == 6 ? GDE_STRT_AT : i == 7 ? GDE_MUTE_AT : i == 8 ? GDE_BLK_AT : i == 9 ? GDE_STOP_AT : GDE_BEGIN_AT; }
static uint64_t site_handler(int i) { return i == 0 ? GCAVE_SMP : i == 1 ? GCAVE_ENQ : i == 2 ? GCAVE_FLIP : i == 3 ? GCAVE_FOFF : i == 4 ? GCAVE_FON : i == 5 ? GCAVE_SETA : i == 6 ? GCAVE_STRT : i == 7 ? GCAVE_MUTE : i == 8 ? GCAVE_BLK : i == 9 ? GCAVE_STOP : GCAVE_BEGIN; }
static uint32_t site_words(int i) { return i == 0 ? GDE_SMP_WORDS : i == 1 ? GDE_ENQ_WORDS : i == 2 ? GDE_FLIP_WORDS : i == 3 ? GDE_FOFF_WORDS : i == 4 ? GDE_FON_WORDS : i == 5 ? GDE_SETA_WORDS : i == 6 ? GDE_STRT_WORDS : i == 7 ? GDE_MUTE_WORDS : i == 8 ? GDE_BLK_WORDS : i == 9 ? GDE_STOP_WORDS : GDE_BEGIN_WORDS; }
static uint32_t site_first(int i) { return i == 0 ? GDE_SMP_FIRST : i == 1 ? GDE_ENQ_FIRST : i == 2 ? GDE_FLIP_FIRST : i == 3 ? GDE_FOFF_FIRST : i == 4 ? GDE_FON_FIRST : i == 5 ? GDE_SETA_FIRST : i == 6 ? GDE_STRT_FIRST : i == 7 ? GDE_MUTE_FIRST : i == 8 ? GDE_BLK_FIRST : i == 9 ? GDE_STOP_FIRST : GDE_BEGIN_FIRST; }
static uint32_t site_word(int i, uint32_t n) { return gde_all_words[site_first(i) + n]; }
static int32_t cpatch(const struct host *a, uint64_t at, const uint8_t *p, uint32_t n)
{
    while (n) {
        uint32_t room = 64u - (uint32_t)(at & 63u), k = n < room ? n : room;
        int32_t r = a->patch_code((void *)(uintptr_t)at, p, k);
        if (r) return r;
        at += k; p += k; n -= k;
    }
    return 0;
}
static int32_t cpatch32(const struct host *a, uint64_t at, uint32_t v) { return a->patch_code((void *)(uintptr_t)at, &v, 4); }
/* never-written memory: all zero (QEMU) or the camera's power-on DRAM (0xFF with a few cleared bits); see z63extra_core.c */
static int line_unwritten(uint64_t at)
{
    uint32_t cleared = 0, nonzero = 0;
    for (uint32_t i = 0; i < 64; ++i) {
        uint8_t v = *(volatile const uint8_t *)(uintptr_t)(at + i);
        if (v) nonzero = 1;
        for (uint8_t m = (uint8_t)~v; m; m &= (uint8_t)(m - 1)) ++cleared;
    }
    return !nonzero || cleared <= 96;
}
static int mapped(uint64_t va, int write)
{
    uint64_t par;
    if (write) __asm__ volatile("at s1e1w, %1\n isb\n mrs %0, par_el1" : "=r"(par) : "r"(va));
    else __asm__ volatile("at s1e1r, %1\n isb\n mrs %0, par_el1" : "=r"(par) : "r"(va));
    return !(par & 1);
}
/* 1: the firmware code at the three sites is the C2.01 code, each site holding its own first
   instruction or our branch. 0: not this firmware. -1: a site holds something else (another tool). */
static int fw_ok(void)
{
    int other = 0;
    for (int i = 0; i < NSITES; ++i) {
        for (uint32_t k = 1; k < site_words(i); ++k) if (rd32(site_at(i) + 4 * k) != site_word(i, k)) return 0;
        uint32_t w = rd32(site_at(i));
        if (w != site_word(i, 0) && w != b_to(site_at(i), site_handler(i))) other = 1;
    }
    return other ? -1 : 1;
}
/* The flag byte of the sensor-shift packet, a constant in the firmware (mov w10, #0x20). The chip drops an
   exposure command that comes while a shift is held, unless bit 7 of that byte is set; it uses the bit for
   nothing else, and stock exposure commands do nothing in that state either way. */
#define PSF_SET 0x5280140au                                     /* mov w10, #0xa0 */
/* The second place: every shift command sets a word (0xa03d51540) that no exposure command clears, and while
   it is 1 the exposure packet goes out with all correction steps 0, whatever the command said. With the
   switch on the packet is filled as for any other exposure. Only this one instruction reads the word. */
#define PSL_SET 0x14000009u                                     /* b 0x40ea1978 */
static int ps_flag_known(void)
{
    for (uint32_t k = 0; k < 8; ++k) if (k != 1 && rd32(GDE_PSL_AT - 4 + 4 * k) != gde_psl_words[k]) return 0;
    if (rd32(GDE_PSL_AT) != gde_psl_words[1] && rd32(GDE_PSL_AT) != PSL_SET) return 0;
    for (uint32_t k = 1; k < 8; ++k) if (rd32(GDE_PSF_AT + 4 * k) != gde_psf_words[k]) return 0;
    uint32_t w = rd32(GDE_PSF_AT);
    return w == gde_psf_words[0] || w == PSF_SET;
}
static int32_t ps_flag(const struct host *a, int want)
{
    if (!ps_flag_known()) return -48;
    uint32_t w = want ? PSF_SET : gde_psf_words[0], l = want ? PSL_SET : gde_psl_words[1];
    int32_t r = 0;
    if (rd32(GDE_PSF_AT) != w) r = cpatch32(a, GDE_PSF_AT, w);
    if (rd32(GDE_PSL_AT) != l) { int32_t q = cpatch32(a, GDE_PSL_AT, l); if (!r) r = q; }
    if (r) return r;
    return rd32(GDE_PSF_AT) == w && rd32(GDE_PSL_AT) == l ? 0 : -49;
}
/* The firmware's queue entry for stabiliser commands (0x40e9f0e0) refuses, returning 0, every command 10-24
   and every one above 27 while task state is 4, i.e. while a service command (1-9: the guide's reads and
   writes) is in flight; the caller does not send it again. Camera 2026-12-17 (build 23): the first exposure
   command of every photo was missing (build 22, which sent nothing: two per photo), the chip stayed in its
   live-view mode through the exposure and the screen logic took the second for a new exposure. With the two
   compares at 0x40e9f134 and 0x40e9f194 set from 2 to 3, state 4 takes the path of states 2 and 3 (a camera
   command in flight): the command is queued with the same checks and goes after ours. While the guide is on. */
#define ACC_OLD 0x71000b5fu                                     /* cmp w26, #2 */
#define ACC_SET 0x71000f5fu                                     /* cmp w26, #3 */
#define ACC_A   (GDE_ACC_AT + 4u)
#define ACC_B   (GDE_ACC_AT + 100u)
static int acc_known(void)
{
    for (uint32_t k = 0; k < 26; ++k) {
        uint32_t w = rd32(GDE_ACC_AT + 4 * k);
        if (k == 1 || k == 25) { if (gde_acc_words[k] != ACC_OLD || (w != ACC_OLD && w != ACC_SET)) return 0; }
        else if (w != gde_acc_words[k]) return 0;
    }
    return 1;
}
static int acc_is_set(void) { return rd32(ACC_A) == ACC_SET || rd32(ACC_B) == ACC_SET; }
static int32_t acc_set(const struct host *a, int want)
{
    if (!acc_known()) return -52;
    uint32_t w = want ? ACC_SET : ACC_OLD; int32_t r = 0, q;
    /* on: the second compare first (alone it changes nothing: state 4 does not reach it); off: the first first */
    uint64_t p0 = want ? ACC_B : ACC_A, p1 = want ? ACC_A : ACC_B;
    if (rd32(p0) != w && (q = cpatch32(a, p0, w)) != 0) r = q;
    if (rd32(p1) != w && (q = cpatch32(a, p1, w)) != 0 && !r) r = q;
    if (r) return r;
    return rd32(ACC_A) == w && rd32(ACC_B) == w ? 0 : -53;
}
static int hooked(void) { for (int i = 0; i < NSITES; ++i) if (rd32(site_at(i)) != site_word(i, 0)) return 1; return 0; }
static int all_hooked(void) { for (int i = 0; i < NSITES; ++i) if (rd32(site_at(i)) != b_to(site_at(i), site_handler(i))) return 0; return 1; }
static int blob_ours(void)
{
    for (uint32_t i = 0; i < GCAVE_BLOB_LEN; ++i)
        if (*(volatile const uint8_t *)(uintptr_t)(GCAVE_BLOB_AT + i) != gcave_blob[i]) return 0;
    return 1;
}
/* the state page, when both of its addresses are mapped and it is ours */
static volatile struct gstate *state(void)
{
    if (!mapped(GSTATE_RW, 1) || !mapped(GSTATE_TEXT, 0)) return 0;
    return RW->magic == GSTATE_MAGIC ? RW : 0;
}
/* the recorder's memory (gstate.h, build 20): both addresses mapped, and ours */
#define RECP ((volatile struct grec *)(uintptr_t)GREC_RW)
static int rec_mapped(void) { return mapped(GREC_RW, 1) && mapped(GREC_RW + GREC_BYTES - 1, 1) && mapped(GREC_TEXT, 0) && mapped(GREC_TEXT + GREC_BYTES - 1, 0); }
static volatile struct grec *rec(void) { return rec_mapped() && RECP->magic == GREC_MAGIC ? RECP : 0; }
/* never written, or ours from an earlier ON: emptied and started, paused while this menu is open */
static int32_t rec_setup(void)
{
    if (!rec_mapped()) return -60;
    if (RECP->magic != GREC_MAGIC)
        for (uint32_t i = 0; i < GREC_BYTES; i += 64) if (!line_unwritten(GREC_TEXT + i)) return -61;
    volatile uint8_t *p = (volatile uint8_t *)(uintptr_t)GREC_RW;
    for (uint32_t i = 0; i < GREC_BYTES; ++i) p[i] = 0;
    RECP->hold_off = 1;
    RECP->magic = GREC_MAGIC;
    if (rd32(GREC_TEXT) != GREC_MAGIC) { RECP->magic = 0; return -62; }
    RECP->on = 1;
    return 0;
}
/* The build of 2026-12-16 hooked two other firmware functions (0x402dd1c8, 0x402dd020). A camera that
   still has that build switched on in memory gets those two branches taken out here, before this
   build's handlers replace the code they point to. */
static int into_cave(uint64_t at)
{
    uint32_t w = rd32(at);
    if ((w & 0xfc000000u) != 0x14000000u) return 0;
    uint64_t t = at + (uint64_t)((int64_t)(int32_t)((w & 0x03ffffffu) << 6) >> 4);
    return t >= GCAVE && t < GCAVE + 0x2000u;
}
static int32_t legacy_unhook(const struct host *a)
{
    int32_t r = 0; int did = 0;
    if (into_cave(0x402dd1c8UL)) { int32_t q = cpatch32(a, 0x402dd1c8UL, 0xf81e0ffeu); if (q) r = q; did = 1; }
    if (into_cave(0x402dd020UL)) { int32_t q = cpatch32(a, 0x402dd020UL, 0xd10083ffu); if (q) r = q; did = 1; }
    if (did) { logval("older build's two branches taken out: ", r); a->sleep_ms(150); }
    return r;
}
static int32_t unhook(const struct host *a)
{
    int32_t r = legacy_unhook(a);
    if (rd32(GDE_PSF_AT) == PSF_SET || rd32(GDE_PSL_AT) == PSL_SET) { int32_t q = ps_flag(a, 0); if (q) r = q; }
    if (acc_is_set()) { int32_t q = acc_set(a, 0); if (q) r = q; }
    for (int i = NSITES - 1; i >= 0; --i)
        if (rd32(site_at(i)) != site_word(i, 0)) { int32_t q = cpatch32(a, site_at(i), site_word(i, 0)); if (q) r = q; }
    a->sleep_ms(150);                                           /* a handler that was already running ends */
    volatile struct gstate *st = state();
    if (st) st->on = 0;
    if (rd32(GCAVE_MAGIC) == GCAVE_MAGIC_V) { int32_t q = cpatch32(a, GCAVE_MAGIC, 0); if (q) r = q; }
    if (rd32(GCAVE_FLAG)) { int32_t q = cpatch32(a, GCAVE_FLAG, 0); if (q) r = q; }
    return r;
}
/* 0 on; negative: why not (nothing is left hooked) */
static int32_t turn_on(const struct host *a, uint32_t always)
{
    int f = fw_ok();
    if (f == 0) return -1;
    if (f < 0) return -2;
    if (!mapped(GSTATE_RW, 1) || !mapped(GSTATE_TEXT, 0) || !mapped(GSTATE_RW + GSTATE_BYTES - 1, 1)) return -3;
    /* the code area and the state page: never written, or what this program wrote before */
    /* (an earlier ON leaves the state page's mark, also after OFF and from another version of this program) */
    if (!blob_ours() && rd32(GCAVE_MAGIC) != GCAVE_MAGIC_V && rd32(GSTATE_TEXT) != GSTATE_MAGIC)
        for (uint32_t i = 0; i < 0x40u + GCAVE_BLOB_LEN; i += 64) if (!line_unwritten(GCAVE + i)) return -4;
    if (hooked()) (void)unhook(a);                              /* ours, from an earlier ON: start clean */
    if (legacy_unhook(a) || into_cave(0x402dd1c8UL) || into_cave(0x402dd020UL)) return -12;
    if (rd32(GSTATE_TEXT) != GSTATE_MAGIC)
        for (uint32_t i = 0; i < GSTATE_BYTES - 64u; i += 64) if (!line_unwritten(GSTATE_TEXT + i)) return -5;   /* the last line holds the test words below */
    /* the two addresses of the state page are one memory: a word written through each is read through the other */
    uint32_t t = 0x6a000000u ^ (uint32_t)ticks();
    int32_t q = cpatch32(a, GSTATE_TEXT + GSTATE_BYTES - 8, t);
    if (q) return q;
    if (rd32(GSTATE_RW + GSTATE_BYTES - 8) != t) return -6;
    *(volatile uint32_t *)(uintptr_t)(GSTATE_RW + GSTATE_BYTES - 4) = ~t;
    if (rd32(GSTATE_TEXT + GSTATE_BYTES - 4) != ~t) return -7;
    /* the handlers */
    uint8_t z[64]; memset(z, 0, sizeof z);
    if ((q = cpatch(a, GCAVE, z, sizeof z)) != 0) return q;
    if (!blob_ours()) {
        if ((q = cpatch(a, GCAVE_BLOB_AT, gcave_blob, GCAVE_BLOB_LEN)) != 0) return q;
        if (!blob_ours()) return -8;
    }
    /* the two screen switches belong to the guide: on with it */
    uint32_t keep = 1, keep_lx = 1;
    /* the state: all zero, the timer's rate, then the magic and the switch */
    volatile uint8_t *s = (volatile uint8_t *)(uintptr_t)GSTATE_RW;
    for (uint32_t i = 0; i < GSTATE_BYTES; ++i) s[i] = 0;
    RW->frq = tick_hz(); RW->always = always;
    if (!RW->frq) return -9;
    {   /* the unit of the monitor-off functions must be the rear monitor's for the first one */
        volatile struct gdiag *d = (volatile struct gdiag *)(uintptr_t)(GSTATE_RW + GDIAG_OFF);
        d->keep = keep && mapped(0xa02fa4e28UL, 0) && *(volatile const uint64_t *)(uintptr_t)0xa02fa4e28UL == 0xa02808470UL; d->keep_lx = keep_lx;
    }
    RW->magic = GSTATE_MAGIC; RW->on = 1;
    if (rd32(GSTATE_TEXT) != GSTATE_MAGIC) return -10;
    logval("recorder: ", rec_setup());
    if ((q = cpatch32(a, GCAVE_MAGIC, GCAVE_MAGIC_V)) != 0) return q;
    if ((q = cpatch32(a, GCAVE_FLAG, 1)) != 0) return q;
    if ((q = acc_set(a, 1)) != 0) { logval("queue entry not changed: ", q); return q; }    /* before the handlers can send anything */
    for (int i = 0; i < NSITES; ++i) {
        uint32_t want = b_to(site_at(i), site_handler(i));
        q = cpatch32(a, site_at(i), want);
        if (q || rd32(site_at(i)) != want) { (void)unhook(a); return q ? q : -11; }
    }
    return 0;
}
/* ---- Screen-design test: NLOADER/HOSHI.BIN into its memory (gstate.h, struct hctl) ---- */
static uint32_t crc32_of(const volatile uint8_t *p, uint32_t n)
{
    uint32_t c = 0xffffffffu;
    while (n--) { c ^= *p++; for (int k = 0; k < 8; ++k) c = (c & 1u) ? (c >> 1) ^ 0xedb88320u : c >> 1; }
    return ~c;
}
static uint32_t le32(const uint8_t *b) { return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24; }
static volatile struct hctl *hoshi(void)
{
    if (!mapped(HOSHI_RW, 1) || !mapped(HOSHI_RW + HOSHI_BYTES - 1u, 1)) return 0;
    volatile struct hctl *h = (volatile struct hctl *)(uintptr_t)HOSHI_RW;
    return h->magic == HCTL_MAGIC ? h : 0;
}
/* names by code, not by a table of pointers (the packer takes no absolute addresses) */
static const char hoshi_names[6][12] = {"off", "photo", "video", "rec", "portrait L", "portrait R"};
static const char *hoshi_name(uint32_t k) { return hoshi_names[k < 6u ? k : 0u]; }
/* The item-change log (gstate.h, struct hlog): every settings item of the firmware's tables (C2.01: groups at
   0x440d9f28, 0x30 bytes each, first item u16 at +0x18, count at +0x1a; items at 0x440bf1f8, 0x18 bytes each, size
   u32 at +4, address u64 at +8). Items of 1, 2 or 4 bytes are watched whole, longer ones by their first 4 bytes.
   The report handler does the watching (gcave.c hlog_tick); the record is saved behind the recorder. */
#define IT_GROUPS 0x440d9f28ULL
#define IT_TABLE  0x440bf1f8ULL
static uint32_t rd16(uint64_t a) { return *(volatile const uint16_t *)(uintptr_t)a; }
static int32_t hlog_init(void)
{
    volatile struct hlog *L = (volatile struct hlog *)(uintptr_t)(HOSHI_RW + HOSHI_LOG);
    if (L->magic == HLOG_MAGIC && L->n_items) return (int32_t)L->n_items;      /* already watching */
    if (!mapped(IT_GROUPS, 0) || !mapped(IT_GROUPS + 0x85u * 0x30u - 1u, 0)) return -81;
    L->magic = 0; L->n_items = 0;
    uint32_t n = 0;
    for (uint32_t g = 0; g < 0x85u; ++g) {
        uint64_t ga = IT_GROUPS + g * 0x30u;
        if (!rd32(ga)) continue;
        uint32_t first = rd16(ga + 0x18), cnt = rd16(ga + 0x1a);
        if (first + cnt > 0x2000u) return -82;
        for (uint32_t i = 0; i < cnt; ++i) {
            uint64_t e = IT_TABLE + (uint64_t)(first + i) * 0x18u;
            if (!mapped(e, 0) || !mapped(e + 0x17u, 0)) return -83;
            uint32_t size = rd32(e + 4); uint64_t at = (uint64_t)rd32(e + 8) | (uint64_t)rd32(e + 12) << 32;
            if (at < HLOG_BASE || at + 4u > HLOG_BASE + 0x200000u) return -84;
            if (n >= HLOG_ITEMS) return -85;
            L->list[n] = (uint32_t)(at - HLOG_BASE) | (size == 1u ? 1u : size == 2u ? 2u : 4u) << 24;
            L->snap[n] = 0; ++n;
        }
    }
    if (!n) return -86;
    L->next = 0; L->seeded = 0; L->head = 0; L->total = 0; L->passes = 0;
    L->n_items = n;
    __asm__ volatile("dsb ish" ::: "memory");
    L->magic = HLOG_MAGIC;
    return (int32_t)n;
}
/* 0 when the pictures are in memory and checked (loaded now, or still there since an earlier run). */
static int32_t hoshi_load(const struct host *a)
{
    for (uint32_t i = 0; i < HOSHI_BYTES; i += 0x1000u) if (!mapped(HOSHI_RW + i, 1)) return -71;
    volatile struct hctl *h = (volatile struct hctl *)(uintptr_t)HOSHI_RW;
    volatile uint8_t *f = (volatile uint8_t *)(uintptr_t)(HOSHI_RW + HOSHI_DATA);
    if (h->magic == HCTL_MAGIC && h->loaded == 1u && h->len > 64u && h->len <= HOSHI_LOG - HOSHI_DATA
        && crc32_of(f + 64, h->len - 64u) == h->crc) return 0;
    int fd = a->open("HOSHI.BIN", HOST_READ);
    if (fd < 0) return -72;
    uint8_t hb[64];
    if (a->read(fd, hb, 64) != 64) { a->close(fd); return -73; }
    uint32_t len = le32(hb + 12), crc = le32(hb + 16);
    if (le32(hb) != HFILE_MAGIC || le32(hb + 4) != HFILE_VERSION || le32(hb + 8) != HOSHI_SCENES || le32(hb + 20) != 1024u || le32(hb + 24) != 682u
        || len <= 64u || len > HOSHI_LOG - HOSHI_DATA) { a->close(fd); return -74; }
    /* memory nobody else uses: never written since power-on, or ours from an earlier load (this build's or build 25's) */
    if (h->magic != HCTL_MAGIC && h->magic != 0x31544348u)
        for (uint32_t i = 0; i < HOSHI_BYTES; i += 64u) if (!line_unwritten(HOSHI_RW + i)) { a->close(fd); return -75; }
    h->magic = HCTL_MAGIC; h->loaded = 0; h->scene = 0; h->len = 0;
    for (uint32_t i = 0; i < 64u; ++i) f[i] = hb[i];
    uint32_t got = 64u; uint8_t buf[256];
    while (got < len) {
        uint32_t want = len - got > 256u ? 256u : len - got;
        int r = a->read(fd, buf, want);
        if (r <= 0 || (uint32_t)r > want) break;
        for (int i = 0; i < r; ++i) f[got + (uint32_t)i] = buf[i];
        got += (uint32_t)r;
    }
    a->close(fd);
    if (got != len) return -76;
    if (crc32_of(f + 64, len - 64u) != crc) return -77;
    h->len = len; h->n = HOSHI_SCENES; h->crc = crc;
    h->draws = h->refused = h->covered = h->moves = h->why = h->t_draw = h->t_max = h->refreshes = 0;
    for (int k = 0; k < 4; ++k) { h->full_c[k] = 0; h->full_a[k] = 0; }
    h->key_scene = 0; h->hist_ok = h->hist_reads = h->hist_bad = 0; h->hist_t = 0;
    __asm__ volatile("dsb ish" ::: "memory");
    h->loaded = 1;
    logval("item log: ", hlog_init());
    return 0;
}
/* The menu row: the next picture (off after the last). */
static void hoshi_next(const struct host *a, int on)
{
    if (!on) { page(a, "Turn the guide on first", "Then choose a screen design"); return; }
    int32_t q = hoshi_load(a);
    logval("screen design file: ", q);
    if (q) {
        char m[48], *o = put(m, "Screen design not loaded ("); o = snum(o, q); o = put(o, ")"); *o = 0;
        page(a, m, q == -72 ? "Copy HOSHI.BIN to NLOADER" : q == -75 ? "That memory is in use" : "The screen is not changed");
    } else {
        volatile struct hctl *h = hoshi();
        h->scene = (h->scene + 1u) % 6u;
        logval("screen design: ", (int32_t)h->scene);
    }
    flush(a);
}
static char *hoshi_row(char *o)
{
    volatile struct hctl *h = hoshi();
    uint32_t sc = h && h->loaded == 1u && h->scene < 6u ? h->scene : 0u;
    o = put(o, "Screen design: "); o = put(o, hoshi_name(sc));
    if (sc && h->refused) { o = put(o, " (refused "); o = num(o, h->refused); o = put(o, ")"); }
    return o;
}
static volatile struct gvr *vr(void);
/* What the chip's drift filter holds, read when a burst is saved (nothing is changed by it): two looks at
   the first 0x180 bytes of the left-right and up-down blocks and at the chip's state bytes. */
#define VL_N 7u
#define VL_TIMES 2u
#define VL_BYTES (VL_N * VL_TIMES * GVR_CHUNK)
static int32_t vr_look(const struct host *a, uint8_t *to);
/* NLOADER/GUIDEn.BIN: a 64-byte note and the state page. Returns the file number, or negative. */
static int32_t save(const struct host *a)
{
    volatile struct gstate *st = state();
    if (!st) return -20;
    char name[16];
    int32_t n;
    for (n = 0; n < 100; ++n) {                 /* GUIDE0 ... GUIDE99: the first name not used yet, never over an old file */
        char *o = put(name, "GUIDE"); o = num(o, (uint32_t)n); o = put(o, ".BIN"); *o = 0;
        int fd = a->open(name, HOST_READ);
        if (fd < 0) break;
        a->close(fd);
    }
    if (n == 100) return -23;
    int fd = a->open(name, HOST_WRITE);
    if (fd < 0) return -21;
    static uint8_t buf[6656];                   /* the note, the state page, then what the chip said (vr_look) */
    _Static_assert(64 + GSTATE_BYTES + 32 + VL_BYTES + 8 + 8 * GPS_MAX <= sizeof buf, "fits");
    memset(buf, 0, sizeof buf);
    uint32_t note[16]; uint64_t now = ticks();
    memset(note, 0, sizeof note);
    note[0] = 0x46454447u;                      /* 'GDEF' */
    note[1] = 1; note[2] = (uint32_t)tick_hz(); note[3] = GSTATE_BYTES;
    note[4] = (uint32_t)now; note[5] = (uint32_t)(now >> 32);
    {   /* what the chip switches did */
        volatile struct gvr *v = vr();
        if (v) { note[10] = v->hold | v->ps << 1 | v->have << 2 | v->slow << 3 | (uint32_t)(rd32(GDE_PSF_AT) == PSF_SET) << 4 | (uint32_t)(rd32(GDE_PSL_AT) == PSL_SET) << 5; note[11] = v->swaps; note[12] = v->ps_swaps; note[13] = v->seen_item; note[14] = v->seen_word; note[15] = v->answers; }
    }
    note[6] = GK_X; note[7] = GK_Y; note[8] = G_LIMIT_PX; note[9] = sizeof(struct gstate);
    memcpy(buf, note, 64);
    for (uint32_t i = 0; i < GSTATE_BYTES; ++i) buf[64 + i] = ((volatile const uint8_t *)st)[i];
    uint32_t look[8]; memset(look, 0, sizeof look);
    look[0] = 0x4b4c5256u; look[1] = VL_N; look[2] = VL_TIMES; look[3] = GVR_CHUNK;      /* 'VRLK' */
    look[4] = (uint32_t)vr_look(a, buf + 64 + GSTATE_BYTES + 32);
    logval("chip look: ", (int32_t)look[4]);
    {   /* the sensor's position during the last pixel-shift burst, behind the looks */
        volatile struct gvr *v = vr();
        if (v) {
            uint32_t p[2]; p[0] = 0x31534f50u; p[1] = v->pos_n;      /* 'POS1' */
            memcpy(buf + 64 + GSTATE_BYTES + 32 + VL_BYTES, p, 8);
            for (uint32_t i = 0; i < 8u * GPS_MAX; ++i) buf[64 + GSTATE_BYTES + 32 + VL_BYTES + 8 + i] = ((volatile const uint8_t *)v->pos)[i];
            look[5] = v->gain; look[6] = v->cmd[7]; look[7] = v->cmd[2];
            logval("steps sent ", (int32_t)v->cmd[7]);
        }
    }
    memcpy(buf + 64 + GSTATE_BYTES, look, 32);
    int ok = 1;
    for (uint32_t done = 0; ok && done < sizeof buf; done += 256) ok = a->write(fd, buf + done, 256) == 256;
    {   /* the recorder: a 256-byte head ('GRC2', its size, entries written, ring length, its own head's size), then its memory */
        volatile struct grec *rq = rec();
        if (ok && rq) {
            static uint8_t c[256];
            memset(c, 0, sizeof c);
            uint32_t h[5] = { GREC_MAGIC, GREC_BYTES, rq->n, GREC_N, GREC_HEAD };
            memcpy(c, h, sizeof h);
            ok = a->write(fd, c, 256) == 256;
            for (uint32_t d = 0; ok && d < GREC_BYTES; d += 256) {
                for (uint32_t i = 0; i < 256; ++i) c[i] = ((volatile const uint8_t *)rq)[d + i];
                ok = a->write(fd, c, 256) == 256;
            }
            logval("recorder entries ", (int32_t)rq->n); logval("  requests ", (int32_t)rq->sent); logval("  answers ", (int32_t)rq->answers);
            logval("  refused ", (int32_t)rq->refused); logval("  timeouts ", (int32_t)rq->timeouts); logval("  bad ", (int32_t)rq->bad);
            logval("keeper checks ", (int32_t)rq->k_checks); logval("  found held ", (int32_t)rq->k_held); logval("  found the chip's own ", (int32_t)rq->k_lost);
            logval("  put back ", (int32_t)rq->k_heals); logval("  failed ", (int32_t)rq->k_fail); logval("  why ", (int32_t)rq->k_fail_why);
            logval("  neither ", (int32_t)rq->k_unknown); logval("  guards ", (int32_t)rq->k_guards); logval("  guard writes ", (int32_t)rq->k_guard_n);
            logval("  queue longest ", (int32_t)rq->qmax);
        }
    }
    {   /* the item log: a 256-byte head ('HLG1', its size, items, entries ever, passes, the design's counts), then its memory */
        volatile struct hctl *hc = hoshi();
        volatile struct hlog *L = (volatile struct hlog *)(uintptr_t)(HOSHI_RW + HOSHI_LOG);
        if (ok && hc && L->magic == HLOG_MAGIC) {
            static uint8_t c[256];
            memset(c, 0, sizeof c);
            uint32_t hh[16] = { 0x31474c48u, (uint32_t)sizeof(struct hlog), L->n_items, L->total, L->passes, hc->scene, hc->draws, hc->refreshes,
                                hc->refused, hc->covered, hc->why, hc->hist_reads, hc->hist_bad, hc->t_max, (uint32_t)tick_hz(), hc->no_lv };
            memcpy(c, hh, sizeof hh);
            ok = a->write(fd, c, 256) == 256;
            for (uint32_t d = 0; ok && d < sizeof(struct hlog); d += 256) {
                uint32_t k = sizeof(struct hlog) - d < 256u ? (uint32_t)sizeof(struct hlog) - d : 256u;
                memset(c, 0, sizeof c);
                for (uint32_t i = 0; i < k; ++i) c[i] = ((volatile const uint8_t *)L)[d + i];
                ok = a->write(fd, c, 256) == 256;
            }
            logval("item log entries ", (int32_t)L->total); logval("  passes ", (int32_t)L->passes);
            logval("design drawings ", (int32_t)hc->draws); logval("  refreshes ", (int32_t)hc->refreshes); logval("  histogram reads ", (int32_t)hc->hist_reads);
            logval("  histogram not found ", (int32_t)hc->hist_bad); logval("  longest drawing ticks ", (int32_t)hc->t_max);
            logval("  live view stopped ", (int32_t)hc->no_lv);
        }
    }
    if (a->close(fd) || !ok) return -22;
    return n;
}

/* ---- the stabiliser chip's running parameters (gstate.h) ---- */
#define VRP ((volatile struct gvr *)(uintptr_t)GVR_RW)
static const uint8_t vr_id[8] = {0x20, 0x24, 0x01, 0x15, 0x45, 0x4d, 0x44, 0x4d};      /* chip memory 0xaf8: the layout these addresses belong to */
#define VR_STATE 0xa03d51f78UL                                /* the firmware's stabiliser task: 2 = running */
static int vr_mapped(void) { return mapped(GVR_RW, 1) && mapped(GVR_RW + GSTATE_BYTES - 1, 1) && mapped(GVR_TEXT, 0); }
static volatile struct gvr *vr(void) { return vr_mapped() && VRP->magic == GVR_MAGIC ? VRP : 0; }
#ifdef GUIDE_SELFTEST
/* Emulator only: there is no stabiliser chip, so a request it does not answer is answered from a made-up
   block through the same callback. fake_bad: 1 a wrong id, 2 writes are lost. */
static uint8_t fake[GVR_BLOCK], fake_peek; static int fake_on; uint32_t fake_bad;
static void fake_fill(void)
{
    for (uint32_t i = 0; i < GVR_BLOCK; ++i) fake[i] = (uint8_t)(i * 7u);
    static const uint16_t w[11] = {51, 0, (uint16_t)-82, 93, (uint16_t)-144, 124, (uint16_t)-144, 124, 244, 3840, 13};
    for (uint32_t x = 0; x < 3; ++x) for (uint32_t i = 0; i < 11; ++i) { fake[GVR_FROM + x * GVR_AXIS + 2 * i] = (uint8_t)w[i]; fake[GVR_FROM + x * GVR_AXIS + 2 * i + 1] = (uint8_t)(w[i] >> 8); }
    static const int16_t f[5] = {1400, 100, 100, -350, 400};
    static const uint8_t fo[5] = {0x46, 0x62, 0x64, 0x66, 0x68};
    for (uint32_t x = 0; x < 2; ++x) for (uint32_t i = 0; i < 5; ++i) { fake[x * GVR_AXIS + fo[i]] = (uint8_t)f[i]; fake[x * GVR_AXIS + fo[i] + 1] = (uint8_t)((uint16_t)f[i] >> 8); }
    for (uint32_t i = 0; i < 8; ++i) fake[0xaf8 + i] = fake_bad == 1 && i == 0 ? 0 : vr_id[i];
}
#endif
/* one request, at most GVR_CHUNK bytes to or from v->buf; 0 when the chip has answered */
static __attribute__((noinline)) int32_t vr_req(const struct host *a, volatile struct gvr *v, int write, uint32_t at, uint32_t n)
{
    if (v->pending) return -34;                                 /* an earlier request was never answered */
    if (!n || n > GVR_CHUNK) return -35;
    if (at + n > GVR_BLOCK && !(write && at == GVR_PEEK_BOX && n == 5u) && !(!write && at == GVR_PEEK)) return -35;
    uint64_t buf = GVR_RW + __builtin_offsetof(struct gvr, buf);
    for (int i = 0; i < 12; ++i) v->req[i] = 0;
    v->req[0] = write ? 0xf041u : 0xf040u;
    v->req[1] = at; v->req[2] = n;
    v->req[write ? 6 : 8] = (uint32_t)buf; v->req[write ? 7 : 9] = (uint32_t)(buf >> 32);
    v->code = 0; v->status = ~0u; v->pending = 1;
    __asm__ volatile("dsb ish");
    uint64_t rq = GVR_RW + __builtin_offsetof(struct gvr, req);
    uint32_t took = 0;
#ifdef GUIDE_SELFTEST
    uint32_t vst = rd32(VR_STATE);
    if (!fake_on) {
        *(volatile uint32_t *)(uintptr_t)VR_STATE = 2;      /* the state the camera is in with its chip running */
#endif
    /* refused while the task is starting or finishing something else: nothing was queued, ask again for a second */
    for (int i = 0; i < 100 && !took; ++i) {
        took = ((uint32_t (*)(uint64_t, uint64_t))GDE_VRREQ_AT)(rq, GCAVE_VRDONE) & 1u;
        if (!took) a->sleep_ms(10);
    }
    if (took) for (int i = 0; i < 300 && v->pending; ++i) a->sleep_ms(5);
#ifdef GUIDE_SELFTEST
        *(volatile uint32_t *)(uintptr_t)VR_STATE = vst;
        logval("state here ", (int32_t)vst); logval("real request taken ", (int32_t)took); logval("answered ", (int32_t)!v->pending);
        fake_on = 1; took = 1; fake_fill();
    } else took = 1;
    {
        uint32_t res[4]; memset(res, 0, sizeof res);
        if (at >= GVR_BLOCK) { if (!write) for (uint32_t i = 0; i < n; ++i) v->buf[i] = (uint8_t)(fake_peek + i); else fake_peek = v->buf[4]; }
        else if (write) { if (fake_bad != 2) for (uint32_t i = 0; i < n; ++i) fake[at + i] = v->buf[i]; }
        else for (uint32_t i = 0; i < n; ++i) v->buf[i] = fake[at + i];
        ((void (*)(uint32_t, const uint32_t *))GCAVE_VRDONE)(0x04290023u, res);
    }
#endif
    if (!took) { v->pending = 0; logval("not taken, chip task state ", (int32_t)rd32(VR_STATE)); return -31; }
    if (v->pending) return -32;
    __asm__ volatile("dsb ish");
    if (v->code != 0x04290023u || v->status) { logval("chip answer ", (int32_t)v->code); logval("chip status ", (int32_t)v->status); return -33; }
    return 0;
}
static uint32_t vr_at(uint32_t axis) { return GVR_FROM + axis * GVR_AXIS; }
/* the three words of a piece that set the pull to the centre in a Normal exposure */
static int vr_word(uint32_t i) { return gvr_hold_word(i); }
/* write one axis' piece and read it back */
static int32_t vr_put(const struct host *a, volatile struct gvr *v, uint32_t axis)
{
    for (uint32_t i = 0; i < GVR_LEN; ++i) v->buf[i] = v->want[i];
    int32_t r = vr_req(a, v, 1, vr_at(axis), GVR_LEN);
    if (r) return r;
    for (uint32_t i = 0; i < GVR_LEN; ++i) v->buf[i] = 0xa5;
    if ((r = vr_req(a, v, 0, vr_at(axis), GVR_LEN)) != 0) return r;
    for (uint32_t i = 0; i < GVR_LEN; ++i) if (v->buf[i] != v->want[i]) return -46;
    return 0;
}
/* The five words of the drift filter for the left-right and up-down axes. The chip's own values are known
   (the camera's block is the one in the chip's firmware, read on 2026-12-16), so anything else is left alone.
   Ours were chosen by running the chip's own filter code on the PC with made-up hand motion (5 s at 120 mm,
   five ways of framing, two strengths): trail about 0.7 of what the chip's values leave (median), a little
   longer only when the exposure starts within about 3 s of the stabiliser. The values are in gstate.h: the
   keeper in the cave writes them again when the chip has loaded its own (build 21). */
static uint32_t slow_at(uint32_t k) { return gvr2_at(k); }
static int32_t slow_word(uint32_t k, int ours) { return gvr2_word(k, ours); }
static int32_t vr_slow(const struct host *a, volatile struct gvr *v, int on)
{
    for (uint32_t x = 0; x < 2; ++x) {
        uint32_t at = x * GVR_AXIS + GVR2_FROM;
        int32_t r = vr_req(a, v, 0, at, GVR2_LEN);
        if (r) return r;
        for (uint32_t i = 0; i < GVR2_LEN; ++i) v->want2[i] = v->buf[i];
        int same = 1;
        for (uint32_t k = 0; k < 5; ++k) {
            uint32_t o = slow_at(k) - GVR2_FROM;
            int32_t w = (int16_t)(uint16_t)(v->want2[o] | (uint32_t)v->want2[o + 1] << 8), n = slow_word(k, on);
            if (w != slow_word(k, 0) && w != slow_word(k, 1)) { logval("filter word ", w); return -47; }
            if (w != n) same = 0;
            v->want2[o] = (uint8_t)n; v->want2[o + 1] = (uint8_t)((uint32_t)n >> 8);
        }
        if (same) continue;
        for (uint32_t i = 0; i < GVR2_LEN; ++i) v->buf[i] = v->want2[i];
        if ((r = vr_req(a, v, 1, at, GVR2_LEN)) != 0) return r;
        for (uint32_t i = 0; i < GVR2_LEN; ++i) v->buf[i] = 0xa5;
        if ((r = vr_req(a, v, 0, at, GVR2_LEN)) != 0) return r;
        for (uint32_t i = 0; i < GVR2_LEN; ++i) if (v->buf[i] != v->want2[i]) return -46;
    }
    v->slow = on ? 1u : 0u;
    return 0;
}
/* The centre-return flag (gstate.h, GAF_AT): ours (0) with the hold, the chip's own (bit 0 of 0xaf1) without.
   Anything else is left alone. */
static int32_t vr_af(const struct host *a, volatile struct gvr *v, int on)
{
    int32_t r = vr_req(a, v, 0, GAF_AT, GAF_LEN);
    if (r) return r;
    uint32_t w = v->buf[0] | (uint32_t)v->buf[1] << 8, want = on ? GAF_OURS : GAF_OWN;
    if (w != GAF_OWN && w != GAF_OURS) { logval("centre-return word ", (int32_t)w); return -50; }
    if (w != want) {
        v->buf[0] = (uint8_t)want; v->buf[1] = (uint8_t)(want >> 8);
        if ((r = vr_req(a, v, 1, GAF_AT, GAF_LEN)) != 0) return r;
        v->buf[0] = 0xa5; v->buf[1] = 0xa5;
        if ((r = vr_req(a, v, 0, GAF_AT, GAF_LEN)) != 0) return r;
        if ((v->buf[0] | (uint32_t)v->buf[1] << 8) != want) return -51;
    }
    v->af = on ? 1u : 0u;
    return 0;
}
/* on, and the chip's own values again when that fails half way */
static int32_t slow_on(const struct host *a, volatile struct gvr *v)
{
    int32_t r = vr_slow(a, v, 1);
    if (r) { int32_t q = vr_slow(a, v, 0); logval("filter put back ", q); }
    return r;
}
static int32_t vr_restore(const struct host *a, volatile struct gvr *v)
{
    int32_t r = 0;
    if (!v->have) return -37;
    if (v->slow && (r = vr_slow(a, v, 0)) != 0) logval("filter not restored ", r);
    if (v->af) { int32_t q = vr_af(a, v, 0); if (q) { logval("centre return not restored ", q); if (!r) r = q; } }
    for (uint32_t x = 0; x < 3; ++x) {
        for (uint32_t i = 0; i < GVR_LEN; ++i) v->want[i] = v->orig[x][i];
        int32_t q = vr_put(a, v, x);
        if (q) r = q;
    }
    if (!r) v->hold = 0;
    return r;
}
/* NLOADER/VRPARn.BIN: the chip's block as it was read. The file number, or negative. */
static int32_t vr_save(const struct host *a, volatile struct gvr *v)
{
    char name[16]; int32_t n;
    for (n = 0; n < 100; ++n) {
        char *o = put(name, "VRPAR"); o = num(o, (uint32_t)n); o = put(o, ".BIN"); *o = 0;
        int fd = a->open(name, HOST_READ);
        if (fd < 0) break;
        a->close(fd);
    }
    if (n == 100) return -23;
    int fd = a->open(name, HOST_WRITE);
    if (fd < 0) return -21;
    static uint8_t b[256]; int ok = 1;
    for (uint32_t d = 0; ok && d < GVR_BLOCK; d += 256) {
        for (uint32_t i = 0; i < 256; ++i) b[i] = v->block[d + i];
        ok = a->write(fd, b, 256) == 256;
    }
    if (a->close(fd) || !ok) return -22;
    return n;
}
/* 0 on. Everything is read and saved to the card before the first write. */
static int32_t vr_hold(const struct host *a)
{
    for (uint32_t i = 0; i < 16; ++i) if (rd32(GDE_VRREQ_AT + 4 * i) != gde_vrreq_words[i]) return -30;
    if (!vr_mapped()) return -38;
    volatile struct gvr *v = VRP;
    if (v->magic != GVR_MAGIC) {
        for (uint32_t i = 0; i < GSTATE_BYTES; i += 64) if (!line_unwritten(GVR_TEXT + i)) return -39;
        for (uint32_t i = 0; i < GSTATE_BYTES; ++i) ((volatile uint8_t *)(uintptr_t)GVR_RW)[i] = 0;
        v->magic = GVR_MAGIC; v->ps = 1;
        if (rd32(GVR_TEXT) != GVR_MAGIC) { v->magic = 0; return -40; }
    }
    int32_t r;
    for (uint32_t d = 0; d < GVR_BLOCK; d += GVR_CHUNK) {
        if ((r = vr_req(a, v, 0, d, GVR_CHUNK)) != 0) return r;
        for (uint32_t i = 0; i < GVR_CHUNK; ++i) v->block[d + i] = v->buf[i];
    }
    if ((r = vr_save(a, v)) < 0) return r;
    logval("chip block saved as VRPAR", r);
    for (uint32_t i = 0; i < 8; ++i) if (v->block[0xaf8 + i] != vr_id[i]) return -41;
    uint32_t zero = 0;
    for (uint32_t x = 0; x < 3; ++x) for (uint32_t i = 0; i < GVR_LEN; i += 2) if (vr_word(i)) {
        uint32_t w = v->block[vr_at(x) + i] | (uint32_t)v->block[vr_at(x) + i + 1] << 8;
        logval("word ", (int32_t)w);
        if (!w) ++zero; else if (w > 1000u) return -42;         /* not what these words hold in the chip's own table (51, 93/72, 13) */
    }
    if (zero == 9 && !v->have) return -43;                      /* changed already and the originals are not here: battery out first */
    if (zero && zero != 9) return -44;
    if (!zero) { for (uint32_t x = 0; x < 3; ++x) for (uint32_t i = 0; i < GVR_LEN; ++i) v->orig[x][i] = v->block[vr_at(x) + i]; v->have = 1; }
    for (uint32_t x = 0; x < 3; ++x) {
        for (uint32_t i = 0; i < GVR_LEN; ++i) v->want[i] = vr_word(i) ? 0 : v->orig[x][i];
        if ((r = vr_put(a, v, x)) != 0) { int32_t q = vr_restore(a, v); logval("put back ", q); return q ? -45 : r; }
    }
    v->hold = 1; v->wish = 1; v->slow = 0;
    if (!v->slow_no) logval("drift filter: ", slow_on(a, v));
    logval("centre return: ", vr_af(a, v, 1));
    return 0;
}
/* The packet's flag goes with the switch "VR inside pixel shift". */
static int32_t ps_sync(const struct host *a)
{
    volatile struct gvr *v = vr();
    int32_t r = ps_flag(a, all_hooked() && v && v->hold == 1 && v->ps == 1);
    if (r) logval("shift flag: ", r);
    return r;
}
static uint32_t vl_addr(uint32_t k) { return k < 3u ? 0x1482cu + k * GVR_CHUNK : k < 6u ? 0x14ed4u + (k - 3u) * GVR_CHUNK : 0x11ac0u; }
static int32_t vr_point(const struct host *a, volatile struct gvr *v, uint32_t at, uint32_t on)
{
    v->buf[0] = (uint8_t)on; v->buf[1] = (uint8_t)(at >> 24); v->buf[2] = (uint8_t)(at >> 16); v->buf[3] = (uint8_t)(at >> 8); v->buf[4] = (uint8_t)at;
    return vr_req(a, v, 1, GVR_PEEK_BOX, 5);
}
static int32_t vr_look(const struct host *a, uint8_t *to)
{
    volatile struct gvr *v = vr();
    int32_t r = 0;
    if (!v || !v->have) return -50;                             /* the chip was never read: no request to it from here */
    for (uint32_t t = 0; !r && t < VL_TIMES; ++t) {
        if (t) a->sleep_ms(400);
        for (uint32_t k = 0; !r && k < VL_N; ++k) {
            if ((r = vr_point(a, v, vl_addr(k), 1)) != 0 || (r = vr_req(a, v, 0, GVR_PEEK, GVR_CHUNK)) != 0) break;
            for (uint32_t i = 0; i < GVR_CHUNK; ++i) *to++ = v->buf[i];
        }
    }
    if (!v->pending) { int32_t q = vr_point(a, v, 0, 0); if (q) logval("look end ", q); }
    return r;
}
/* The chip loads its own block again when the camera has been switched off: ask it, do not assume. */
static void vr_check(const struct host *a)
{
    volatile struct gvr *v = vr();
    if (!v || !v->hold || v->pending) return;
    int32_t r = vr_req(a, v, 0, vr_at(0), GVR_LEN);
    if (r) { logval("chip check ", r); return; }
    for (uint32_t i = 0; i < GVR_LEN; ++i) if (vr_word(i) && v->buf[i]) { v->hold = 0; logline("chip has its own values again"); logval("changed again: ", vr_hold(a)); return; }
}

#ifdef GUIDE_SELFTEST
/* Emulator only: a made-up burst through the real branches. The exposure goes in through the handler's
   own test entry (calling the firmware's queue function would queue a real command); the report goes
   through the firmware's intake function, so the branch, the entry code and the way back all run. */
static __attribute__((noinline)) void selftest(const struct host *a, int step_a, int step_b)
{
    static uint8_t rec[0x140];
    for (int k = 0; k < 8; ++k) {
        memset(rec, 0, sizeof rec);
        int pa = k ? step_a : 0, pb = k ? step_b : 0;
        rec[0x22] = (uint8_t)pa; rec[0x23] = (uint8_t)(pa >> 8); rec[0x3a] = (uint8_t)pb; rec[0x3b] = (uint8_t)(pb >> 8);
        ((void (*)(void))GCAVE_TSHOT)();
        a->sleep_ms(18);
        ((void (*)(void *))GDE_SMP_AT)(rec);
        a->sleep_ms(94);
    }
}
/* Emulator only: one exposure command through the firmware's own queue function, so the queue branch,
   its entry code and the way back run. On the emulator there is no stabiliser chip to receive it. */
static volatile uint32_t lx_cbs;
static void lx_cb(uint32_t a0, uint64_t a1) { (void)a0; (void)a1; lx_cbs++; }
static __attribute__((noinline)) int32_t selftest_queue(void)
{
    uint32_t data[10];                          /* the firmware's own length; the numbers are markers for the saved file */
    for (int i = 0; i < 10; ++i) data[i] = 0xA0u + (uint32_t)i;
    return ((int32_t (*)(uint32_t, uint32_t, void *, void *))GDE_ENQ_AT)(0x0bu, 40u, data, 0);
}
#endif

/* The menu waits for a key with the keeper and the recorder running: the camera can be shooting meanwhile (a
   half-press leaves this program open, waiting here: camera 2026-12-17, build 21 paused them for the whole
   test). They pause only while the menu itself talks to the chip, after a key, until the next wait. */
/* ---- the module's entry points (main.c) ---- */
static const struct host *g_host;
static void host_sleep(uint32_t ms) { if (g_host) g_host->sleep_ms(ms); }
const char *guide_message(void) { return g_msg; }
int guide_is_on(void) { volatile struct gstate *st = state(); return st && st->on == 1 && all_hooked(); }
int guide_is_partly(void) { return !guide_is_on() && hooked(); }
int guide_ps_on(void) { volatile struct gvr *v = vr(); return guide_is_on() && v && v->hold == 1 && v->ps == 1; }
uint32_t guide_shots(void) { volatile struct gstate *st = state(); return st ? st->shots : 0; }
static void hold_off(int on) { volatile struct grec *r = rec(); if (!r) return; r->hold_off = (uint32_t)on; if (on) for (int i = 0; i < 100 && r->pending; ++i) host_sleep(10); }

/* Before anything: is what the firmware has there now ours from before the power switch (the RAM
   survives it on this camera), or another tool's? 1 clean, 0 not (the message says why). */
int guide_clean(const struct host *a)
{
    g_host = a;
    logline("start, Fenestra build 1 (cave build 26)");
    int f = fw_ok();
    logval("firmware check ", f);
    if (f == 0) { page(a, "Firmware differs", "not installed"); flush(a); return 0; }
    if (hooked() || acc_is_set() || rd32(GDE_PSF_AT) == PSF_SET || rd32(GDE_PSL_AT) == PSL_SET) {
        page(a, "Still in memory from before", "take the battery out for 5 s"); flush(a); return 0;
    }
    flush(a);
    return 1;
}

/* Guide on or off (with the chip's hold and the shift flag), as the NLoader menu's first row. */
void guide_toggle(const struct host *a)
{
    char *o;
    hold_off(1);
    volatile struct gvr *v = vr();
    g_msg[0] = 0;
    if (guide_is_on() || hooked()) {
        { volatile struct hctl *h = hoshi(); if (h) h->scene = 0; }
        if (v) v->wish = 0;                                         /* the keeper leaves the chip alone from here */
        int32_t h = v && v->hold == 1 ? vr_restore(a, v) : 0;       /* the chip first: its answers come through the cave */
        if (v && v->have) logval("chip restored before off: ", h);
        if (h) page(a, "Stabiliser chip not restored", "Take the battery out for 5 s");
        int32_t n = unhook(a);
        logval("off: ", n); flush(a);
        if (n) page(a, "Could not turn off", "Take the battery out for 5 s");
    } else {
        int32_t n = turn_on(a, 0);
        logval("on: ", n); flush(a);
        if (!n) {
            volatile struct gvr *w = vr();
            if (w) w->slow_no = 0;
            int32_t h = vr_hold(a);
            logval("chip hold: ", h); (void)ps_sync(a); flush(a);
            if (h) { char m[48]; o = put(m, "Stabiliser not changed ("); o = snum(o, h); o = put(o, ")"); *o = 0; page(a, m, h <= -43 ? "Take the battery out for 5 s" : "The rest of the guide is on"); }
        }
        if (n == -2) page(a, "Not turned on: another tool is active", "Battery out for 5 s");
        else if (n) { char m[40]; o = put(m, "Not turned on (reason "); o = snum(o, n); o = put(o, ")"); *o = 0; page(a, m, "Nothing left changed"); }
    }
    hold_off(0);
}

/* "Steady pixel shift" on or off, as the NLoader menu's second row. */
void guide_ps_toggle(const struct host *a)
{
    char *o;
    hold_off(1);
    g_msg[0] = 0;
    volatile struct gvr *v = vr();
    int on = guide_is_on();
    int32_t h = 0; int had = v && v->hold == 1;
    if (!had) { h = on ? vr_hold(a) : -51; logval("chip hold: ", h); v = vr(); if (h) flush(a); }
    if (h || !v) { char m1[48]; o = put(m1, "Not available (reason "); o = snum(o, h); o = put(o, ")"); *o = 0; page(a, m1, h <= -43 ? "Take the battery out for 5 s" : "The stabiliser was not changed"); }
    else {
        v->ps = had && v->ps == 1 ? 0 : 1; logval("VR in pixel shift: ", (int32_t)v->ps);
        int32_t q = ps_sync(a); flush(a);
        if (q) { char m[48]; o = put(m, "Shift command not changed ("); o = snum(o, q); o = put(o, ")"); *o = 0; page(a, m, "Pixel shift stays as it was"); }
    }
    hold_off(0);
}

/* The chip loads its own block again after the camera was switched off: check now and then. */
void guide_check(const struct host *a)
{
    if (!guide_is_on()) return;
    hold_off(1);
    vr_check(a);
    (void)ps_sync(a);
    hold_off(0);
}

/* GUIDEn.BIN in A:\FENESTRA: the file number, or negative */
int32_t guide_save(const struct host *a)
{
    int32_t n = save(a);
    logval("save: ", n); flush(a);
    return n;
}

/* The module stops: the chip and the firmware back as they were (the Port puts the words back as well). */
void guide_stop(const struct host *a)
{
    if (guide_is_on() || hooked()) guide_toggle(a);
    volatile struct gstate *st = state();
    if (st) { logval("draws ", (int32_t)st->draws); logval("reports ", (int32_t)st->intakes); logval("shots seen ", (int32_t)st->cmds); }
    { volatile struct grec *r = rec(); if (r) r->hold_off = 0; }
    logline("stop");
    flush(a);
}
