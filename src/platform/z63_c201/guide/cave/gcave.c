/* Handheld guide: the handlers. GPL-3.0-or-later.
 *
 * A square frame and a dot on the camera's screen layer. The dot is where the camera points now,
 * measured from where it pointed at the first shot of the burst; while it stays inside the frame
 * the burst's frames can still be lined up by the PC tool (drift under G_LIMIT_PX picture pixels).
 *
 * c_shot    every exposure (stabiliser command 0x0b): starts a burst when the last shot is more than
 *           a second old, and asks for this shot's motion value.
 * c_intake  every report from the stabiliser chip: the report after a shot carries that shot's motion
 *           value; adding them up (trapezoids, times the time between shots) gives the drift.
 * c_flip    every layer switch of the display: the screen layer has just been drawn in another
 *           buffer, so the guide is drawn into that buffer before it is shown.
 *
 * Rules kept here: no floating point or SIMD (the entry code keeps only the general registers); no
 * data of its own (everything is in struct gstate); nothing is read or written unless the handler has
 * checked that the address is mapped; and a handler that finds anything unexpected does nothing.
 *
 * The same file is compiled for the PC by test/gsim.c with GUIDE_HOST, which supplies the memory.
 */
#include "gstate.h"

#ifdef GUIDE_HOST
extern struct gstate *g_host_state;
#define ST g_host_state
extern struct gvr *g_host_vr;
#define VR g_host_vr
uint64_t g_now(void);
uint32_t g_reg(uint64_t a);
uint8_t *g_mem(uint64_t va);
int g_can_read(uint64_t va);
int g_can_write(uint64_t va);
void g_flush(uint64_t va, uint32_t n);
int g_lock(volatile uint32_t *l);
extern struct grec *g_host_rec;
#define REC g_host_rec
uint32_t g_fw32(uint64_t a);
const volatile uint8_t *g_fwmem(uint64_t a);
uint32_t g_enqueue(uint32_t cmd, uint32_t len, const void *data, void *cb);
#else
#define ST ((volatile struct gstate *)GSTATE_RW)
#define VR ((volatile struct gvr *)GVR_RW)
static inline uint64_t g_now(void) { uint64_t v; __asm__ volatile("mrs %0, cntvct_el0" : "=r"(v)); return v; }
static inline uint32_t g_reg(uint64_t a) { return *(volatile const uint32_t *)a; }
static inline uint8_t *g_mem(uint64_t va) { return (uint8_t *)va; }
/* Is the address mapped for reading / writing? The address-translation instruction answers without
   touching the address. Interrupts are held off for the two instructions that share PAR_EL1; the
   firmware itself never uses either. */
static inline int g_can_read(uint64_t va)
{
    uint64_t par, daif;
    __asm__ volatile("mrs %1, daif\n msr daifset, #3\n at s1e1r, %2\n isb\n mrs %0, par_el1\n msr daif, %1"
                     : "=&r"(par), "=&r"(daif) : "r"(va));
    return !(par & 1);
}
static inline int g_can_write(uint64_t va)
{
    uint64_t par, daif;
    __asm__ volatile("mrs %1, daif\n msr daifset, #3\n at s1e1w, %2\n isb\n mrs %0, par_el1\n msr daif, %1"
                     : "=&r"(par), "=&r"(daif) : "r"(va));
    return !(par & 1);
}
/* What was written goes to memory and leaves the cache, so the display reads it and a later write
   starts from what the firmware has drawn since. */
static inline void g_flush(uint64_t va, uint32_t n)
{
    for (uint64_t p = va & ~63ULL; p < va + n; p += 64) __asm__ volatile("dc civac, %0" : : "r"(p));
    __asm__ volatile("dsb ish");
}
static inline int g_lock(volatile uint32_t *l) { return !__atomic_exchange_n(l, 1u, __ATOMIC_ACQUIRE); }
#define REC ((volatile struct grec *)GREC_RW)
static inline uint32_t g_fw32(uint64_t a) { return g_can_read(a) ? *(volatile const uint32_t *)a : 0xffffffffu; }
static inline const volatile uint8_t *g_fwmem(uint64_t a) { return (const volatile uint8_t *)a; }
/* the firmware's command queue itself (what the VR task calls for its 0x1d poll): 1 queued, 0 full */
static inline uint32_t g_enqueue(uint32_t cmd, uint32_t len, const void *data, void *cb)
{ return ((uint32_t (*)(uint32_t, uint32_t, const void *, void *))0x40e9eef0UL)(cmd, len, data, cb) & 1u; }
#endif

/* the screen layer as this firmware sets it up: 1024 x 682, two bytes a pixel (Y0 Y1 U V per pair),
   one byte of alpha a pixel in a second plane */
#define SCR_W     1024u
#define SCR_H     682u
#define C_STRIDE  2048u
#define A_STRIDE  1024u
/* the guide's own square of the screen: X0 even, W even */
#define RX0       440
#define RY0       467
#define RW        146
#define RH        146
#define CX        513
#define CY        540
#define HALF      64                    /* the frame's white line is HALF and HALF+1 from the centre */
#define DOT_R     5
#define DOT_MAX   67                    /* the dot stays inside the square */

struct planes { uint8_t *c, *a; uint64_t cv, av; };     /* where to write; the planes' addresses */

static inline void px(const struct planes *p, int x, int y, uint32_t yuv, uint8_t alpha)
{
    uint8_t *q = p->c + (uint32_t)y * C_STRIDE + ((uint32_t)x >> 1) * 4u;
    q[x & 1] = (uint8_t)yuv; q[2] = (uint8_t)(yuv >> 8); q[3] = (uint8_t)(yuv >> 16);
    p->a[(uint32_t)y * A_STRIDE + (uint32_t)x] = alpha;
}
static void fill(const struct planes *p, int x0, int y0, int x1, int y1, uint32_t yuv, uint8_t alpha)
{
    for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) px(p, x, y, yuv, alpha);
}
/* a square outline: lines t thick, the outer edge d from the centre */
static void ring(const struct planes *p, int d, int t, uint32_t yuv)
{
    fill(p, CX - d, CY - d, CX + d, CY - d + t - 1, yuv, 255);
    fill(p, CX - d, CY + d - t + 1, CX + d, CY + d, yuv, 255);
    fill(p, CX - d, CY - d, CX - d + t - 1, CY + d, yuv, 255);
    fill(p, CX + d - t + 1, CY - d, CX + d, CY + d, yuv, 255);
}
#define YUV(y, u, v) ((uint32_t)(y) | (uint32_t)(u) << 8 | (uint32_t)(v) << 16)
#define WHITE  YUV(235, 128, 128)
#define BLACK  YUV(16, 128, 128)
#define GREEN  YUV(145, 54, 34)
#define RED    YUV(81, 90, 240)

static inline int half_width(int dy)        /* a disc of radius 5 */
{
    int a = dy < 0 ? -dy : dy;
    return a <= 2 ? 5 : a == 3 ? 4 : a == 4 ? 3 : 1;
}
static void dot(const struct planes *p, int dx, int dy, uint32_t yuv)
{
    for (int r = -DOT_R; r <= DOT_R; ++r) {
        int h = half_width(r);
        fill(p, CX + dx - h, CY + dy + r, CX + dx + h, CY + dy + r, yuv, 255);
    }
}
static void furniture(const struct planes *p)
{
    ring(p, HALF + 2, 4, BLACK);
    ring(p, HALF + 1, 2, WHITE);
    fill(p, CX - 4, CY, CX + 4, CY, WHITE, 255);            /* a small cross at the centre */
    fill(p, CX, CY - 4, CX, CY + 4, WHITE, 255);
}

/* The planes the display unit at `base` shows, when everything about them is as expected and every
   page the guide writes is mapped writable. 0 when not; st->why says which check. */
static int planes_of(volatile struct gstate *st, uint64_t base, struct planes *out, uint64_t *colour)
{
    if (base != 0x15480000ULL && base != 0x15484000ULL) { st->why = 1; return 0; }
    if (!g_can_read(base + 0x2200) || !g_can_read(base + 0x2600)) { st->why = 2; return 0; }
    if ((g_reg(base + 0x2200) & 7u) != 6u) { st->why = 3; return 0; }
    if (g_reg(base + 0x2204) != (SCR_W | SCR_H << 16) || g_reg(base + 0x2400) != (SCR_W | SCR_H << 16)) { st->why = 4; return 0; }
    if (!(g_reg(base + 0x2640) & 1u) || g_reg(base + 0x2600) != 0u) { st->why = 5; return 0; }
    if ((g_reg(base + 0x2580) & 0xffffu) != C_STRIDE || (g_reg(base + 0x25c0) & 0xffffu) != A_STRIDE) { st->why = 6; return 0; }
    uint64_t cb = g_reg(base + 0x2440) | (uint64_t)(g_reg(base + 0x2444) & 0xfu) << 32;
    uint64_t ab = g_reg(base + 0x2500) | (uint64_t)(g_reg(base + 0x2504) & 0xfu) << 32;
    /* bus addresses: memory is 0x400000000 below them */
    if (cb < 0xe00000000ULL || ab < 0xe00000000ULL || (cb & 3u)) { st->why = 7; return 0; }
    uint64_t cv = cb - 0x400000000ULL, av = ab - 0x400000000ULL;
    int known = 0;
    for (int i = 0; i < 4; ++i) if (st->ok_c[i] == cv && st->ok_a[i] == av) known = 1;
    if (!known) {
        uint64_t c0 = cv + (uint64_t)RY0 * C_STRIDE + RX0 * 2u, c1 = cv + (uint64_t)(RY0 + RH - 1) * C_STRIDE + (RX0 + RW) * 2u - 1u;
        uint64_t a0 = av + (uint64_t)RY0 * A_STRIDE + RX0, a1 = av + (uint64_t)(RY0 + RH - 1) * A_STRIDE + RX0 + RW - 1u;
        for (uint64_t q = c0 & ~0xfffULL; q <= c1; q += 0x1000) if (!g_can_write(q)) { st->why = 8; return 0; }
        for (uint64_t q = a0 & ~0xfffULL; q <= a1; q += 0x1000) if (!g_can_write(q)) { st->why = 9; return 0; }
        uint32_t k = st->flips & 3u;
        st->ok_c[k] = cv; st->ok_a[k] = av;
    }
    out->c = g_mem(cv); out->a = g_mem(av); out->cv = cv; out->av = av; *colour = cv;
    return 1;
}
static void flush_rows(const struct planes *p, int y0, int y1)
{
    for (int y = y0; y <= y1; ++y) {
        g_flush((uint64_t)(uintptr_t)(p->c + (uint32_t)y * C_STRIDE + RX0 * 2u), RW * 2u);
        g_flush((uint64_t)(uintptr_t)(p->a + (uint32_t)y * A_STRIDE + RX0), RW);
    }
}
/* Is the firmware's own picture opaque where the guide goes? Measured in the emulator (2026-12-15): on the
   shooting screen the layer's alpha in the square is 0 but for small items (1 of 25 points, 0x44); in the
   menus it is 255 everywhere. 25 points, none on the frame's lines; in a buffer the guide is already
   in, at most the centre cross and the dot are hit. */
static int covered(const struct planes *p)
{
    int n = 0;
    for (int j = 0; j < 5; ++j) for (int i = 0; i < 5; ++i)
        if (p->a[(uint32_t)(RY0 + 13 + 30 * j) * A_STRIDE + (uint32_t)(RX0 + 13 + 30 * i)] >= 0x80u) ++n;
    return n >= 13;
}
/* how much draw() redraws; see there */
#define DRAW_MOVE  0
#define DRAW_WHOLE 1
#define DRAW_HEAL  2

