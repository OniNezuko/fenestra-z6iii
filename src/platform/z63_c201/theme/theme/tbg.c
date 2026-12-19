/* Menu background picture: the handlers' C part. SPDX-License-Identifier: MPL-2.0.
 *
 * Linked with tbg.S where it runs (the page at 0x416fd000) and built with -mgeneral-regs-only, so the
 * firmware's floating-point registers are never touched here. No data of its own: the state words (tbg.h)
 * and the theme's BKGD body are reached through fixed addresses. tbg.S calls these only while a theme with
 * a picture is the one in use (its block is the icon table's).
 *
 * The picture is drawn with the firmware's own icon-drawing function 0x402f9350 (index -1: "this PNG"),
 * always uncropped and 1:1: the whole picture (its PNG) at 0,0, or a rectangle of it as PNGs made here from
 * the theme's pixels (tbg_png.h). The camera's graphics engine leaves out a cropped draw whose crop does not
 * start at the PNG's own corner (seen on the camera; nothing in the firmware draws that way itself).
 */
#include "tbg.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int s32;
typedef short s16;
typedef unsigned long long u64;

#define FW_DRAW 0x402f9350ULL
typedef void (*draw_fn)(s32 idx, s32 x, s32 y, s32 w, s32 h, u64 zero, void *desc, void *out);

static inline u32 rd32(u64 a) { return *(volatile const u32 *)a; }
static inline u8 rd8(u64 a) { return *(volatile const u8 *)a; }
static inline u16 rd16(u64 a) { return *(volatile const u16 *)a; }
static inline u64 rd64(u64 a) { return *(volatile const u64 *)a; }
static inline void wr32(u64 a, u32 v) { *(volatile u32 *)a = v; }
static inline void count(u32 off) { wr32(TBG_ST_RW + off, rd32(TBG_ST_RW + off) + 1u); }

#include "tbg_png.h"

/* one PNG drawn at x,y, uncropped and 1:1 (w x h: its own size) */
static void put(u64 png, u32 size, s32 x, s32 y, s32 w, s32 h)
{
    u64 d[8], o[2];
    volatile u64 *vd = d, *vo = o;
    for (u32 i = 0; i < 8; ++i) vd[i] = 0;
    vo[0] = 0; vo[1] = 0;
    vd[0] = png;                                        /* +0 the PNG */
    vd[1] = (u64)size | 0xffffffff00000000ULL;          /* +8 its size, +0xc colour: as it is; +0x20 crop: off */
    ((draw_fn)FW_DRAW)(-1, x, y, w, h, 0, (void *)d, (void *)o);
    count(TS_NDRAW);
}

/* the picture inside x0,y0..x1,y1 (on the screen, not empty): bands of rows, each a PNG made in the work area */
static void region(s32 x0, s32 y0, s32 x1, s32 y1)
{
    const u64 st = TBG_ST_RW;
    u64 raw = rd64(st + TS_RAW), scr = rd64(st + TS_SCR);
    u32 w = (u32)(x1 - x0), most = TBG_PNG_DATA / (1u + 3u * w);   /* w <= 720: at least 30 rows a band */
    for (s32 y = y0; y < y1;) {
        u32 h = (u32)(y1 - y);
        if (h > most) h = most;
        u32 size = tp_make((const u32 *)scr, (u8 *)(scr + 1024u), (const u8 *)raw, TBG_W, (u32)x0, (u32)y, w, h);
        put(scr + 1024u, size, x0, y, (s32)w, (s32)h);
        y += (s32)h;
    }
}

#define RECT(a, b, c, d) ((u64)(u16)(a) | (u64)(u16)(b) << 16 | (u64)(u16)(c) << 32 | (u64)(u16)(d) << 48)

/* a filled box is about to be drawn (el: its element). 1: leave it out (the firmware's code is skipped).
   The menu draws its tab column (palette 39 over 0,0,72,480) on every full redraw and on no other screen: the whole
   picture goes in just before it. A box over the whole screen starts another screen (leaving the menu clears the
   screen with one) or is the menu's own backdrop, which comes before its tab column: either way the picture is off
   until the next tab column. */
/* 120 x 80 of near-black (1, 1, 1), opaque: drawn unscaled in a 6 x 6 grid over the whole screen (the firmware's
   picture draw does not stretch a small picture that far) */