/* ---- Screen design (HOSHI, gstate.h struct hctl; file made by hoshi_tools/hpack2.py) ----
   At every layer switch the new buffer's alpha is cleared (the firmware's own items go), the design's
   background drawn (rows of pixel-pair segments: Y0 Y1 U V A0 A1; repeated and opaque pairs shorter) and
   then its live fields: text in the design's own glyphs, the exposure-compensation pointer and the
   histogram. Between switches, a field whose value changed is drawn again in the shown buffer (its box
   restored from the background first). Portrait: the fields are laid out upright and turned into the
   buffer; turned right is turned left, 180 degrees. While a design is chosen the guide's frame and dot
   are left out. The camera's values are settings items (C2.01 addresses, found by item diffs in the
   emulator): 0x2101 exposure mode, 0x0205 shutter (Tv x 24), 0x0206 aperture (Av x 24, not yet checked),
   0x0208 ISO (Sv x 24, ISO 100 = 120), 0x0509 Auto ISO, 0x0204 exposure compensation (EV x 6), 0x2427
   frames left. The histogram is the firmware's own, read from its drawing before the buffer is cleared
   (shown only while the firmware's histogram display is on). */
#ifdef GUIDE_HOST
extern uint8_t *g_host_hoshi;
#define HSH_BASE ((uint64_t)(uintptr_t)g_host_hoshi)
uint32_t g_item(uint64_t a, uint32_t bytes);
#else
#define HSH_BASE HOSHI_RW
static inline uint32_t g_item(uint64_t a, uint32_t bytes)
{
    if (!g_can_read(a) || !g_can_read(a + bytes - 1u)) return 0xdeadbeefu;
    const volatile uint8_t *q = (const volatile uint8_t *)(uintptr_t)a;
    return bytes == 1u ? q[0] : bytes == 2u ? (uint32_t)q[0] | (uint32_t)q[1] << 8
         : (uint32_t)q[0] | (uint32_t)q[1] << 8 | (uint32_t)q[2] << 16 | (uint32_t)q[3] << 24;
}
#endif
#define HCTL ((volatile struct hctl *)(uintptr_t)HSH_BASE)
#define HLOGP ((volatile struct hlog *)(uintptr_t)(HSH_BASE + HOSHI_LOG))
#define IT_EC       0xa03f09400ULL
#define IT_TV       0xa03f09404ULL
#define IT_AV       0xa03f09408ULL
#define IT_ISO      0xa03f09410ULL
#define IT_ISOAUTO  0xa03f09d14ULL
#define IT_MODE     0xa03f21038ULL     /* 0x2023: the mode in effect, 29 P 30 S 31 A 32 M (also in U1..U3; 0x2101 is the dial) */
#define IT_FRAMES   0xa03f214acULL
#define IT_SHOOTING 0xa03f28edcULL     /* 0x4001 (1 byte): 1 while the shooting screen shows, 0 in menus (emulator, item log) */
#define HB_MODE 1
#define HB_TV 2
#define HB_AV 3
#define HB_ISO 4
#define HB_ISOAUTO 5
#define HB_EC 6
#define HB_FRAMES 7
#define HF_TEXT 1
#define HF_ECPTR 2
#define HF_HIST 3
static inline uint32_t h_rd16(const volatile uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static inline uint32_t h_rd32(const volatile uint8_t *p) { return h_rd16(p) | h_rd16(p + 2) << 16; }
static inline int32_t h_s16(const volatile uint8_t *p) { return (int16_t)h_rd16(p); }
struct hscene {
    const volatile uint8_t *f, *rows, *samples, *fields;
    uint32_t len, rlen, nfield, scene, nfont, off_font, nglyph, off_glyph;
    int rot, orient;
};
/* The design chosen now, or 0 when none (or anything about the memory or the file is not as expected). */
static int hoshi_scene(struct hscene *s)
{
    uint64_t b = HSH_BASE;
    if (!g_can_read(b) || !g_can_read(b + HOSHI_BYTES - 1u) || !g_can_write(b)) return 0;
    volatile struct hctl *h = HCTL;
    if (h->magic != HCTL_MAGIC || h->loaded != 1u || h->scene == 0u || h->scene > 5u) return 0;
    const volatile uint8_t *f = (const volatile uint8_t *)(uintptr_t)(b + HOSHI_DATA);
    uint32_t len = h_rd32(f + 12);
    if (h_rd32(f) != HFILE_MAGIC || h_rd32(f + 4) != HFILE_VERSION || h_rd32(f + 8) != HOSHI_SCENES || len != h->len
        || len > HOSHI_LOG - HOSHI_DATA) { h->why = 1; return 0; }
    uint32_t nf = h_rd32(f + 28), off_field = h_rd32(f + 32), nfont = h_rd32(f + 36), off_font = h_rd32(f + 40);
    uint32_t ngl = h_rd32(f + 44), off_glyph = h_rd32(f + 48);
    if (nf > 256u || off_field > len || nf * 32u > len - off_field || nfont > 32u || off_font > len || nfont * 16u > len - off_font
        || ngl > 4096u || off_glyph > len || ngl * 12u > len - off_glyph) { h->why = 4; return 0; }
    uint32_t idx = h->scene >= 4u ? 3u : h->scene - 1u;
    const volatile uint8_t *e = f + 64u + 160u * idx;
    uint32_t off = h_rd32(e + 16), dl = h_rd32(e + 20), ff = h_rd16(e + 30), fn = h_rd16(e + 32);
    if (h_rd32(e + 24) != SCR_H || off < 64u + 160u * HOSHI_SCENES || dl < 4u * SCR_H || off > len || dl > len - off
        || ff + fn > nf || fn > HOSHI_FIELDS) { h->why = 2; return 0; }
    s->f = f; s->len = len; s->rows = f + off; s->rlen = dl; s->samples = e + 36; s->fields = f + off_field + 32u * ff; s->nfield = fn;
    s->nfont = nfont; s->off_font = off_font; s->nglyph = ngl; s->off_glyph = off_glyph;
    s->scene = h->scene; s->orient = h_rd16(e + 28) == 1u; s->rot = h->scene == 5u;
    return 1;
}
/* Every page of both planes writable? Checked once per buffer. */
static int hoshi_writable(volatile struct hctl *h, const struct planes *p)
{
    uint64_t cv = p->cv, av = p->av;
    for (int i = 0; i < 4; ++i) if (h->full_c[i] == cv && h->full_a[i] == av) return 1;
    for (uint64_t q = cv & ~0xfffULL; q < cv + (uint64_t)C_STRIDE * SCR_H; q += 0x1000) if (!g_can_write(q)) return 0;
    if (!g_can_write(cv + (uint64_t)C_STRIDE * SCR_H - 1u)) return 0;
    for (uint64_t q = av & ~0xfffULL; q < av + (uint64_t)A_STRIDE * SCR_H; q += 0x1000) if (!g_can_write(q)) return 0;
    if (!g_can_write(av + (uint64_t)A_STRIDE * SCR_H - 1u)) return 0;
    uint32_t k = h->draws & 3u;
    h->full_c[k] = cv; h->full_a[k] = av;
    return 1;
}
/* The firmware's own picture opaque where the design is clear: a menu. Same rule as covered(). */
static int hoshi_covered(const struct planes *p, const struct hscene *s)
{
    int n = 0;
    for (int i = 0; i < 25; ++i) {
        uint32_t x = h_rd16(s->samples + 4 * i), y = h_rd16(s->samples + 4 * i + 2);
        if (x >= SCR_W || y >= SCR_H) return 1;
        if (s->rot) { x = SCR_W - 1u - x; y = SCR_H - 1u - y; }
        if (p->a[y * A_STRIDE + x] >= 0x80u) ++n;
    }
    return n >= 13;
}
/* The background's rows y0..y1-1, pixel pairs inside x0..x1-1 (x0, x1 even). 0 when a row does not fit its bounds. */
static int hoshi_blit(const struct planes *p, const struct hscene *s, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1)
{
    for (uint32_t y = y0; y < y1; ++y) {
        uint32_t r = s->rot ? SCR_H - 1u - y : y;
        uint32_t o = h_rd32(s->rows + 4u * r);
        if (o > s->rlen - 2u) return 0;
        uint32_t nseg = h_rd16(s->rows + o); o += 2u;
        uint8_t *crow = p->c + y * C_STRIDE, *arow = p->a + y * A_STRIDE;
        for (uint32_t k = 0; k < nseg; ++k) {
            if (o > s->rlen - 4u) return 0;
            uint32_t x = h_rd16(s->rows + o), cnt = h_rd16(s->rows + o + 2u); o += 4u;
            uint32_t rep = cnt & 0x8000u, opq = cnt & 0x4000u; cnt &= 0x3fffu;
            uint32_t step = rep ? 0u : opq ? 4u : 6u, need = rep ? 6u : step * cnt;
            if ((x & 1u) || x + 2u * cnt > SCR_W || need > s->rlen - o) return 0;
            for (uint32_t i = 0; i < cnt; ++i) {
                uint32_t sx = x + 2u * i, dx = s->rot ? SCR_W - 2u - sx : sx;
                if (dx < x0 || dx >= x1) continue;
                const volatile uint8_t *q = s->rows + o + step * i;
                uint8_t ya = q[0], yb = q[1], aa = opq ? 255u : q[4], ab = opq ? 255u : q[5];
                if (s->rot) { uint8_t t = ya; ya = yb; yb = t; t = aa; aa = ab; ab = t; }
                uint8_t *c = crow + dx * 2u;
                c[0] = ya; c[1] = yb; c[2] = q[2]; c[3] = q[3];
                arow[dx] = aa; arow[dx + 1u] = ab;
            }
            o += need;
        }
    }
    return 1;
}
/* An upright design pixel into the buffer: 0 when outside. */
static inline int h_map(const struct hscene *s, int u, int v, uint32_t *bx, uint32_t *by)
{
    int x, y;
    if (!s->orient) { x = u + 32; y = v + 21; }
    else if (!s->rot) { x = 959 - v + 32; y = u + 21; }
    else { x = v + 32; y = 639 - u + 21; }
    if (x < 0 || y < 0 || x >= (int)SCR_W || y >= (int)SCR_H) return 0;
    *bx = (uint32_t)x; *by = (uint32_t)y; return 1;
}
/* An upright design box into a buffer rectangle (x even-aligned outward), clipped to the screen. */
static int h_rect(const struct hscene *s, int x, int y, int w, int hh, uint32_t r[4])
{
    int x0, y0, x1, y1;
    if (!s->orient) { x0 = x + 32; y0 = y + 21; x1 = x0 + w; y1 = y0 + hh; }
    else if (!s->rot) { x0 = 960 - y - hh + 32; x1 = 960 - y + 32; y0 = x + 21; y1 = x + w + 21; }
    else { x0 = y + 32; x1 = y + hh + 32; y0 = 640 - x - w + 21; y1 = 640 - x + 21; }
    x0 &= ~1; x1 = (x1 + 1) & ~1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > (int)SCR_W) x1 = SCR_W;
    if (y1 > (int)SCR_H) y1 = SCR_H;
    if (x0 >= x1 || y0 >= y1) return 0;
    r[0] = (uint32_t)x0; r[1] = (uint32_t)y0; r[2] = (uint32_t)x1; r[3] = (uint32_t)y1;
    return 1;
}
/* One pixel of a colour (Y U V, opacity) at coverage 0..255 over what the layer has there. */
static void h_put(const struct planes *p, uint32_t bx, uint32_t by, const uint8_t col[4], uint32_t cov)
{
    uint32_t a = cov * col[3] / 255u;
    if (!a) return;
    uint8_t *ap = p->a + by * A_STRIDE + bx, *cp = p->c + by * C_STRIDE + (bx & ~1u) * 2u;
    uint32_t ao = *ap, other = p->a[by * A_STRIDE + (bx ^ 1u)];
    uint32_t an = a + ao * (255u - a) / 255u, wt = a * 255u / an;
    cp[bx & 1u] = (uint8_t)((col[0] * wt + cp[bx & 1u] * (255u - wt) + 127u) / 255u);
    if (!ao && !other) { cp[2] = col[1]; cp[3] = col[2]; }
    else { uint32_t wc = wt / 2u; cp[2] = (uint8_t)((col[1] * wc + cp[2] * (255u - wc) + 127u) / 255u); cp[3] = (uint8_t)((col[2] * wc + cp[3] * (255u - wc) + 127u) / 255u); }
    *ap = (uint8_t)an;
}
/* A glyph of font k (0x7f = U+2212). */
struct hglyph { uint32_t adv, w, h; int x0, y0; const volatile uint8_t *data; };
static int h_glyph(const struct hscene *s, uint32_t k, uint32_t ch, struct hglyph *g)
{
    if (k >= s->nfont) return 0;
    const volatile uint8_t *fr = s->f + s->off_font + 16u * k;
    uint32_t first = h_rd16(fr + 4), n = h_rd16(fr + 6);
    if (first + n > s->nglyph) return 0;
    for (uint32_t i = first; i < first + n; ++i) {
        const volatile uint8_t *ge = s->f + s->off_glyph + 12u * i;
        if (h_rd16(ge) != ch) continue;
        g->adv = h_rd16(ge + 2); g->x0 = (int8_t)ge[4]; g->y0 = (int8_t)ge[5]; g->w = ge[6]; g->h = ge[7];
        uint32_t d = h_rd32(ge + 8);
        if (d > s->len || ((g->w + 1u) / 2u) * g->h > s->len - d) return 0;
        g->data = s->f + d;
        return 1;
    }
    return 0;
}
static void h_text(const struct planes *p, const struct hscene *s, const volatile uint8_t *fr, const char *str)
{
    uint32_t k = fr[2], anchor = fr[3], total = 0;
    uint8_t col[4] = {fr[12], fr[13], fr[14], fr[15]};
    int bx = h_s16(fr + 18), by = h_s16(fr + 20), bw = (int)h_rd16(fr + 22), bh = (int)h_rd16(fr + 24);
    struct hglyph g;
    for (const char *c = str; *c; ++c) if (h_glyph(s, k, (uint8_t)*c, &g)) total += g.adv;
    int pen = h_s16(fr + 4) * 64 - (int)(anchor == 1u ? total / 2u : anchor == 2u ? total : 0u), base = h_s16(fr + 6);
    for (const char *c = str; *c; ++c) {
        if (!h_glyph(s, k, (uint8_t)*c, &g)) continue;
        int gx = (pen + 32) / 64 + g.x0, gy = base + g.y0;
        for (uint32_t j = 0; j < g.h; ++j)
            for (uint32_t i = 0; i < g.w; ++i) {
                uint32_t cov = (g.data[j * ((g.w + 1u) / 2u) + i / 2u] >> (4u * (i & 1u))) & 15u;
                int u = gx + (int)i, v = gy + (int)j; uint32_t X, Y;
                if (!cov || u < bx || v < by || u >= bx + bw || v >= by + bh || !h_map(s, u, v, &X, &Y)) continue;
                h_put(p, X, Y, col, cov * 17u);
            }
        pen += (int)g.adv;
    }
}
static void h_fill(const struct planes *p, const struct hscene *s, int x, int y, int w, int hh, const uint8_t col[4])
{
    for (int v = y; v < y + hh; ++v)
        for (int u = x; u < x + w; ++u) { uint32_t X, Y; if (h_map(s, u, v, &X, &Y)) h_put(p, X, Y, col, 255u); }
}
/* a rounded box (corner radius r): pixel centres inside, in half pixels */
static void h_round(const struct planes *p, const struct hscene *s, int x, int y, int w, int hh, int r, const uint8_t col[4])
{
    for (int v = y; v < y + hh; ++v)
        for (int u = x; u < x + w; ++u) {
            int px = 2 * u + 1, py = 2 * v + 1;
            int cx = px < 2 * (x + r) ? 2 * (x + r) : px > 2 * (x + w - r) ? 2 * (x + w - r) : px;
            int cy = py < 2 * (y + r) ? 2 * (y + r) : py > 2 * (y + hh - r) ? 2 * (y + hh - r) : py;
            uint32_t X, Y;
            if ((px - cx) * (px - cx) + (py - cy) * (py - cy) <= 4 * r * r && h_map(s, u, v, &X, &Y)) h_put(p, X, Y, col, 255u);
        }
}
/* Text for a binding; returns the value it came from (the field's key). */
static const char h_tv3[58][8] = {"30\"","25\"","20\"","15\"","13\"","10\"","8\"","6\"","5\"","4\"","3\"","2.5\"","2\"","1.6\"","1.3\"","1\"",
    "1/1.3","1/1.6","1/2","1/2.5","1/3","1/4","1/5","1/6","1/8","1/10","1/13","1/15","1/20","1/25","1/30","1/40","1/50","1/60","1/80","1/100",
    "1/125","1/160","1/200","1/250","1/320","1/400","1/500","1/640","1/800","1/1000","1/1250","1/1600","1/2000","1/2500","1/3200","1/4000",
    "1/5000","1/6400","1/8000","1/10000","1/13000","1/16000"};
static const char h_tv2[39][8] = {"30\"","20\"","15\"","10\"","8\"","6\"","4\"","3\"","2\"","1.5\"","1\"","1/1.5","1/2","1/3","1/4","1/6","1/8",
    "1/10","1/15","1/20","1/30","1/45","1/60","1/90","1/125","1/180","1/250","1/350","1/500","1/750","1/1000","1/1500","1/2000","1/3000",
    "1/4000","1/6000","1/8000","1/12000","1/16000"};
static const char h_av3[40][4] = {"1","1.1","1.2","1.4","1.6","1.8","2","2.2","2.5","2.8","3.2","3.5","4","4.5","5","5.6","6.3","7.1","8","9",
    "10","11","13","14","16","18","20","22","25","29","32","36","40","45","51","57","64","72","81","90"};
static const char h_av2[27][4] = {"1","1.2","1.4","1.7","2","2.4","2.8","3.3","4","4.8","5.6","6.7","8","9.5","11","13","16","19","22","27",
    "32","38","45","54","64","76","90"};
static const char h_iso3[37][8] = {"Lo 1.0","Lo 0.7","Lo 0.3","100","125","160","200","250","320","400","500","640","800","1000","1250",
    "1600","2000","2500","3200","4000","5000","6400","8000","10000","12800","16000","20000","25600","32000","40000","51200","64000",
    "Hi 0.3","Hi 0.7","Hi 1.0","Hi 1.3","Hi 1.7"};
static const char h_iso2[24][8] = {"Lo 1.0","Lo 0.5","100","140","200","280","400","560","800","1100","1600","2200","3200","4500","6400",
    "9000","12800","18000","25600","36000","51200","Hi 0.5","Hi 1.0","Hi 1.5"};
static char *h_cpy(char *o, const char *s, uint32_t max) { for (uint32_t i = 0; i < max && s[i]; ++i) *o++ = s[i]; return o; }
static char *h_dec(char *o, uint32_t v) { char t[10]; int n = 0; do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v); while (n) *o++ = t[--n]; return o; }
static uint32_t h_fmt(uint32_t bind, char *o)
{
    char *s = o; uint32_t v = 0;
    if (bind == HB_MODE) { v = g_item(IT_MODE, 4); *o++ = v == 29u ? 'P' : v == 30u ? 'S' : v == 31u ? 'A' : v == 32u ? 'M' : '-'; }
    else if (bind == HB_TV) {
        int32_t t = (int32_t)(v = g_item(IT_TV, 4));
        if (t >= -120 && t <= 336 && (t + 120) % 8 == 0) o = h_cpy(o, h_tv3[(t + 120) / 8], 8);
        else if (t >= -120 && t <= 336 && (t + 120) % 12 == 0) o = h_cpy(o, h_tv2[(t + 120) / 12], 8);
        else { *o++ = '-'; *o++ = '-'; }
    } else if (bind == HB_AV) {
        int32_t t = (int32_t)(v = g_item(IT_AV, 4));
        *o++ = 'F';
        if (t >= 0 && t <= 312 && t % 8 == 0) o = h_cpy(o, h_av3[t / 8], 4);
        else if (t >= 0 && t <= 312 && t % 12 == 0) o = h_cpy(o, h_av2[t / 12], 4);
        else { *o++ = '-'; *o++ = '-'; }
    } else if (bind == HB_ISO) {
        int32_t t = (int32_t)(v = g_item(IT_ISO, 4));
        if (t >= 96 && t <= 384 && (t - 96) % 8 == 0) o = h_cpy(o, h_iso3[(t - 96) / 8], 8);
        else if (t >= 96 && t <= 372 && (t - 96) % 12 == 0) o = h_cpy(o, h_iso2[(t - 96) / 12], 8);
        else { *o++ = '-'; *o++ = '-'; }
    } else if (bind == HB_ISOAUTO) { v = g_item(IT_ISOAUTO, 4); if (v == 1u) o = h_cpy(o, "AUTO", 4); }
    else if (bind == HB_EC) {
        int32_t t = (int32_t)(v = g_item(IT_EC, 4));
        if (t < -30 || t > 30) { *o++ = '-'; *o++ = '-'; }
        else {
            uint32_t a = (uint32_t)(t < 0 ? -t : t);
            if (t) *o++ = t < 0 ? 0x7f : '+';
            o = h_dec(o, a / 6u); *o++ = '.'; *o++ = "023578"[a % 6u];
        }
    } else if (bind == HB_FRAMES) {
        v = g_item(IT_FRAMES, 4);
        if (v == 0xdeadbeefu || v > 9999999u) { *o++ = '-'; *o++ = '-'; }
        else if (v < 1000u) o = h_dec(o, v);
        else if (v < 10000u) { o = h_dec(o, v / 1000u); *o++ = '.'; o = h_dec(o, v / 100u % 10u); *o++ = 'k'; }
        else { o = h_dec(o, v / 1000u); *o++ = 'k'; }
    }
    *o = 0;
    uint32_t key = v * 2654435761u ^ bind;
    for (; *s; ++s) key = key * 31u + (uint8_t)*s;
    return key;
}
/* The firmware's histogram, read from its drawing in a buffer it has just finished (before it is cleared):
   inner area x 666..889, y 364..475 on the 1024 x 682 layer (C2.01, emulator), white bars on a dark,
   half see-through ground. It counts only when that ground fills the top row. */