static const u8 black_png[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52,
    0x00, 0x00, 0x00, 0x78, 0x00, 0x00, 0x00, 0x50, 0x08, 0x06, 0x00, 0x00, 0x00, 0xd2, 0x9b, 0xb1,
    0x89, 0x00, 0x00, 0x00, 0x89, 0x49, 0x44, 0x41, 0x54, 0x78, 0xda, 0xed, 0xd1, 0x31, 0x11, 0x00,
    0x30, 0x08, 0x00, 0xb1, 0xbe, 0x7f, 0xd1, 0xc5, 0x04, 0x13, 0x97, 0x58, 0x48, 0xd5, 0x7f, 0x9c,
    0x95, 0x60, 0xc1, 0x08, 0x46, 0x30, 0x82, 0x11, 0x8c, 0x60, 0x04, 0x0b, 0x46, 0x30, 0x82, 0x11,
    0x8c, 0x60, 0x04, 0x23, 0x58, 0x30, 0x82, 0x11, 0x8c, 0x60, 0x04, 0x23, 0x18, 0xc1, 0x08, 0x16,
    0x8c, 0x60, 0x04, 0x23, 0x18, 0xc1, 0x08, 0x46, 0xb0, 0x60, 0x04, 0x23, 0x18, 0xc1, 0x08, 0x46,
    0x30, 0x82, 0x05, 0x23, 0x18, 0xc1, 0x08, 0x46, 0x30, 0x82, 0x11, 0x8c, 0x60, 0xc1, 0x08, 0x46,
    0x30, 0x82, 0x11, 0x8c, 0x60, 0x04, 0x0b, 0x46, 0x30, 0x82, 0x11, 0x8c, 0x60, 0x04, 0x23, 0x58,
    0xb0, 0x60, 0xc1, 0x08, 0x46, 0x30, 0x82, 0x11, 0x8c, 0x60, 0x04, 0x0b, 0x46, 0x30, 0x82, 0x11,
    0x8c, 0x60, 0x04, 0x23, 0x58, 0x30, 0x82, 0x11, 0x8c, 0x60, 0x04, 0xb3, 0x65, 0x00, 0xbd, 0x89,
    0x50, 0xf1, 0xbf, 0x58, 0xae, 0x24, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42,
    0x60, 0x82};

/* the theme in use has no picture but one was on screen: at the next tab column (a full menu redraw) the screen
   is painted black first, as the menu's own backdrop would have been, so no piece of the old picture stays */
void tb_wipe_c(u64 el)
{
    const u64 st = TBG_ST_RW;
    if (rd32(st + TS_BUSY) || !rd8(el + 0x3c)) return;
    if (rd32(el + 0x2c) || rd32(el + 0x30) != TBG_COLUMN_IDX || rd64(el + 0x10) != RECT(0, 0, 72, 480)) return;
    wr32(st + TS_WIPE, 0); wr32(st + TS_BUSY, 1);
    for (s32 y = 0; y < (s32)TBG_H; y += 80)
        for (s32 x = 0; x < (s32)TBG_W; x += 120) put((u64)(unsigned long)black_png, (u32)sizeof black_png, x, y, 120, 80);
    wr32(st + TS_BUSY, 0);
}

u32 tb_box_c(u64 el)
{
    const u64 st = TBG_ST_RW;
    if (rd32(st + TS_BUSY)) return 0;
    if (!rd8(el + 0x3c)) return 0;                            /* the element needs no drawing: the firmware leaves it */
    u64 r = rd64(el + 0x10);
    if (r == RECT(0, 0, 720, 480)) {
        if (rd32(st + TS_ACTIVE)) { wr32(st + TS_ACTIVE, 0); count(TS_NEXIT); }
        return 0;
    }
    if (rd32(el + 0x2c) || rd32(el + 0x30) != TBG_COLUMN_IDX || r != RECT(0, 0, 72, 480)) return 0;
    u64 body = rd64(st + TS_BODY);
    wr32(st + TS_ACTIVE, 1); wr32(st + TS_BUSY, 1);
    if (rd32(body + 8) & 1u) put(body + rd32(body + 16), rd32(body + 20), 0, 0, TBG_W, TBG_H);
    else region(0, 0, TBG_W, TBG_H);
    wr32(st + TS_BUSY, 0);
    count(TS_NFULL);
    return 0;
}

/* a rectangle of a surface was just made transparent (before a see-through colour is put on it): on the
   menu's screen, the picture goes back into it first, so the colour lies over one copy of the picture */
void tb_erase_c(u64 rect, u64 size, u32 wh)
{
    const u64 st = TBG_ST_RW;
    if (!rd32(st + TS_ACTIVE) || rd32(st + TS_BUSY)) return;
    if (!(wh & 0xffffu) || !(wh >> 16)) return;                         /* nothing was erased */
    if (rd16(size) != TBG_W || rd16(size + 2) != TBG_H) return;          /* another surface (the list's own) */
    s32 x0 = (s16)rd16(rect), y0 = (s16)rd16(rect + 2), x1 = (s16)rd16(rect + 4), y1 = (s16)rd16(rect + 6);
    if (x0 <= 0 && y0 <= 0 && x1 >= (s32)TBG_W && y1 >= (s32)TBG_H) {      /* the whole screen: the menu is over */
        wr32(st + TS_ACTIVE, 0); count(TS_NEXIT); return;
    }
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > (s32)TBG_W) x1 = TBG_W;
    if (y1 > (s32)TBG_H) y1 = TBG_H;
    if (x1 <= x0 || y1 <= y0) return;
    wr32(st + TS_BUSY, 1);
    region(x0, y0, x1, y1);
    wr32(st + TS_BUSY, 0);
    count(TS_NREST);
}