#define FH_X0 666u
#define FH_X1 890u
#define FH_Y0 364u
#define FH_Y1 476u
static void hoshi_scrape(volatile struct hctl *h, const struct planes *p, uint64_t now)
{
    uint32_t ground = 0;
    h->hist_reads++;
    for (uint32_t x = FH_X0; x < FH_X1; x += 4u) {
        uint32_t a = p->a[FH_Y0 * A_STRIDE + x], y = p->c[FH_Y0 * C_STRIDE + (x & ~1u) * 2u + (x & 1u)];
        if (a >= 40u && a <= 230u && y < 64u) ++ground;
    }
    if (ground < 48u) { h->hist_bad++; return; }
    for (uint32_t i = 0; i < 96u; ++i) {
        uint32_t c0 = FH_X0 + i * (FH_X1 - FH_X0) / 96u, c1 = FH_X0 + (i + 1u) * (FH_X1 - FH_X0) / 96u, best = 0;
        for (uint32_t x = c0; x < c1; ++x)
            for (uint32_t y = FH_Y0; y < FH_Y1; ++y) {
                uint32_t a = p->a[y * A_STRIDE + x], l = p->c[y * C_STRIDE + (x & ~1u) * 2u + (x & 1u)];
                if (a >= 200u && l >= 150u) { if (FH_Y1 - y > best) best = FH_Y1 - y; break; }
            }
        h->hist[i] = (uint8_t)((best * 57u + (FH_Y1 - FH_Y0) / 2u) / (FH_Y1 - FH_Y0));
    }
    h->hist_t = now; h->hist_ok = 1;
}
/* The fields; all = 0: only those whose value changed, each box restored from the background first. */
static void hoshi_fields(volatile struct hctl *h, const struct planes *p, const struct hscene *s, int all, uint64_t now, uint64_t frq)
{
    if (h->key_scene != s->scene) all = 1;
    for (uint32_t k = 0; k < s->nfield; ++k) {
        const volatile uint8_t *fr = s->fields + 32u * k;
        uint32_t kind = fr[0], key; char str[16];
        int32_t ecv = 0;
        int fresh = h->hist_ok && now - h->hist_t < 2u * frq;
        if (kind == HF_TEXT) key = h_fmt(fr[1], str);
        else if (kind == HF_ECPTR) { ecv = (int32_t)g_item(IT_EC, 4); key = (uint32_t)ecv; }
        else if (kind == HF_HIST) { key = fresh ? 1u : 0u; for (uint32_t i = 0; i < 96u; ++i) key = key * 33u + h->hist[i] * (uint32_t)fresh; }
        else continue;
        if (!all && key == h->key[k]) continue;
        uint32_t r[4];
        if (!h_rect(s, h_s16(fr + 18), h_s16(fr + 20), (int)h_rd16(fr + 22), (int)h_rd16(fr + 24), r)) continue;
        if (!all) {
            for (uint32_t y = r[1]; y < r[3]; ++y) for (uint32_t x = r[0]; x < r[2]; ++x) p->a[y * A_STRIDE + x] = 0;
            if (!hoshi_blit(p, s, r[0], r[1], r[2], r[3])) h->why = 3;
            h->refreshes++;
        }
        uint8_t col[4] = {fr[12], fr[13], fr[14], fr[15]};
        if (kind == HF_TEXT) {
            uint32_t badge = h_rd16(fr + 16);             /* radius << 8 | opacity: a box under the text while it shows */
            if ((badge & 0xffu) && str[0]) {
                uint8_t bc[4] = {fr[12], fr[13], fr[14], (uint8_t)(badge & 0xffu)};
                h_round(p, s, h_s16(fr + 18), h_s16(fr + 20), (int)h_rd16(fr + 22), (int)h_rd16(fr + 24), (int)(badge >> 8), bc);
            }
            h_text(p, s, fr, str);
        }
        else if (kind == HF_ECPTR) {
            if (ecv > 18) ecv = 18;
            if (ecv < -18) ecv = -18;
            int w = (int)h_rd16(fr + 8);
            h_fill(p, s, h_s16(fr + 16) - w / 2 + 6 * ecv, h_s16(fr + 6), w, (int)h_rd16(fr + 10), col);
        } else if (fresh)
            for (uint32_t i = 0; i < 96u; ++i)
                h_fill(p, s, h_s16(fr + 4) + 2 * (int)i, h_s16(fr + 6) + 57 - h->hist[i], 2, h->hist[i], col);
        if (!all) {
            g_flush((uint64_t)(uintptr_t)(p->a + r[1] * A_STRIDE), (r[3] - r[1]) * A_STRIDE);
            g_flush((uint64_t)(uintptr_t)(p->c + r[1] * C_STRIDE), (r[3] - r[1]) * C_STRIDE);
        }
        h->key[k] = key;
    }
    h->key_scene = s->scene;
}
/* The whole design into a fresh buffer: the firmware's items go (alpha 0), the design comes. */
static void hoshi_whole(volatile struct hctl *h, const struct planes *p, const struct hscene *s, uint64_t now, uint64_t frq)
{
    uint64_t t0 = g_now();
    for (uint32_t y = 0; y < SCR_H; ++y) {
        uint64_t *a = (uint64_t *)(void *)(p->a + y * A_STRIDE);
        for (uint32_t x = 0; x < SCR_W / 8u; ++x) a[x] = 0;
    }
    if (!hoshi_blit(p, s, 0, 0, SCR_W, SCR_H)) h->why = 3;
    hoshi_fields(h, p, s, 1, now, frq);
    g_flush((uint64_t)(uintptr_t)p->a, A_STRIDE * SCR_H);
    g_flush((uint64_t)(uintptr_t)p->c, C_STRIDE * SCR_H);
    uint32_t t = (uint32_t)(g_now() - t0);
    h->t_draw = t; if (t > h->t_max) h->t_max = t;
    h->draws++;
}
/* The design in place of the guide; 1 when it took over this call. */
static int hoshi_draw(volatile struct gstate *st, const struct planes *p, uint64_t colour, int whole)
{
    struct hscene s;
    if (!hoshi_scene(&s)) return 0;
    volatile struct hctl *h = HCTL;
    uint64_t now = g_now();
    /* only over live view: the unit's live-view plane (+0x100) reads 3 while it runs, 2 stopped (menus,
       playback, the plugin's own pages); the guide's frame stays left out there too */
    uint64_t lv = st->base + 0x100u;
    if (!g_can_read(lv) || (g_reg(lv) & 3u) != 3u || g_item(IT_SHOOTING, 1) != 1u) {
        h->no_lv++; if (st->drawn_buf == colour) st->drawn_buf = 0; st->dirty = 0; return 1;
    }
    if (!hoshi_writable(h, p)) { h->refused++; return 1; }
    if (whole != DRAW_WHOLE && st->drawn_buf == colour) {           /* the shown buffer is ours: changed values only */
        hoshi_fields(h, p, &s, 0, now, st->frq);
        st->dirty = 0; return 1;
    }
    if (hoshi_covered(p, &s)) { h->covered++; st->covered_buf = colour; if (st->drawn_buf == colour) st->drawn_buf = 0; st->dirty = 0; return 1; }
    st->covered_buf = 0;
    hoshi_scrape(h, p, now);
    hoshi_whole(h, p, &s, now, st->frq);
    st->drawn_buf = colour; st->dirty = 0;
    return 1;
}
static int hoshi_on(void)
{
    uint64_t b = HSH_BASE;
    if (!g_can_read(b)) return 0;
    volatile struct hctl *h = HCTL;
    return h->magic == HCTL_MAGIC && h->loaded == 1u && h->scene >= 1u && h->scene <= 5u;
}
/* The item-change log: 512 items per report (every item about 3 times a second), changes into the ring. */
static void hlog_push(volatile struct hlog *L, uint32_t idx, uint32_t kind, uint32_t v, uint32_t t)
{
    uint32_t i = L->head % HLOG_RING;
    L->ring[i].idx = (uint16_t)idx; L->ring[i].kind = (uint16_t)kind; L->ring[i].value = v; L->ring[i].t_ms = t;
    L->head = (i + 1u) % HLOG_RING; L->total++;
}
static void hlog_tick(uint64_t now, uint64_t frq)
{
    uint64_t b = HSH_BASE + HOSHI_LOG;
    if (!g_can_read(b) || !g_can_write(b) || !g_can_read(b + sizeof(struct hlog) - 1u)) return;
    volatile struct hlog *L = HLOGP;
    if (L->magic != HLOG_MAGIC || !L->n_items || L->n_items > HLOG_ITEMS) return;
    uint32_t n = L->n_items, i = L->next < n ? L->next : 0u, t = (uint32_t)(now * 1000u / frq);
    for (uint32_t k = 0; k < 512u; ++k) {
        uint32_t e = L->list[i], bytes = e >> 24;
        uint32_t v = g_item(HLOG_BASE + (e & 0xffffffu), bytes == 1u || bytes == 2u ? bytes : 4u);
        if (L->seeded && v != L->snap[i]) hlog_push(L, i, 0, v, t);
        L->snap[i] = v;
        if (++i >= n) { i = 0; L->seeded = 1; L->passes++; }
    }
    L->next = i;
}
static void hlog_mark(uint32_t kind, uint64_t frq)
{
    uint64_t b = HSH_BASE + HOSHI_LOG;
    if (!g_can_read(b) || !g_can_write(b)) return;
    volatile struct hlog *L = HLOGP;
    if (L->magic == HLOG_MAGIC && L->seeded) hlog_push(L, 0xffffu, kind, 0, (uint32_t)(g_now() * 1000u / frq));
}

/* Draw the guide in the buffer the unit shows (or is about to show).
   DRAW_WHOLE: the buffer is fresh from the firmware, so the square is cleared first.
   DRAW_MOVE:  the dot moved; in the buffer drawn last only the old dot is taken out.
   DRAW_HEAL:  nothing, unless the unit shows a buffer the guide is not in (a layer switch that did not
               come past c_flip, or none since the guide was turned on). */
static void draw(volatile struct gstate *st, uint64_t base, int whole)
{
    struct planes p; uint64_t colour;
    if (!g_lock(&st->lock)) { st->busy++; st->dirty = 1; return; }
    if (!planes_of(st, base, &p, &colour)) { st->refused++; st->lock = 0; return; }
    if (hoshi_draw(st, &p, colour, whole)) { st->lock = 0; return; }
    if (!whole && st->covered_buf == colour) { st->lock = 0; return; }   /* a menu's buffer: not until the firmware has drawn it anew */
    if (whole == DRAW_HEAL) {
        if (st->drawn_buf == colour) { st->lock = 0; return; }
        st->healed++;
    }
    if ((whole || st->drawn_buf != colour) && covered(&p)) {              /* a menu or another full picture: the guide stays out of it */
        st->covered_buf = colour; if (st->drawn_buf == colour) st->drawn_buf = 0; st->dirty = 0; st->lock = 0; return;
    }
    st->covered_buf = 0;
    int dx = st->dot_x, dy = st->dot_y;
    int inside = st->img_x <= G_LIMIT_PX && st->img_x >= -G_LIMIT_PX && st->img_y <= G_LIMIT_PX && st->img_y >= -G_LIMIT_PX;
    if (whole || st->drawn_buf != colour) {
        for (int y = RY0; y < RY0 + RH; ++y) {
            uint8_t *a = p.a + (uint32_t)y * A_STRIDE + RX0;
            for (int x = 0; x < RW; ++x) a[x] = 0;
        }
    } else {
        int ox = st->drawn_x, oy = st->drawn_y;
        fill(&p, CX + ox - DOT_R, CY + oy - DOT_R, CX + ox + DOT_R, CY + oy + DOT_R, BLACK, 0);
    }
    furniture(&p);
    dot(&p, dx, dy, inside ? GREEN : RED);
    flush_rows(&p, RY0, RY0 + RH - 1);
    st->drawn_buf = colour; st->drawn_x = dx; st->drawn_y = dy;
    st->dirty = 0; st->draws++;
    st->lock = 0;
}
static inline int alive(volatile struct gstate *st) { return st->magic == GSTATE_MAGIC && st->on == 1u && st->frq; }
static inline int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* Note what the rear monitor's display unit is set to: kind 0 when one of the mode registers changed
   since the last note, otherwise always. Reads only; the unit is the one the guide draws on. */
static void diag(volatile struct gstate *st, uint32_t kind, uint64_t now, uint32_t caller)
{
    const uint64_t base = 0x15484000ULL;
    if (!g_can_read(base + 0x100) || !g_can_read(base + 0x1200) || !g_can_read(base + 0x2200) || !g_can_read(base + 0x3100)) return;
    volatile struct gdiag *d = (volatile struct gdiag *)((volatile uint8_t *)st + GDIAG_OFF);
    uint32_t r1200 = g_reg(base + 0x1200), r100 = g_reg(base + 0x100), r15cc = g_reg(base + 0x2100);     /* the screen layer's plane, running or not */
    uint32_t r2200 = g_reg(base + 0x2200), r2640 = g_reg(base + 0x2640);
    volatile struct gdiag_e *e;
    if (!kind) {
        if (d->seen && d->last[0] == r1200 && d->last[1] == r100 && d->last[2] == r15cc && d->last[3] == r2200 && d->last[4] == r2640) return;
        d->seen = 1; d->last[0] = r1200; d->last[1] = r100; d->last[2] = r15cc; d->last[3] = r2200; d->last[4] = r2640;
        e = &d->change[d->n_change % GDIAG_CHANGES]; d->n_change++;
    } else { e = &d->burst[d->n_burst % GDIAG_BURSTS]; d->n_burst++; }
    e->t_ms = (uint32_t)(now * 1000u / st->frq); e->cmds = st->cmds;
    e->kind_shots = kind | st->shots << 8;
    e->draws = st->draws; e->flips = st->flips; e->refused_why = st->refused | st->why << 24; e->drawn_lo = kind >= 4u ? caller : (uint32_t)st->drawn_buf;
    e->r1200 = r1200; e->r100 = r100; e->r15cc = r15cc; e->r2200 = r2200; e->r2640 = r2640;
    e->r2440 = g_reg(base + 0x2440); e->r2500 = g_reg(base + 0x2500);
    e->r14cc = g_reg(base + 0x3100); e->r2644 = g_reg(base + 0x2644);
}

void c_shot(void)
{
    volatile struct gstate *st = ST;
    if (!alive(st)) return;
    uint64_t now = g_now();
    st->cmds++;
    hlog_mark(1, st->frq);                                       /* a shot, for the item log */
    volatile struct gdiag *d = (volatile struct gdiag *)((volatile uint8_t *)st + GDIAG_OFF);
    if (st->shots == 1 && d->lx_blank && !d->lx_end && now - st->last_shot > st->frq * 3u / 10u) {
        d->lx_end = 1; d->lx_t_end = now;                       /* the second command of one long exposure: its end */
        diag(st, 10, now, 0);
        return;
    }
    if (!st->shots || now - st->last_shot > st->frq || d->lx_end) {   /* a new burst */
        st->burst_t0 = now; st->shots = 0; st->bursts++;
        st->have_prev = 0; st->sum_a = 0; st->sum_b = 0;
        st->img_x = st->img_y = 0; st->max_x = st->max_y = 0; st->dot_x = st->dot_y = 0;
        st->log_n = 0;
        for (uint32_t i = 0; i < GTRACE_PRE; ++i) { d->mute_before[i][0] = d->mute_run[i][0]; d->mute_before[i][1] = d->mute_run[i][1]; }
        for (uint32_t i = 0; i < GTRACE_CPRE; ++i) d->cmd_before[i] = d->cmd_run[i];
        d->mute_post = 0; d->cmd_post = 0; d->lx_end = 0; d->lx_reports = 0; d->lx_logged = 0; d->lx_kept = 0; d->lx_pos = 0;
    }
    st->last_shot = now; st->shots++;
    st->expect = 1;
    d->ended = 0;
    diag(st, 0, now, 0);
    if (st->shots == 1) diag(st, 1, now, 0);
    if (st->shots == 6) diag(st, 2, now, 0);
}

/* The display task switches the rear monitor off (0x402dd768) and on again (0x402de9d8). Both calls are
   always noted with their callers, the switch-off also with its request's code and callback.

   Measured on the camera (2026-12-16): a pixel-shift burst asks for the switch-off through the message
   handler at 0x402db294 (return address 0x402db29c), 73 ms BEFORE its first exposure command, and for
   the switch-on through 0x402da980 after the last one. The function asks a worker task to stop the
   output and power the panel down.

   With the test switched on in the menu, a switch-off from that handler while pixel-shift shooting is
   set (settings item 0600) is left out as a whole, so that neither the hardware nor the firmware's own
   record of the monitor changes. What the worker would have told the requester is told here: the
   request's own callback (as at 0x402d1f24) and the two "switch-off started / done" flags (as
   0x402dd604 sets them).

   What comes after the burst must run in full. Leaving the switch-on out too (sixth build) left the
   screen dark; running the switch-off late, just before the switch-on (seventh build), did as well:
   the handler that calls the switch-on (0x402da66c) sets the display unit up first and expects the
   monitor to be off by then. So the switch-off that was left out is now run when that handler is
   entered: the firmware's own function, the wait for its "done" flag as the handler at 0x402db2a4
   waits, and a pause for the panel's supply. From there the sequence is the stock one. The switch-on
   keeps the late switch-off as a fallback. The switch stays on (the first builds allowed one burst
   per switching on). */
#define FOFF_FROM_HANDLER 0x402db29cUL
#define ITEM_PIXEL_SHIFT  0xa03f0ac50UL
#ifdef GUIDE_HOST
void g_tell(uint64_t obj);
uint32_t g_off_now(void);
uint32_t g_ps(void);
uint32_t g_obj32(uint64_t obj, uint32_t off);
void g_mute(uint32_t blank);
uint64_t g_obj64(uint64_t obj, uint32_t off);
void g_answer(uint64_t req, uint64_t par);
void g_stop_now(uint64_t unit, uint32_t planes);
#else
void t_stop(uint64_t unit, uint32_t mask);
/* The firmware's own blanking of the display output (0x402dd65c: limits at +0x14b0..+0x14e0 of the unit
   set to one value, or to the full range). Its message handler blanks the picture before it asks for
   the monitor-off (0x402db15c). */
static inline void g_mute(uint32_t blank) { ((void (*)(uint32_t))0x402dd65cUL)(blank); }
static inline void g_tell(uint64_t obj)
{
    if (obj) {
        uint64_t fn = *(volatile const uint64_t *)(obj + 0x18);
        if (fn) {
            *(volatile uint8_t *)(*(volatile const uint64_t *)(obj + 0x28)) = 1;
            ((void (*)(uint32_t, uint64_t))fn)(*(volatile const uint32_t *)(obj + 0x20), *(volatile const uint64_t *)(obj + 0x30));
        }
    }
    ((void (*)(uint64_t, uint32_t))0x40d325a0UL)(0xa02fa2d0cUL, 2u);
    ((void (*)(uint64_t, uint32_t))0x40d325a0UL)(0xa02fa2d0cUL, 1u);
}
void t_foff(uint64_t obj);
static inline uint32_t g_off_now(void)
{
    uint32_t got = 0;
    ((void (*)(uint64_t, uint32_t))0x40d325dcUL)(0xa02fa2d0cUL, 3u);                       /* clear both flags, as at 0x402db264 */
    t_foff(0);
    uint32_t r = ((uint32_t (*)(uint64_t, uint32_t, uint32_t *, uint32_t))0x40d32678UL)(0xa02fa2d0cUL, 1u, &got, 500u);
    ((void (*)(uint32_t))0x40d33f30UL)(100u);                                              /* the task's delay, as at 0x402dd07c */
    return r;
}
static inline uint32_t g_ps(void) { return g_can_read(ITEM_PIXEL_SHIFT) ? *(volatile const uint32_t *)ITEM_PIXEL_SHIFT : 0u; }
static inline uint32_t g_obj32(uint64_t obj, uint32_t off) { return g_can_read(obj + off) ? *(volatile const uint32_t *)(obj + off) : 0u; }
static inline uint64_t g_obj64(uint64_t obj, uint32_t off) { return g_can_read(obj + off) ? *(volatile const uint64_t *)(obj + off) : 0u; }
/* the driver's stop of planes (bits 0-2), then as the firmware does after a stop (0x402d1e5c): wait,
   a millisecond at a time, until none of them reads as running */
static inline void g_stop_now(uint64_t unit, uint32_t planes)
{
    t_stop(unit, planes);
    for (int i = 0; i < 50; ++i) {
        if (!((planes & 1u && (g_reg(0x15484000UL + 0x100) & 3u) == 3u) || (planes & 2u && (g_reg(0x15484000UL + 0x2100) & 3u) == 3u) ||
              (planes & 4u && (g_reg(0x15484000UL + 0x3100) & 3u) == 3u))) break;
        ((void (*)(uint32_t))0x40d33f30UL)(1u);
    }
}
static inline void g_answer(uint64_t req, uint64_t par)
{
    *(volatile uint8_t *)(par + 4) = 1;
    uint64_t fn = *(volatile const uint64_t *)(req + 0x18);
    if (fn) ((void (*)(uint32_t, uint64_t))fn)(*(volatile const uint32_t *)(req + 0x20), *(volatile const uint64_t *)(req + 0x30));
}
#endif
uint32_t c_foff(uint64_t obj, uint64_t caller)
{
    volatile struct gstate *st = ST;
    if (!alive(st)) return 0;
    volatile struct gdiag *d = (volatile struct gdiag *)((volatile uint8_t *)st + GDIAG_OFF);
    uint64_t now = g_now();
    uint32_t ps = g_ps();
    d->off_calls++;
    diag(st, 4u | (ps ? 0x10u : 0u), now, (uint32_t)caller);
    if (d->n_burst && obj) {                                    /* in that note: the request's code and callback */
        volatile struct gdiag_e *e = &d->burst[(d->n_burst - 1u) % GDIAG_BURSTS];
        if ((e->kind_shots & 0xfu) == 4u) { e->flips = g_obj32(obj, 0x20); e->draws = g_obj32(obj, 0x18); }
    }
    if (!(d->keep == 1 && (caller == FOFF_FROM_HANDLER || d->from_any == 1) && ps)) { d->held = 0; return 0; }
    d->held = 1; d->held_ms = (uint32_t)(now * 1000u / st->frq); d->skips++;
    g_mute(0); d->unmutes++;                                    /* the handler has blanked the picture already: show it again */
    diag(st, 8, g_now(), (uint32_t)caller);
    g_tell(obj);
    return 1;
}
static void late_off(volatile struct gstate *st, volatile struct gdiag *d, uint32_t caller)
{
    d->held = 0;
    if (!g_can_read(0x15484000UL + 0x1200) || (g_reg(0x15484000UL + 0x1200) & 3u) != 3u) return;   /* something else has stopped the output already */
    d->on_skips++;                                              /* counts the late switch-offs */
    d->held_ms = g_off_now();                                   /* what the wait answered */
    diag(st, 6, g_now(), caller);                               /* the unit after the late switch-off */
}
void c_seta(uint64_t obj, uint64_t caller)
{
    volatile struct gstate *st = ST;
    (void)obj;
    if (!alive(st)) return;
    volatile struct gdiag *d = (volatile struct gdiag *)((volatile uint8_t *)st + GDIAG_OFF);
    d->spare++;                                                 /* calls of the handler */
    if (d->held != 1) return;
    diag(st, 7, g_now(), (uint32_t)caller);                     /* the unit as the handler finds it */
    late_off(st, d, (uint32_t)caller);
}
/* The display task's "start the displays" handler (0x402da020, message 1 in state 0): the first thing
   the firmware sends when the burst is over. It runs the panel's power-up sequence (0x402dc72c), which
   expects the panel switched off: on a panel still on, the screen flashed and went dark, and the set-up
   and monitor-on that follow were not accepted (camera, 2026-12-15). So the left-out switch-off is run
   here, after blanking the picture again as the stock sequence has it. */
void c_start(uint64_t obj, uint64_t caller)
{
    volatile struct gstate *st = ST;
    (void)obj;
    if (!alive(st)) return;
    volatile struct gdiag *d = (volatile struct gdiag *)((volatile uint8_t *)st + GDIAG_OFF);
    d->starts++;
    if (d->held != 1) return;
    diag(st, 9, g_now(), (uint32_t)caller);                     /* the unit as the handler finds it */
    g_mute(1);
    late_off(st, d, (uint32_t)caller);
}
/* Every call of the firmware's blanking function is listed (see gstate.h): which handler blanks the
   picture in a long exposure, and when, is not known yet. Nothing is changed. */
void c_mute(uint32_t blank, uint64_t caller)
{
    volatile struct gstate *st = ST;
    if (!alive(st)) return;
    volatile struct gdiag *d = (volatile struct gdiag *)((volatile uint8_t *)st + GDIAG_OFF);
    uint32_t t = (uint32_t)(g_now() * 1000u / st->frq), w = (((uint32_t)caller - 0x40000000u) & 0x7fffffffu) | (blank & 1u) << 31;
    uint32_t k = d->mute_n++ % GTRACE_PRE;
    d->mute_run[k][0] = t; d->mute_run[k][1] = w;
    if (st->shots && d->mute_post < GTRACE_MUTE) { k = d->mute_post++; d->mute_after[k][0] = t; d->mute_after[k][1] = w; }
}
/* The display task's "blank / show" handler (0x402dc1f4, message 14): request parameter word 0 asks for
   blanking (output limits, then the panel's display-off command 0x28), anything else shows the picture
   again (limits, command 0x29). The camera blanks the screen with it for the length of an exposure.
   With the menu switch on, a blanking request is answered as done (result byte, the request's callback,
   as at 0x402dc25c) and otherwise left out; the request to show the picture always runs. */
uint32_t c_blank(uint64_t req, uint64_t caller)
{
    volatile struct gstate *st = ST;
    (void)caller;
    if (!alive(st) || !req) return 0;
    volatile struct gdiag *d = (volatile struct gdiag *)((volatile uint8_t *)st + GDIAG_OFF);
    uint64_t par = g_obj64(req, 0x28);
    if (!par) return 0;
    d->lx_calls++;
    if (g_obj32(par, 0)) { d->lx_blank = 0; return 0; }
    d->lx_blank = 1;
    /* only the blanking that follows an exposure command (camera: 19 ms after it) */
    if (d->keep_lx != 1 || !st->shots || g_now() - st->last_shot > st->frq) return 0;
    d->lx_skips++; d->lx_kept = 1;
    g_answer(req, par);
    return 1;
}
/* The display driver stops (0x402b0928) or starts (0x402b0814) parts of a display unit; mask bits 0-2 are
   its planes (see gstate.h). For the rear monitor's unit, after an exposure's blanking was left out, the
   stop of the planes is left out as well: the handler answers the mask to use. */
static void in_note(volatile struct gstate *st, volatile struct gdiag *d, uint32_t mask, uint64_t caller, uint32_t kind)
{
    uint32_t i = d->in_n % GTRACE_IN;
    d->in_log[i][0] = (uint32_t)(g_now() * 1000u / st->frq) << 3 | (mask & 7u);
    d->in_log[i][1] = (((uint32_t)caller - 0x40000000u) & 0x3fffffffu) | kind << 30;
    d->in_n++;
}
uint32_t c_stop(uint64_t unit, uint32_t mask, uint64_t caller)
{
    volatile struct gstate *st = ST;
    if (!alive(st) || !(mask & 7u) || !unit || g_obj64(unit, 8) != 0x15484000ULL) return mask;
    volatile struct gdiag *d = (volatile struct gdiag *)((volatile uint8_t *)st + GDIAG_OFF);
    int hold = d->keep_lx == 1 && d->lx_kept && st->shots && g_now() - st->last_shot <= st->frq;
    in_note(st, d, mask, caller, hold ? 1u : 0u);
    if (!hold) { d->in_held &= ~mask; return mask; }
    d->in_held |= mask & 7u; d->in_holds++;
    diag(st, 12, g_now(), (uint32_t)caller);
    return mask & ~7u;
}
void c_begin(uint64_t unit, uint32_t mask, uint64_t caller)
{
    volatile struct gstate *st = ST;
    if (!alive(st) || !(mask & 7u) || !unit || g_obj64(unit, 8) != 0x15484000ULL) return;
    volatile struct gdiag *d = (volatile struct gdiag *)((volatile uint8_t *)st + GDIAG_OFF);
    uint32_t late = mask & d->in_held;
    in_note(st, d, mask, caller, late ? 3u : 2u);
    if (!late) return;
    d->in_held &= ~late;
    g_stop_now(unit, late);                                     /* the stop that was left out, then the firmware's start */
    diag(st, 11, g_now(), (uint32_t)caller);
}
/* The stabiliser chip's answer to the menu program's request (gstate.h), in the firmware's VR task. */
void c_vrdone(uint32_t code, const uint32_t *result)
{
    volatile struct gvr *v = VR;
    if (v->magic != GVR_MAGIC) return;
    v->code = code; v->status = result ? result[0] : ~0u;
    v->answers++;
#ifndef GUIDE_HOST
    __asm__ volatile("dmb ish");
#endif
    v->pending = 0;
}
/* ---- the recorder (gstate.h, build 20) ---- */
static inline int rec_ok(volatile struct grec *r) { return g_can_write((uint64_t)(uintptr_t)r) && r->magic == GREC_MAGIC && r->on == 1u; }
static void rec_put(volatile struct grec *r, uint32_t ms, uint32_t kind, const volatile uint8_t *src, uint32_t n)
{
    uint32_t i = __atomic_fetch_add(&r->n, 1u, __ATOMIC_RELAXED);
    volatile struct grec_e *e = (volatile struct grec_e *)((volatile uint8_t *)r + GREC_HEAD) + i % GREC_N;
    e->t_ms = ms; e->kind = (uint8_t)kind; e->len = (uint8_t)n; e->seq = (uint16_t)i;
    for (uint32_t k = 0; k < 24u; ++k) e->d[k] = k < n ? src[k] : 0;
}
/* the reads, in turn: 0 left-right and 1 up-down zero estimates, 4 the fast loop's zero and gain,
   2 the mode bytes, 3 the picture-motion refinement of axis 0 */
static uint32_t rec_t(uint32_t i) { return i % 3u == 0u ? 0u : i % 3u == 1u ? 1u : i == 2u ? 4u : i == 5u ? 2u : 3u; }
static uint32_t rec_addr(uint32_t t) { return t == 0u ? 0x1483cu : t == 1u ? 0x14ee4u : t == 2u ? 0x11ac0u : t == 3u ? 0x14e5cu : 0x13a1cu; }
static uint32_t rec_len(uint32_t t) { return t == 4u ? 24u : GVR_CHUNK; }
/* 24 bytes of each read. Axis block G = 0x1482c + 0x6a8 * axis.
   t 0/1: G+0x10, +0x11 | +0x20 +0x22 (the two low-pass steps in use) | +0x28 | +0x44 plain zero | +0x48 zero in use | +0x8a | +0x24
   t 2:   0x11add (state), 0x11afa (exposure state), 0x11b10..0x11b25 (0x11b22 refinement mode, 0x11b24 estimator mode)
   t 3:   G+0x63c, +0x650, +0x658, +0x6a0 (s32), +0x666, +0x640, +0x68e, +0x664 (u16)
   t 4:   0x13a1c..0x13a33 (0x13a28 zero of the fast loop, 0x13a2c gain) */
static void rec_copy(uint32_t t, const volatile uint8_t *b, uint8_t *d)
{
    uint32_t k = 0;
#define CP(o, n) for (uint32_t q = 0; q < (uint32_t)(n); ++q) d[k++] = b[(o) + q]
    if (t <= 1u) { CP(0x00, 2); CP(0x10, 4); CP(0x18, 4); CP(0x34, 8); CP(0x7a, 2); CP(0x14, 4); }
    else if (t == 2u) { CP(0x1d, 1); CP(0x3a, 1); CP(0x50, 22); }
    else if (t == 3u) { CP(0x0c, 4); CP(0x20, 4); CP(0x28, 4); CP(0x70, 4); CP(0x36, 2); CP(0x10, 2); CP(0x5e, 2); CP(0x34, 2); }
    else { CP(0x00, 24); }
#undef CP
}
/* the chip's answer to the recorder's or the keeper's request, in the VR task */
void c_recdone(uint32_t code, const uint32_t *result)
{
    volatile struct grec *r = REC;
    if (!g_can_write((uint64_t)(uintptr_t)r) || r->magic != GREC_MAGIC) return;
    r->code = code; r->status = result && g_can_read((uint64_t)(uintptr_t)result) ? result[0] : ~0u;
    r->answers++;
#ifndef GUIDE_HOST
    __asm__ volatile("dmb ish");
#endif
    r->got = 1; r->pending = 0;
}
/* ---- the keeper (build 21) ----
   The chip loads its own block again when it has been off (the camera keeps running): every open of the
   menu since build 19 found it so (GUIDE.LOG on the card, 2026-12-17), and the exposures between ran with the
   chip's own pull to the centre. The keeper reads the left-right hold piece about every 300 ms; when it holds
   the chip's own values (every byte as the menu found them first, the three hold words the chip's or 0) it
   writes the hold pieces and the drift-filter pieces again, one at a time, each read first and read back.
   A piece that is neither ours nor the chip's own is never written: the keeper stops until the menu is open
   again. No write until 300 ms after the end of an exposure. */
#define K_CHECK_MS   300u
#define K_PIECES     6u        /* three hold pieces, two drift-filter pieces, the centre-return flag (build 24) */
static uint32_t k_at(uint32_t p) { return p < 3u ? GVR_FROM + p * GVR_AXIS : p < 5u ? (p - 3u) * GVR_AXIS + GVR2_FROM : GAF_AT; }
static uint32_t k_len(uint32_t p) { return p < 3u ? GVR_LEN : p < 5u ? GVR2_LEN : GAF_LEN; }
static int keep_wanted(volatile struct gvr *v) { return v->wish == 1u && v->have == 1u; }
static uint32_t keep_pieces(volatile struct gvr *v) { (void)v; return K_PIECES; }   /* drift filter off by hand: its pieces hold the chip's own words, so they are read and left */
static void keep_build(volatile struct grec *r, volatile struct gvr *v)
{
    for (uint32_t x = 0; x < 3u; ++x) for (uint32_t i = 0; i < GVR_LEN; ++i) r->kw[x][i] = gvr_hold_word(i) ? 0 : v->orig[x][i];
    for (uint32_t x = 0; x < 2u; ++x) {
        for (uint32_t i = 0; i < GVR2_LEN; ++i) r->kw[3u + x][i] = v->block[x * GVR_AXIS + GVR2_FROM + i];
        for (uint32_t k = 0; k < GVR2_N; ++k) {
            uint32_t o = gvr2_at(k) - GVR2_FROM; int32_t w = gvr2_word(k, v->slow_no ? 0 : 1);
            r->kw[3u + x][o] = (uint8_t)w; r->kw[3u + x][o + 1u] = (uint8_t)((uint32_t)w >> 8);
        }
    }
    r->kw[5][0] = (uint8_t)GAF_OURS; r->kw[5][1] = (uint8_t)(GAF_OURS >> 8);
}
static uint32_t w16(const volatile uint8_t *b, uint32_t o) { return b[o] | (uint32_t)b[o + 1u] << 8; }
/* 1: the piece is ours or the chip's own, or half of each (a write that stopped); 0: something else */
static int keep_known(volatile struct grec *r, volatile struct gvr *v, uint32_t p, const volatile uint8_t *b)
{
    if (p < 3u) {
        for (uint32_t i = 0; i < GVR_LEN; i += 2u) {
            uint32_t w = w16(b, i), own = w16(v->orig[p], i);
            if (gvr_hold_word(i) ? (w != 0u && w != own) : w != own) return 0;
        }
        return 1;
    }
    if (p == 5u) { uint32_t w = w16(b, 0); return w == GAF_OWN || w == GAF_OURS; }
    for (uint32_t i = 0; i < GVR2_LEN; i += 2u) {
        uint32_t w = w16(b, i), k = GVR2_N;
        for (uint32_t q = 0; q < GVR2_N; ++q) if (gvr2_at(q) - GVR2_FROM == i) k = q;
        if (k < GVR2_N) { if (w != ((uint32_t)gvr2_word(k, 0) & 0xffffu) && w != ((uint32_t)gvr2_word(k, 1) & 0xffffu)) return 0; }
        else if (w != w16(r->kw[p], i)) return 0;
    }
    return 1;
}
static int keep_same(volatile struct grec *r, uint32_t p, const volatile uint8_t *b)
{
    for (uint32_t i = 0; i < k_len(p); ++i) if (b[i] != r->kw[p][i]) return 0;
    return 1;
}
static void keep_stop(volatile struct grec *r, uint32_t ms, uint32_t why)
{
    r->k_fail++; r->k_cfail++; r->k_fail_why = why; r->k_mode = 3u; r->k_phase = 0; r->k_t_check = ms;
    uint8_t d[24]; d[0] = (uint8_t)why; d[1] = (uint8_t)r->k_piece;
    for (uint32_t i = 0; i < 22u; ++i) d[2u + i] = r->buf[i];
    rec_put(r, ms, 0x23u, d, 24u);
}
/* the answer to the keeper's request (its status was good) */
static void keep_answer(volatile struct grec *r, volatile struct gvr *v, uint32_t ms)
{
    uint32_t p = r->k_piece;
    switch (r->k_phase) {
    case 1u: {          /* the check: piece 0 */
        uint32_t was = r->k_mode;
        r->k_checks++; r->k_t_check = ms;
        if (keep_same(r, 0, r->buf)) { r->k_mode = 1u; r->k_t_held = ms; r->k_held++; r->k_phase = 0; }
        else if (keep_known(r, v, 0, r->buf)) {
            r->k_mode = 2u; if (was != 2u) { r->k_lost++; r->k_t_lost = ms; }
            r->k_n = keep_pieces(v); r->k_piece = 0;
            r->k_phase = r->k_cfail >= 3u ? 0u : 2u;            /* three failures in a row: no more writes until the menu is open */
        } else { r->k_mode = 3u; r->k_unknown++; r->k_phase = 0; }
        if (r->k_mode != was || !(r->k_checks % 16u)) {
            uint8_t d[24]; d[0] = (uint8_t)r->k_mode; d[1] = (uint8_t)r->k_phase;
            for (uint32_t i = 0; i < 22u; ++i) d[2u + i] = r->buf[i];
            rec_put(r, ms, 0x20u, d, 24u);
        }
        return;
    }
    case 3u: r->k_phase = 4u; return;          /* written: read it back */
    case 5u:            /* read back */
        if (!keep_same(r, p, r->buf)) { keep_stop(r, ms, 20u + p); return; }
        if (++p < r->k_n) { r->k_piece = p; r->k_phase = 6u; return; }
        r->k_heals++; r->k_cfail = 0; r->k_mode = 1u; r->k_t_held = ms; r->k_t_check = ms; r->k_phase = 0;
        if (!v->slow_no) v->slow = 1u;
        v->af = 1u;
        {
            uint8_t d[12]; uint32_t dt = ms - r->k_t_lost;
            d[0] = (uint8_t)r->k_n; d[1] = 0; d[2] = 0; d[3] = 0;
            for (uint32_t i = 0; i < 4u; ++i) { d[4u + i] = (uint8_t)(r->k_heals >> (8u * i)); d[8u + i] = (uint8_t)(dt >> (8u * i)); }
            rec_put(r, ms, 0x21u, d, 12u);
        }
        return;
    case 7u:            /* the next piece, read before it is written */
        if (!keep_known(r, v, p, r->buf)) { keep_stop(r, ms, 10u + p); return; }
        if (keep_same(r, p, r->buf)) {
            if (++p < r->k_n) { r->k_piece = p; r->k_phase = 6u; return; }
            r->k_phase = 5u; r->k_piece = p - 1u;               /* the last piece was ours already: done as if read back */
            keep_answer(r, v, ms);
            return;
        }
        r->k_phase = 2u; return;
    default: r->k_phase = 0; return;
    }
}
/* the keeper's next request, if it has one now: 1 and what to send */
static int keep_next(volatile struct grec *r, volatile struct gvr *v, uint32_t ms, uint32_t *write, uint32_t *at, uint32_t *len, uint64_t *mem)
{
    if (!keep_wanted(v)) { r->k_phase = 0; return 0; }
    uint32_t p = r->k_piece;
    switch (r->k_phase) {
    case 0u:
        if (ms - r->k_t_check < K_CHECK_MS) return 0;
        keep_build(r, v); r->k_piece = 0; r->k_phase = 1u;
        *write = 0; *at = k_at(0); *len = k_len(0); *mem = (uint64_t)(uintptr_t)r->buf; return 1;
    case 2u:
        if ((int32_t)(ms - r->k_busy) < 0) return 0;            /* an exposure: the reads go on, the write waits */
        r->k_phase = 3u;
        *write = 1; *at = k_at(p); *len = k_len(p); *mem = (uint64_t)(uintptr_t)r->kw[p]; return 1;
    case 4u: r->k_phase = 5u; *write = 0; *at = k_at(p); *len = k_len(p); *mem = (uint64_t)(uintptr_t)r->buf; return 1;
    case 6u: r->k_phase = 7u; *write = 0; *at = k_at(p); *len = k_len(p); *mem = (uint64_t)(uintptr_t)r->buf; return 1;
    default: r->k_phase = 0; return 0;      /* an answer was due and none came: start again with a check */
    }
}
/* the guard's writes: only counted */
void c_guarddone(uint32_t code, const uint32_t *result)
{
    volatile struct grec *r = REC;
    if (!g_can_write((uint64_t)(uintptr_t)r) || r->magic != GREC_MAGIC) return;
    r->k_guard_ans++;
    if (code != 0x04290023u || !result || !g_can_read((uint64_t)(uintptr_t)result) || result[0]) r->k_guard_bad++;
}
/* A single exposure (not the frames after a burst's first) while the keeper knows the chip has its own
   values, or has not looked for 1.5 s: the pieces go into the queue ahead of the exposure command. Called
   in the exposure command's queue call, before the command itself is queued. */
static void keep_guard(uint32_t ms)
{
    volatile struct grec *r = REC; volatile struct gvr *v = VR;
    if (!rec_ok(r) || r->hold_off || !g_can_write((uint64_t)(uintptr_t)v) || v->magic != GVR_MAGIC || !keep_wanted(v)) return;
    if (ms - r->t_cmd < 1500u || r->k_cfail >= 3u) return;
    if (!vr_state_ok(g_fw32(VR_STATE_AT)) || g_fw32(VR_QWRITE_AT) - g_fw32(VR_QREAD_AT) > 8u) return;     /* room for the exposure command after ours */
    int need = (r->k_mode == 2u && ms - r->k_t_lost < 10000u) || (r->k_mode == 1u && ms - r->k_t_check > 1500u && ms - r->k_t_held < 600000u);
    if (!need) return;
    keep_build(r, v);
    uint32_t n = keep_pieces(v), q = 0;
    for (uint32_t p = 0; p < n; ++p) {
        for (int i = 0; i < 12; ++i) r->greq[i] = 0;
        uint64_t b = (uint64_t)(uintptr_t)r->kw[p];
        r->greq[0] = 0xf041u; r->greq[1] = k_at(p); r->greq[2] = k_len(p); r->greq[6] = (uint32_t)b; r->greq[7] = (uint32_t)(b >> 32);
#ifndef GUIDE_HOST
        __asm__ volatile("dmb ish");
#endif
        if (!g_enqueue(6u, 0x30u, (const void *)r->greq, (void *)c_guarddone)) break;
        ++q;
    }
    r->k_guards++; r->k_guard_n += q;
    uint8_t d[12]; uint32_t dt = ms - r->k_t_check;
    d[0] = (uint8_t)q; d[1] = (uint8_t)r->k_mode; d[2] = 0; d[3] = 0;
    for (uint32_t i = 0; i < 4u; ++i) { d[4u + i] = (uint8_t)(dt >> (8u * i)); d[8u + i] = (uint8_t)(r->k_guards >> (8u * i)); }
    rec_put(r, ms, 0x22u, d, 12u);
}
/* one step per report: a request goes only when the previous one was answered, at most 8 commands wait
   in the queue (the camera queues 0x0a and 0x11 together every live-view frame, so the report that the 0x0a
   brings finds the 0x11 still queued: build 20 waited for an empty queue and never sent) and the task is
   running; never in the 60 ms after an exposure command; never while the menu is open */
static void rec_tick(volatile struct gstate *st, uint64_t now)
{
    volatile struct grec *r = REC;
    if (!rec_ok(r)) return;
    uint32_t ms = (uint32_t)(now * 1000u / st->frq);
    r->intakes++;
    if (r->hold_off) { r->step = 0; r->got = 0; r->k_phase = 0; r->k_cfail = 0; r->why[0]++; return; }
    if (!(r->intakes % 12u) && g_can_read(VR_D0_AT + 0x20u) && g_can_read(VR_D0_AT + 0x37u)) rec_put(r, ms, 0x11u, g_fwmem(VR_D0_AT + 0x20u), 24u);
    if (r->pending) {
        if (ms - r->t_sent < 700u) { r->why[1]++; return; }
        r->pending = 0; r->timeouts++; r->step = 0; r->k_phase = 0;   /* an answer that comes late only sets the fields */
    }
    volatile struct gvr *v = VR;
    int vok = g_can_read((uint64_t)(uintptr_t)v) && v->magic == GVR_MAGIC && v->have;
    if (r->got) {
        r->got = 0;
        int good = r->code == 0x04290023u && !r->status;
        if (!good) {
            r->bad_code = r->code; r->bad_status = r->status; r->bad_at = r->req[1];
            r->bad_by[(r->op == 1u ? 2u : 0u) + (r->req[0] == 0xf041u ? 0u : 1u)]++;
        }
        if (r->op == 1u) {
            if (!good) { r->bad++; keep_stop(r, ms, 1u); }
            else if (vok) keep_answer(r, v, ms);
            else r->k_phase = 0;
        }
        else if (!good) { r->bad++; r->step = 0; }
        else if (r->step == 1u) r->step = 2u;
        else if (r->step == 3u) {
            uint8_t d[24]; uint32_t t = rec_t(r->target);
            rec_copy(t, r->buf, d); rec_put(r, ms, 1u + t, d, 24u);
            r->target = (r->target + 1u) % GREC_CYCLE; r->step = 0;
        }
    }
    if (r->step == 1u || r->step == 3u) r->step = 0;            /* no answer and nothing pending: start the read again */
    if (!vok) { r->why[2]++; return; }
    if (v->pending) { r->why[3]++; return; }
    {   /* camera 2026-12-17 (build 22): none of 2924 reports outside the menu saw 2, so nothing was sent. A report
           is handled while the command it answers is still in flight: the dispatcher sets 3 or 4 before sending
           (0x40e9ed54) and the completion 0x40e9f5c0 sets 2 after. 2 and 3 are what 0x40e9f0e0 accepts. */
        uint32_t sw = g_fw32(VR_STATE_AT);
        r->st_seen[sw <= 10u ? sw : 11u]++;
        if (!vr_state_ok(sw)) { r->why[4]++; return; }
    }
    uint32_t qd = g_fw32(VR_QWRITE_AT) - g_fw32(VR_QREAD_AT);
    if (qd > r->qmax && qd <= 32u) r->qmax = qd;
    if (qd > 8u) { r->why[5]++; return; }
    if (ms - r->t_cmd < 60u) { r->why[6]++; return; }
    uint32_t w = 0, at = 0, n = 0; uint64_t mem = 0;
    if (keep_next(r, v, ms, &w, &at, &n, &mem)) r->op = 1u;
    else {
        /* build 24: a request in flight holds the camera's own commands back (task state 4; with the queue entry
           changed they wait, before it they were dropped). The recorder starts a read at most every 100 ms. */
        if (r->step == 0u) { if (ms - r->t_rec < 100u) { r->why_gap++; return; } r->t_rec = ms; }
        uint32_t t = rec_t(r->target);
        r->op = 0;
        w = r->step == 0u; mem = (uint64_t)(uintptr_t)r->buf;
        if (w) {
            uint32_t pa = rec_addr(t);
            r->buf[0] = 1; r->buf[1] = (uint8_t)(pa >> 24); r->buf[2] = (uint8_t)(pa >> 16); r->buf[3] = (uint8_t)(pa >> 8); r->buf[4] = (uint8_t)pa;
            at = GVR_PEEK_BOX; n = 5u;
        } else { at = GVR_PEEK; n = rec_len(t); }
    }
    for (int i = 0; i < 12; ++i) r->req[i] = 0;
    r->req[0] = w ? 0xf041u : 0xf040u; r->req[1] = at; r->req[2] = n;
    r->req[w ? 6 : 8] = (uint32_t)mem; r->req[w ? 7 : 9] = (uint32_t)(mem >> 32);
    r->code = 0; r->status = ~0u; r->got = 0; r->pending = 1; r->t_sent = ms;
#ifndef GUIDE_HOST
    __asm__ volatile("dmb ish");
#endif
    if (!g_enqueue(w ? 6u : 5u, 0x30u, (const void *)r->req, (void *)c_recdone)) {
        r->pending = 0; r->refused++;
        if (r->op == 1u) r->k_phase = r->k_phase == 3u ? 2u : r->k_phase == 1u ? 0u : r->k_phase - 1u;   /* the same request at the next report */
        return;
    }
    r->sent++; r->why[7]++;
    if (r->op == 0u) r->step = w ? 1u : 3u;
}
/* an exposure command: its words after the 8-byte time; no keeper write until 300 ms after its end */
static void rec_mark(volatile struct gstate *st, uint32_t len, const uint32_t *data)
{
    volatile struct grec *r = REC;
    if (!rec_ok(r) || !st->frq) return;
    uint32_t ms = (uint32_t)(g_now() * 1000u / st->frq);
    uint32_t g0 = r->k_guards;
    keep_guard(ms);
    {   /* what the keeper knew at this exposure (build 22) */
        uint8_t d[12]; uint32_t age = ms - r->k_t_check;
        d[0] = (uint8_t)r->k_mode; d[1] = (uint8_t)r->k_phase; d[2] = (uint8_t)r->hold_off; d[3] = (uint8_t)(r->k_guards - g0);
        for (uint32_t i = 0; i < 4u; ++i) { d[4u + i] = (uint8_t)(age >> (8u * i)); d[8u + i] = (uint8_t)(r->k_heals >> (8u * i)); }
        rec_put(r, ms, 0x24u, d, 12u);
    }
    r->t_cmd = ms;
    if (len >= 32u && data && g_can_read((uint64_t)(uintptr_t)data) && g_can_read((uint64_t)(uintptr_t)data + 31u)) {
        uint32_t e = data[5] / 1000u;                           /* the exposure in microseconds (1 s: 0xf4240, camera 2026-12-17) */
        if (!e || e > 900000u) e = 30000u;
        r->k_busy = ms + e + 300u;
        rec_put(r, ms, 0x10u, (const volatile uint8_t *)(data + 2), 24u);
    } else { r->k_busy = ms + 30000u; rec_put(r, ms, 0x10u, (const volatile uint8_t *)0, 0u); }
}
/* The exposure command to queue. Its first word after the 8-byte time says what the chip does: 0 nothing,
   1 Normal, 2 Sport. While the chip's re-centring words are 0 (hold), Sport exposures go out as Normal:
   only the Normal kind then holds still in every state. Pixel-shift frames (0) as well when asked. */
static const uint32_t *exposure(const uint32_t *data, uint32_t len)
{
    volatile struct gvr *v = VR;
    if (len != 40u || !data || !g_can_read((uint64_t)(uintptr_t)data) || !g_can_read((uint64_t)(uintptr_t)data + 39u)) return data;
    if (!g_can_write((uint64_t)(uintptr_t)v) || v->magic != GVR_MAGIC || v->hold != 1u) return data;
    uint32_t item = g_ps();                                     /* 2 while pixel shift shooting is on; taken as "not 0" like everywhere else */
    v->seen_item = item; v->seen_word = data[2];
    if (!item && data[2] && data[7]) v->gain = data[7];
    if (data[2] == 2u) v->swaps++;
    else if (data[2] == 0u && v->ps == 1u && item) v->ps_swaps++;
    else return data;
    for (int i = 0; i < 10; ++i) v->cmd[i] = data[i];
    v->cmd[2] = 1u;
    if (!v->cmd[7]) v->cmd[7] = v->gain ? v->gain : GVR_GAIN;
    return (const uint32_t *)(uintptr_t)v->cmd;
}
/* Every command put in the stabiliser's queue: an exposure command starts or continues a burst, the
   others (but the constant 0x1d) are listed. */
const uint32_t *c_cmd(uint32_t cmd, uint32_t len, const uint32_t *data)
{
    if (cmd == 0x0bu) {
        c_shot();
        volatile struct gstate *s = ST;
        if (alive(s)) rec_mark(s, len, data);
        volatile struct gdiag *g = (volatile struct gdiag *)((volatile uint8_t *)s + GDIAG_OFF);
        /* 0x28 bytes, which the firmware copies: never more than it reads itself */
        if (alive(s) && s->shots == 1 && !g->lx_end && len >= 0x20u && data && g_can_read((uint64_t)(uintptr_t)data) && g_can_read((uint64_t)(uintptr_t)data + 0x1fu))
            for (int i = 0; i < 6; ++i) g->exp_cmd[i] = data[2 + i];
        return alive(s) ? exposure(data, len) : data;
    }
    if (cmd == 0x1du || cmd == 5u || cmd == 6u) return data;
    volatile struct gstate *st = ST;
    if (!alive(st)) return data;
    volatile struct gdiag *d = (volatile struct gdiag *)((volatile uint8_t *)st + GDIAG_OFF);
    uint32_t w = (uint32_t)(g_now() * 1000u / st->frq) << 8 | (cmd & 0xffu);
    d->cmd_run[d->cmd_n++ % GTRACE_CPRE] = w;
    if (st->shots && d->cmd_post < GTRACE_CMD) d->cmd_after[d->cmd_post++] = w;
    return data;
}
uint32_t c_fon(uint32_t arg, uint64_t caller)
{
    volatile struct gstate *st = ST;
    if (!alive(st)) return 0;
    volatile struct gdiag *d = (volatile struct gdiag *)((volatile uint8_t *)st + GDIAG_OFF);
    uint64_t now = g_now();
    d->on_calls++;
    diag(st, 5u | (arg & 0xfu) << 4, now, (uint32_t)caller);
    if (d->held == 1) late_off(st, d, (uint32_t)caller);          /* fallback: the handler above was not passed */
    return 0;
}

/* Where the sensor is in each report of a pixel-shift burst: shows whether it moves while a frame is exposed. */
static void ps_pos(volatile struct gstate *st, const uint8_t *record, uint64_t now)
{
    volatile struct gvr *v = VR;
    if (!st->shots || now - st->last_shot > st->frq / 2u || !g_ps()) return;
    if (!g_can_write((uint64_t)(uintptr_t)v) || v->magic != GVR_MAGIC) return;
    if (st->shots == 1 && st->expect) v->pos_n = 0;             /* the first report after the burst's first command */
    uint32_t n = v->pos_n++;
    if (n >= GPS_MAX) return;
    v->pos[n].ms = (uint16_t)((now - st->burst_t0) * 1000u / st->frq);
    v->pos[n].shot = (uint8_t)st->shots;
    v->pos[n].kind = v->hold == 1u && v->ps == 1u;
    v->pos[n].x = (int16_t)(record[0x14] | record[0x15] << 8);
    v->pos[n].y = (int16_t)(record[0x2c] | record[0x2d] << 8);
}
void c_intake(const uint8_t *record)
{
    volatile struct gstate *st = ST;
    if (!alive(st)) return;
    uint64_t now = g_now();
    st->last_intake = now; st->intakes++;
    diag(st, 0, now, 0);
    {
        volatile struct gdiag *d = (volatile struct gdiag *)((volatile uint8_t *)st + GDIAG_OFF);
        if (st->shots && !d->ended && !st->expect && now - st->last_shot > st->frq / 2u) { d->ended = 1; diag(st, 3, now, 0); }
    }
    ps_pos(st, record, now);
    int moved = 0;
    /* one long exposure (see gstate.h): while the screen is blanked for it, every report counts */
    volatile struct gdiag *dl = (volatile struct gdiag *)((volatile uint8_t *)st + GDIAG_OFF);
    int lx = !st->expect && st->shots == 1 && st->have_prev && dl->lx_blank && !dl->lx_end;
    if (st->expect || lx) {
        st->expect = 0;
        if (lx) dl->lx_reports++;
        /* the first of each axis' two motion values: record + 0x22 (left-right), + 0x3a (up-down) */
        int32_t pa = (int16_t)(record[0x22] | record[0x23] << 8), pb = (int16_t)(record[0x3a] | record[0x3b] << 8);
        if (st->have_prev) {
            int64_t dt_us = (int64_t)((now - st->prev_t) * 1000000u / st->frq);
            if (dt_us > 1000000) dt_us = 1000000;
            st->sum_a += (int64_t)(st->prev_a + pa) * dt_us;
            st->sum_b += (int64_t)(st->prev_b + pb) * dt_us;
            st->img_x = (int32_t)(-(st->sum_a * GK_X) / GK_DIV);
            st->img_y = (int32_t)((st->sum_b * GK_Y) / GK_DIV);
            int ax = st->img_x < 0 ? -st->img_x : st->img_x, ay = st->img_y < 0 ? -st->img_y : st->img_y;
            if (ax > st->max_x) st->max_x = ax;
            if (ay > st->max_y) st->max_y = ay;
            /* the dot shows where the camera points: opposite to the picture's shift */
            st->dot_x = clampi(-st->img_x / G_PX_PER_DOT, -DOT_MAX, DOT_MAX);
            st->dot_y = clampi(-st->img_y / G_PX_PER_DOT, -DOT_MAX, DOT_MAX);
        }
        st->prev_a = pa; st->prev_b = pb; st->prev_t = now; st->have_prev = 1;
        uint32_t n = st->log_n;
        if (n < GLOG_MAX) {
            st->log[n].t_us = (uint32_t)((now - st->burst_t0) * 1000000u / st->frq);
            st->log[n].pa = (int16_t)pa; st->log[n].pb = (int16_t)pb;
            if (lx) {       /* where the sensor is: first sample of each axis, and the rotation's motion value */
                st->log[n].x = (int32_t)((uint32_t)record[0x14] | (uint32_t)record[0x15] << 8 | (uint32_t)record[0x2c] << 16 | (uint32_t)record[0x2d] << 24);
                st->log[n].y = (int32_t)((uint32_t)record[0x44] | (uint32_t)record[0x45] << 8 | (uint32_t)record[0x52] << 16 | (uint32_t)record[0x53] << 24);
                dl->lx_pos++;
            } else { st->log[n].x = st->img_x; st->log[n].y = st->img_y; }
            st->log_n = n + 1;
        }
        moved = 1;
    }
    rec_tick(st, now);
    if (!st->base) st->base = 0x15484000ULL;                  /* the rear monitor's unit, until a layer switch says which */
    hlog_tick(now, st->frq);
    if (moved || st->dirty || hoshi_on()) draw(st, st->base, DRAW_MOVE);
    else if (!(st->intakes & 15u)) draw(st, st->base, DRAW_HEAL);
}

void c_flip(const uint8_t *unit, uint32_t set)
{
    volatile struct gstate *st = ST;
    if (!alive(st) || (set & 0xffu)) return;
    uint64_t base = *(const uint64_t *)(unit + 8);
    st->flips++;
    if (base != 0x15480000ULL && base != 0x15484000ULL) return;
    st->base = base;
    /* only while reports arrive: live view or shooting, not the menus or playback */
    if (!st->always && g_now() - st->last_intake > st->frq / 2u) return;
    draw(st, base, DRAW_WHOLE);
}

#ifndef GUIDE_HOST
void *memset(void *d, int c, unsigned long n) { unsigned char *q = d; while (n--) *q++ = (unsigned char)c; return d; }
void *memcpy(void *d, const void *s, unsigned long n)
{ unsigned char *q = d; const unsigned char *r = s; while (n--) *q++ = *r++; return d; }
#endif
