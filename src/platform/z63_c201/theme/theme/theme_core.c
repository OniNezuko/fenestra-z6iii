/* Icon themes for the Nikon Z6III, firmware C2.01. SPDX-License-Identifier: MPL-2.0.
 *
 * The camera draws its icons (6,626 PNG images inside the firmware) through one table of
 * {flags, size, PNG address}. Table and images are in read-only memory, but the firmware reads the
 * table's address from a variable every time it looks an icon up. A theme file (a .Z6T file in FENESTRA\THEMES,
 * made on a PC by z6theme.py) holds new PNGs for some of the icons. Applying one:
 *   1. a block from the firmware's own heap gets a copy of the camera's table and the theme's images,
 *      and the copy's entries for those icons point at them (same size, same PNG kind as the original);
 *   2. the table variable is pointed at the copy (one 64-bit store);
 *   3. the icon-drawing function empties its cache of decoded icons, twice, so every icon is decoded
 *      again from the new table. That happens inside the drawing function, under the cache's own lock:
 *      a branch at its first instruction leads to a small handler in never-loaded memory (tcave.S).
 * "Original Nikon look" does the same with a plain copy of the camera's table. A block that another
 * one replaced is freed at a later change, once both flushes for its replacement were done.
 *
 * Colours: the firmware takes its colours from a palette of 561 RGBA values (0x43aa8950) and 12 gradients
 * (0x43aa9214), both found through variables as well. A theme's block holds copies with the theme's
 * values, and the variables point at them. Two small firmware functions read the palette directly; their
 * first instruction becomes a branch to stubs that read it through the variable (tpal.S).
 * Fonts: 24 font files ("hif") reached through a table variable (0xa0305f958) and a size table
 * (0xa0305f960). A theme's fonts are loaded once per power cycle and kept:
 * the firmware opens each font it draws with into a cache of 24 entries that is never emptied, keyed by
 * the font's address. Loading the same font again (same checksum and size) reuses the loaded copy, so
 * switching between themes costs no new entries; a font is not loaded while the cache is nearly full.
 * Layout: screens are built from arrays of 68-byte element templates in read-only memory (position on the
 * landscape and the portrait screen, colour numbers, element id). A screen finds its array through a
 * descriptor in the firmware's data, whose records pointer it reads whenever the screen is built. A theme's
 * layout changes go into a copy of the array (from the firmware's heap) and the descriptors' records pointers
 * are pointed at the copy (one 64-bit store each; the descriptor's other words are left alone). Copies are
 * never freed before the camera restarts (a screen may be building from one); the same copy is used again
 * when a theme with the same changes comes back. The change shows when the screen is built next. Only the
 * descriptors of the camera's screens (a list made from the firmware at build time) are ever changed, and
 * only an element's two rectangles. The handler page keeps its contents through the power switch but the
 * firmware's heap does not: on the first change after the firmware started, the lists of copies and fonts
 * kept there are dropped (after putting back any descriptor still pointing at an old copy).
 * Menu background (file version 4): a 720 x 480 picture behind the menus, kept in the theme's block as a whole
 * PNG and as tiles. Small handlers in a second page of never-loaded memory (tbg.S, tbg.c; 0x416fd000) are
 * reached from four firmware instructions: the filled-box draw (the whole picture is drawn just before the
 * menu's tab column, which every full menu redraw draws and no other screen does; a box over the whole screen
 * ends "menu on screen"), the end of the erase-to-transparent that a filled box runs before a see-through colour
 * (in the menu the picture goes back into the erased rectangle first, so the colour lies over one copy of it;
 * an erase of the whole screen, as leaving the menu does, ends "menu on screen"; boxes with rounded corners use
 * another erase, 0x403365a0, which the menus were not seen to use and which is not hooked), and the tab tiles' two colour
 * lookups (their opaque palette-0 background becomes the theme's colour). The handlers do nothing unless the theme in use
 * has a picture: the state words name the icon table of its block. The theme's palette makes the menu's
 * panels see-through.
 * Nothing is written to flash. When the firmware starts again it points the variables at its own tables,
 * and everything is original until a theme is applied again.
 */
#include "../common/host.h"
#include "fw_theme.h"
#include "tcave_blob.h"
#include "tbg.h"

/* the firmware's directory enumerator (file-service command 0x17), used to list the themes on the card.
   Its code words come from the firmware image (fw_theme.h), checked before every call */
#define FW_ENUM 0x402e3cc4UL
static const uint32_t sig_enum[FT_ENUM_WORDS] = FT_ENUM_INIT;

#ifndef THEME_HOST_HAS_LIBC                 /* for a host without them; Fenestra's SDK brings its own */
void *memset(void *d, int c, unsigned long n) { unsigned char *q = d; while (n--) *q++ = (unsigned char)c; return d; }
void *memcpy(void *d, const void *s, unsigned long n)
{ unsigned char *q = d; const unsigned char *r = s; while (n--) *q++ = *r++; return d; }
#endif

#define TBL_VAR     0xa0305f8c0UL      /* the icon table's address: a variable, read at every lookup */
#define STOCK_TBL   0x43315698UL       /* the camera's own table */
#define ICONS       6626u
#define ENTRY       24u
#define TBL_BYTES   (ICONS * ENTRY)
#define MASK_FLAG   0x100u
#define HOOK_ORIG   0xd106c3ffu        /* sub sp, sp, #0x1b0: the drawing function's first instruction */
#define TCAVE       0x416fe000UL       /* one page: magic, the handler at +0x40, the state words at +0x800 */
#define TCAVE_RW    0xa170fe000UL      /* the same page through its writable address */
#define TCAVE_MAGIC 0x4354365au        /* 'Z6TC' */
#define ST_REQ      (TCAVE_RW + 0x800)
#define ST_DONE     (TCAVE_RW + 0x804)
#define ST_FLUSHES  (TCAVE_RW + 0x808)
#define FILE_MAGIC  0x3154365au        /* 'Z6T1' */
#define COLR_MAGIC  0x524c4f43u        /* 'COLR' */
#define FONT_MAGIC  0x544e4f46u        /* 'FONT' */
#define LAYT_MAGIC  0x5459414cu        /* 'LAYT' */
#define BKGD_MAGIC  0x44474b42u        /* 'BKGD' */
#define BKGD_MAX    (4u << 20)
#define LREC        0x44u              /* one element template */
#define LREC_MAX    6000u
#define LARR_MAX    64u                /* arrays a theme may change */
#define LSLOT_MAX   256u               /* descriptors a theme may redirect */
#define LSLOTS_ARR  32u
#define LMOD_BYTES  36u                /* {index, 0, landscape rect, portrait rect, 4 colours} */
#define LSEC_MAX    (256u << 10)
#define ROD_LO      0x43000000UL       /* where the arrays are */
#define ROD_HI      0x45600000UL
#define DESC_LO     0x452a0000UL       /* where the descriptors are (file address) */
#define DESC_HI     0x452d0000UL
#define DATA_RW     0x9bd613000UL      /* file address + this = the descriptor in the running camera */
#define LREG        (TCAVE_RW + 0xb20) /* layout copies made since power-on: magic, count, bytes, then start, crc, address */
#define LREG_MAGIC  0x524c3654u        /* 'T6LR' */
#define LREG_MAX    64u
#define LREG_BYTES  (4u << 20)
#define LSL         (TCAVE_RW + 0x400) /* descriptors changed since power-on: magic, count, then slot (file address), array */
#define LSL_MAGIC   0x534c3654u        /* 'T6LS' */
#define LSL_MAX     120u
#define LRECT_LO    (-1024)
#define LRECT_HI    2047
#define PAL_TYPE    0xa0305f8d0UL      /* 0: the palette holds 32-bit colours */
#define PAL_VAR     0xa0305f8d8UL      /* the palette's address */
#define STOCK_PAL   0x43aa8950UL
#define PAL_N       561u
#define PAL_BYTES   2248u              /* 561 colours, rounded up to 8 */
#define GRAD_TYPE   0xa0305f900UL      /* 0x2000 */
#define GRAD_VAR    0xa0305f908UL      /* the gradients' address: 12 of 4 colours */
#define STOCK_GRAD  0x43aa9214UL
#define GRAD_N      12u
#define GRAD_BYTES  192u
#define FONT_VAR    0xa0305f958UL      /* the font table's address: 24 font files */
#define FSZ_VAR     0xa0305f960UL      /* their sizes: 24 words */
#define STOCK_FONT  0x42e99c88UL
#define STOCK_FSZ   0x42e99d48UL
#define FONTS       24u
#define FONT_MAX    (4u << 20)
#define FCACHE      0xa02fc0d80UL      /* the font cache: count, then 24 entries of 40 bytes from +0x10 */
#define FCACHE_ROOM 20u                /* fonts are not loaded when the cache would pass this */
#define FREG        (TCAVE_RW + 0x900) /* fonts loaded since power-on: magic, count, then crc, size, address */
#define FREG_MAGIC  0x52463654u        /* 'T6FR' */
#define FREG_MAX    32u
#define BLK_MAGIC   0x4254365au        /* 'Z6TB' */
#define BLK_HDR     0x80u
#define DATA_MAX    (12u << 20)
#define THEMES_MAX  16u
#define DIR_ENTRY   16u

static uint32_t rd32(uint64_t a) { return *(volatile const uint32_t *)(uintptr_t)a; }
static uint64_t rd64(uint64_t a) { return *(volatile const uint64_t *)(uintptr_t)a; }
static uint8_t rd8(uint64_t a) { return *(volatile const uint8_t *)(uintptr_t)a; }
static void wr32(uint64_t a, uint32_t v) { *(volatile uint32_t *)(uintptr_t)a = v; }
static void wr64(uint64_t a, uint64_t v) { *(volatile uint64_t *)(uintptr_t)a = v; }
static void dsb(void) { __asm__ volatile("dsb sy" ::: "memory"); }
static uint64_t ticks(void) { uint64_t v; __asm__ volatile("mrs %0, cntvct_el0" : "=r"(v)); return v; }
static uint32_t be32(uint64_t a) { return (uint32_t)rd8(a) << 24 | (uint32_t)rd8(a + 1) << 16 | (uint32_t)rd8(a + 2) << 8 | rd8(a + 3); }

static void *fw_alloc(uint32_t n) { return ((void *(*)(uint32_t))FT_ALLOC_AT)(n); }
static void fw_free(void *p) { ((void (*)(void *))FT_FREE_AT)(p); }

/* ---- text ---- */
static char *put(char *o, const char *s) { while (*s) *o++ = *s++; return o; }
static char *num(char *o, uint32_t u)
{
    char t[12]; int k = 0;
    do { t[k++] = (char)('0' + u % 10); u /= 10; } while (u);
    while (k) *o++ = t[--k];
    return o;
}
static char *snum(char *o, int32_t v) { if (v < 0) { *o++ = '-'; return num(o, (uint32_t)-v); } return num(o, (uint32_t)v); }
static char *hex(char *o, uint64_t v)
{
    int n = 1; while (n < 16 && (v >> (4 * n))) n++;
    *o++ = '0'; *o++ = 'x';
    while (n--) *o++ = "0123456789abcdef"[(v >> (4 * n)) & 15];
    return o;
}
static char g_log[2048]; static uint32_t g_len;
static void logline(const char *s)
{
    if (g_len + 3u > sizeof g_log) return;                       /* full: later lines are dropped */
    for (; *s && g_len + 3u < sizeof g_log; ++s) g_log[g_len++] = *s;
    g_log[g_len++] = '\r'; g_log[g_len++] = '\n';
}
static void logval(const char *what, int64_t v) { char b[80], *o = put(b, what); o = snum(o, (int32_t)v); *o = 0; logline(b); }
static void loghex(const char *what, uint64_t v) { char b[80], *o = put(b, what); o = hex(o, v); *o = 0; logline(b); }
static void log_save(const struct host *a)
{
    int fd = a->open("THEME.LOG", HOST_WRITE);
    if (fd < 0) return;
    uint32_t done = 0;
    while (done < g_len) { int w = a->write(fd, g_log + done, g_len - done); if (w <= 0) break; done += (uint32_t)w; }
    a->close(fd);
}

/* ---- checksums (zlib's CRC-32) ---- */
static uint32_t crc_tab[256];
static void crc_init(void)
{
    for (uint32_t n = 0; n < 256; n++) {
        uint32_t c = n;
        for (int k = 0; k < 8; k++) c = (c & 1u) ? 0xedb88320u ^ (c >> 1) : c >> 1;
        crc_tab[n] = c;
    }
}
static uint32_t crc_mem(uint32_t c, uint64_t p, uint32_t n)
{
    c = ~c;
    while (n--) c = crc_tab[(c ^ rd8(p++)) & 0xffu] ^ (c >> 8);
    return ~c;
}

/* ---- the firmware ---- */
static int mapped(uint64_t va, int write)
{
    uint64_t par;
    if (write) __asm__ volatile("at s1e1w, %1\n isb\n mrs %0, par_el1" : "=r"(par) : "r"(va));
    else __asm__ volatile("at s1e1r, %1\n isb\n mrs %0, par_el1" : "=r"(par) : "r"(va));
    return !(par & 1);
}
static uint32_t b_to(uint64_t from, uint64_t to) { return 0x14000000u | (uint32_t)(((to - from) >> 2) & 0x3ffffffu); }
/* the word at `at` as the firmware has it (from the checked sites), 0 when it is in none of them */
static uint32_t stock_word(uint64_t at)
{
    for (uint32_t i = 0; i < FT_NSITES; ++i) {
        uint64_t s0 = ft_site[3u * i];
        if (at >= s0 && at < s0 + 4u * ft_site[3u * i + 1u]) return ft_all_words[ft_site[3u * i + 2u] + (uint32_t)((at - s0) / 4u)];
    }
    return 0;
}
static int hook_word(uint64_t at)
{
    for (uint32_t i = 0; i < FT_NHOOKS; ++i) if (ft_hook[i] == at) return 1;
    return 0;
}
static int hooked(void) { return rd32(FT_DRAW_AT) == b_to(FT_DRAW_AT, TCAVE_DRAW); }
static int pal_hooked(void) { return rd32(FT_PAL1_AT) == b_to(FT_PAL1_AT, TPAL_1) && rd32(FT_PAL2_AT) == b_to(FT_PAL2_AT, TPAL_2); }
/* 1: the C2.01 code everywhere, the drawing function's first word (and the palette readers' first words)
   their own or our branch. 0: not this firmware. -1: one of those first words is something else.
   (The menu background's hooked words are checked when its handlers are put in: tbg_install.) */
static int fw_ok(void)
{
    for (uint32_t i = 0; i < FT_NSITES_CORE; ++i) {
        uint64_t at = ft_site[3u * i];
        uint32_t n = ft_site[3u * i + 1u], first = ft_site[3u * i + 2u];
        for (uint32_t k = 0; k < n; ++k)                 /* a handler's branch may stand in a hooked word: checked below */
            if (!hook_word(at + 4u * k) && rd32(at + 4u * k) != ft_all_words[first + k]) return 0;
    }
    uint32_t w = rd32(FT_DRAW_AT);
    if (w != HOOK_ORIG && !hooked()) return -1;
    uint32_t p1 = rd32(FT_PAL1_AT), p2 = rd32(FT_PAL2_AT);
    if (p1 != ft_all_words[FT_PAL1_FIRST] && p1 != b_to(FT_PAL1_AT, TPAL_1)) return -1;
    if (p2 != ft_all_words[FT_PAL2_FIRST] && p2 != b_to(FT_PAL2_AT, TPAL_2)) return -1;
    return 1;
}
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
/* never-written memory: all zero or the camera's power-on DRAM (0xFF with a few cleared bits) */
static int line_unwritten(uint64_t at)
{
    uint32_t cleared = 0, nonzero = 0;
    for (uint32_t i = 0; i < 64; ++i) {
        uint8_t v = rd8(at + i);
        if (v) nonzero = 1;
        for (uint8_t m = (uint8_t)~v; m; m &= (uint8_t)(m - 1)) ++cleared;
    }
    return !nonzero || cleared <= 96;
}
static int same_words(uint64_t at, const uint8_t *b, uint32_t n)
{
    for (uint32_t i = 0; i < n; i += 4) {
        uint32_t w = (uint32_t)b[i] | (uint32_t)b[i + 1] << 8 | (uint32_t)b[i + 2] << 16 | (uint32_t)b[i + 3] << 24;
        if (rd32(at + i) != w) return 0;
    }
    return 1;
}
static int blob_ours(void) { return same_words(TCAVE_BLOB_AT, tcave_blob, TCAVE_BLOB_LEN); }
/* the palette stubs in place and the two readers branching to them; 0 or a negative reason */
static int32_t pal_install(const struct host *a)
{
    if (pal_hooked()) return same_words(TPAL_BLOB_AT, tpal_blob, TPAL_BLOB_LEN) ? 0 : -27;
    if (!same_words(TPAL_BLOB_AT, tpal_blob, TPAL_BLOB_LEN)) {
        for (uint32_t i = 0; i < 0x200u; i += 64) if (!line_unwritten(TPAL_BLOB_AT + i)) return -28;
        int32_t q = cpatch(a, TPAL_BLOB_AT, tpal_blob, TPAL_BLOB_LEN);
        if (q) return q;
        if (!same_words(TPAL_BLOB_AT, tpal_blob, TPAL_BLOB_LEN)) return -29;
    }
    int32_t q;
    if (rd32(FT_PAL1_AT) != b_to(FT_PAL1_AT, TPAL_1) && (q = cpatch32(a, FT_PAL1_AT, b_to(FT_PAL1_AT, TPAL_1))) != 0) return q;
    if (rd32(FT_PAL2_AT) != b_to(FT_PAL2_AT, TPAL_2) && (q = cpatch32(a, FT_PAL2_AT, b_to(FT_PAL2_AT, TPAL_2))) != 0) return q;
    return pal_hooked() ? 0 : -29;
}
static void freg_init(void)
{
    if (rd32(FREG) == FREG_MAGIC && rd32(FREG + 4) <= FREG_MAX) return;
    for (uint32_t i = 0; i < 0x10u + 16u * FREG_MAX; i += 4) wr32(FREG + i, 0);
    wr32(FREG, FREG_MAGIC);
    dsb();
}
/* the handler in place and the drawing function branching to it; 0 or a negative reason */
static int32_t install(const struct host *a)
{
    if (hooked()) return blob_ours() && rd32(TCAVE) == TCAVE_MAGIC ? 0 : -20;
    if (!mapped(TCAVE, 0) || !mapped(TCAVE_RW, 1) || !mapped(TCAVE_RW + 0xfff, 1)) return -21;
    if (rd32(TCAVE) != TCAVE_MAGIC)
        for (uint32_t i = 0; i < 0x1000u; i += 64) if (!line_unwritten(TCAVE + i)) return -22;
    /* the two addresses of the page are one memory */
    uint32_t t = 0x6a000000u ^ (uint32_t)ticks();
    int32_t q = cpatch32(a, TCAVE + 0xff8, t);
    if (q) return q;
    if (rd32(TCAVE_RW + 0xff8) != t) return -23;
    wr32(TCAVE_RW + 0xffc, ~t);
    if (rd32(TCAVE + 0xffc) != ~t) return -24;
    /* nothing asked yet; the handler is not reached before the branch below */
    wr32(ST_REQ, 0); wr32(ST_DONE, 0); wr32(ST_FLUSHES, 0); dsb();
    if (!blob_ours()) {
        if ((q = cpatch(a, TCAVE_BLOB_AT, tcave_blob, TCAVE_BLOB_LEN)) != 0) return q;
        if (!blob_ours()) return -25;
    }
    if ((q = cpatch32(a, TCAVE, TCAVE_MAGIC)) != 0) return q;
    freg_init();
    uint32_t want = b_to(FT_DRAW_AT, TCAVE_DRAW);
    if ((q = cpatch32(a, FT_DRAW_AT, want)) != 0) return q;
    return rd32(FT_DRAW_AT) == want ? 0 : -26;
}

/* ---- the menu background handlers (their own page) ---- */
static int tbg_page_ours(void)
{
    return mapped(TBG_PAGE, 0) && mapped(TBG_ST_RW, 1) && rd32(TBG_PAGE) == TBG_PMAGIC && rd32(TBG_ST_RW + TS_MAGIC) == TBG_SMAGIC;
}
/* the background's sites hold the C2.01 code, apart from the words that may be our branches: 1 or 0 */
static int tbg_code_ok(void)
{
    for (uint32_t i = FT_NSITES_CORE; i < FT_NSITES; ++i) {
        uint64_t at = ft_site[3u * i];
        uint32_t n = ft_site[3u * i + 1u], first = ft_site[3u * i + 2u];
        for (uint32_t k = 0; k < n; ++k)
            if (!hook_word(at + 4u * k) && rd32(at + 4u * k) != ft_all_words[first + k]) return 0;
    }
    return 1;
}
static uint64_t tbg_site(int i)
{
    return i == 0 ? FT_HOOK_BOX : i == 1 ? FT_HOOK_ERASE : i == 2 ? FT_HOOK_TILES1 : FT_HOOK_TILES2;
}
static uint64_t tbg_handler(int i) { return i == 0 ? TB_BOX : i == 1 ? TB_ERASE : i == 2 ? TB_TILE1 : TB_TILE2; }
#define TBG_NSITES 4
static int32_t bg_why;                                  /* why the last background was left out */
/* the handlers and their state in place, the four spots branching to them; 0 or a negative reason */
static int32_t tbg_install(const struct host *a)
{
    int hooked_any = 0;
    if (!tbg_code_ok()) return -77;
    for (int i = 0; i < TBG_NSITES; ++i) {                     /* every spot the firmware's own or ours, before anything is written */
        uint32_t w = rd32(tbg_site(i));
        if (w == b_to(tbg_site(i), tbg_handler(i))) hooked_any = 1;
        else if (w != stock_word(tbg_site(i))) return -76;
    }
    if (!mapped(TBG_PAGE, 0) || !mapped(TBG_PAGE_RW, 1) || !mapped(TBG_PAGE_RW + 0xfff, 1)) return -70;
    int32_t q;
    if (rd32(TBG_PAGE) != TBG_PMAGIC) {
        if (hooked_any) return -73;
        for (uint32_t i = 0; i < 0x1000u; i += 64) if (!line_unwritten(TBG_PAGE + i)) return -71;
        uint32_t t = 0x6b000000u ^ (uint32_t)ticks();     /* the two addresses of the page are one memory */
        if ((q = cpatch32(a, TBG_PAGE + 0xff8, t)) != 0) return q;
        if (rd32(TBG_PAGE_RW + 0xff8) != t) return -72;
        wr32(TBG_PAGE_RW + 0xffc, ~t);
        if (rd32(TBG_PAGE + 0xffc) != ~t) return -72;
        for (uint32_t i = 0; i < TS_BYTES; i += 4) wr32(TBG_ST_RW + i, 0);
        dsb();
        if ((q = cpatch32(a, TBG_PAGE, TBG_PMAGIC)) != 0) return q;
    }
    if (rd32(TBG_ST_RW + TS_MAGIC) != TBG_SMAGIC) {       /* the state words before any branch can reach a handler */
        if (hooked_any) return -73;
        for (uint32_t i = 0; i < TS_BYTES; i += 4) wr32(TBG_ST_RW + i, 0);
        dsb(); wr32(TBG_ST_RW + TS_MAGIC, TBG_SMAGIC); dsb();
    }
    if (!same_words(TBG_BLOB_AT, tbg_blob, TBG_BLOB_LEN)) {
        if (hooked_any) return -73;                       /* other handlers in use: not changed under a running drawing */
        if ((q = cpatch(a, TBG_BLOB_AT, tbg_blob, TBG_BLOB_LEN)) != 0) return q;
        if (!same_words(TBG_BLOB_AT, tbg_blob, TBG_BLOB_LEN)) return -74;
    }
    for (int i = 0; i < TBG_NSITES; ++i) {
        uint64_t at = tbg_site(i); uint32_t want = b_to(at, tbg_handler(i));
        if (rd32(at) == want) continue;
        if ((q = cpatch32(a, at, want)) != 0) return q;
        if (rd32(at) != want) return -75;
    }
    return 0;
}
static int png_ok(uint64_t p, uint32_t size, uint32_t w, uint32_t h)
{
    return size >= 57 && rd32(p) == 0x474e5089u && rd32(p + 4) == 0x0a1a0a0du && be32(p + 8) == 13 && rd32(p + 12) == 0x52444849u
        && be32(p + 16) == w && be32(p + 20) == h && rd8(p + 24) == 8 && rd8(p + 25) == 6 && !rd8(p + 26) && !rd8(p + 27) && !rd8(p + 28);
}
/* the BKGD body at b (n bytes; its CRC already checked) as the handlers need it: 0, -66 (damaged), -67 (a PNG of
   another kind) or -68 (an older format: the tiled one of the first version 4 tool) */
static int32_t bkgd_check(uint64_t b, uint32_t n)
{
    if (n < TBG_BODY_HDR) return -66;
    uint32_t W = rd32(b) & 0xffffu, H = rd32(b) >> 16, fmt = rd32(b + 4) & 0xffffu, bpp = rd32(b + 4) >> 16, fl = rd32(b + 8), ti = rd32(b + 12);
    if (W != TBG_W || H != TBG_H) return -66;
    if (fmt != TBG_FORMAT || bpp != TBG_BPP) return -68;
    if ((fl & ~1u) || ti >= PAL_N) return -66;
    uint32_t off = rd32(b + 32), size = rd32(b + 36);                /* the pixels */
    if (off < TBG_BODY_HDR || off > n || size != TBG_W * TBG_H * TBG_BPP || size > n - off) return -66;
    if (fl & 1u) {                                                   /* the whole picture */
        off = rd32(b + 16); size = rd32(b + 20);
        if (off < TBG_BODY_HDR || off > n || size > n - off || (off & 3u)) return -66;
        if (!png_ok(b + off, size, TBG_W, TBG_H)) return -67;
        if (crc_mem(0, b + off, size) != rd32(b + 24)) return -66;
    }
    return 0;
}

/* ---- table blocks in the firmware's heap ---- */
struct blk {
    uint32_t magic, version;
    uint64_t self;               /* the block's own address */
    uint64_t prev;               /* the block this one replaced, until it is freed (0: none) */
    uint32_t icons;              /* icons the theme replaces */
    uint32_t bytes;              /* the whole block */
    uint32_t dir_crc;            /* the theme file's directory checksum; 0: the camera's own icons */
    uint32_t seq;                /* the flush request that came with the change to this block */
    char name[40];
    uint32_t colours;            /* palette and gradient values the theme sets */
    uint32_t fonts;              /* font slots the theme sets */
    uint32_t has;                /* 1: the palette and gradient copies are in use, 2: the font tables are */
    uint32_t rsv;
};
/* version 3: after B_END, the descriptors this block redirected: count, then {descriptor, stock records, copy} */
/* after the header and the icon table: the palette, the gradients, the font table and sizes in use, and
   the font table and sizes the theme's fonts were put into (the camera's, or another tool's) */
#define B_PAL   (BLK_HDR + TBL_BYTES)
#define B_GRAD  (B_PAL + PAL_BYTES)
#define B_FONT  (B_GRAD + GRAD_BYTES)
#define B_FSZ   (B_FONT + FONTS * 8u)
#define B_BFONT (B_FSZ + FONTS * 4u)
#define B_BFSZ  (B_BFONT + FONTS * 8u)
#define B_END   (B_BFSZ + FONTS * 4u)
#define B_LAY   B_END
#define B_LAYEND (B_LAY + 16u + 24u * LSLOT_MAX)
static volatile struct blk *ours(uint64_t at)
{
    if (!at || (at & 7u) || !mapped(at, 1) || !mapped(at + B_END - 1, 1)) return 0;
    volatile struct blk *b = (volatile struct blk *)(uintptr_t)at;
    return b->magic == BLK_MAGIC && b->self == at ? b : 0;
}
/* the block behind the current table, 0 for the camera's own table, -1 for a table that is not ours */
static int64_t current(void)
{
    uint64_t t = rd64(TBL_VAR);
    if (t == STOCK_TBL) return 0;
    return ours(t - BLK_HDR) ? (int64_t)(t - BLK_HDR) : -1;
}
static uint32_t free_chain(uint64_t p)
{
    uint32_t n = 0;
    for (volatile struct blk *b; p && (b = ours(p)) != 0 && n < 64; ++n) {
        uint64_t next = b->prev;
        b->magic = 0; dsb();
        fw_free((void *)(uintptr_t)p);
        p = next;
    }
    return n;
}

/* ---- theme files ---- */
struct thdr {
    uint32_t magic, version, hdr, count, table_crc, icons, data_off, data_bytes, data_crc, dir_crc, flags;
    uint32_t bkgd_off;                            /* version 4: where the background section starts; 0: none */
    char name[40], author[24];
    uint32_t colr_off, font_off, layt_off;        /* version 2: where the colour and font sections start, version 3: the layout section; 0: none */
    uint32_t tail_crc;                            /* checksum of everything after the icon data (version 2 and 3; 0 in older files) */
};
struct shdr { uint32_t magic, count, crc, bytes; };   /* a section's header */
/* what identifies a theme in the menu and in the block: 0 is the camera's own look */
static uint32_t theme_id(const struct thdr *h) { return (h->dir_crc ^ h->colr_off ^ (h->font_off << 1) ^ (h->layt_off << 2) ^ h->tail_crc) | 1u; }
struct tdir { uint16_t index, kind; uint32_t off, size, crc; };

static int read_exact(const struct host *a, int fd, uint64_t dst, uint32_t n)
{
    while (n) {
        uint32_t k = n < 256u ? n : 256u;
        int g = a->read(fd, (void *)(uintptr_t)dst, k);
        if (g <= 0 || (uint32_t)g > k) return -1;
        dst += (uint32_t)g; n -= (uint32_t)g;
    }
    return 0;
}
static int read_header(const struct host *a, const char *path, struct thdr *h)
{
    int fd = a->open(path, HOST_READ);
    if (fd < 0) return -30;
    int r = read_exact(a, fd, (uint64_t)(uintptr_t)h, sizeof *h);
    a->close(fd);
    if (r) return -31;
    if (h->magic != FILE_MAGIC || h->version < 1 || h->version > 4 || h->hdr != sizeof *h) return -32;
    if (h->icons != ICONS || h->table_crc != FT_TABLE_CRC) return -33;      /* made for another firmware */
    if (h->version == 1) h->colr_off = h->font_off = 0;
    if (h->version < 3) h->layt_off = 0;
    if (h->version < 4) h->bkgd_off = 0;
    if (h->version < 2) h->tail_crc = 0;
    if (!h->count && !h->colr_off && !h->font_off && !h->layt_off && !h->bkgd_off) return -34;
    if (h->count > ICONS || h->data_bytes > DATA_MAX || h->data_off < h->hdr + h->count * DIR_ENTRY) return -34;
    if ((h->colr_off && h->colr_off < h->data_off + h->data_bytes) || (h->font_off && h->font_off < h->data_off + h->data_bytes)) return -34;
    if (h->layt_off && h->layt_off < h->data_off + h->data_bytes) return -34;
    if (h->bkgd_off && h->bkgd_off < h->data_off + h->data_bytes) return -34;
    return 0;
}
static void clean_name(char *d, const char *s, uint32_t cap)
{
    uint32_t n = 0;
    for (; n + 1 < cap && s[n]; n++) d[n] = (s[n] >= 0x20 && s[n] < 0x7f) ? s[n] : '?';
    d[n] = 0;
}

/* ---- fonts loaded since power-on (kept: the font cache may hold them) ---- */
#define HIF_MAGIC 0x01666968u            /* "hif" 1 */
static uint64_t freg_find(uint32_t crc, uint32_t size)
{
    uint32_t n = rd32(FREG + 4);
    for (uint32_t i = 0; i < n && i < FREG_MAX; i++) {
        uint64_t e = FREG + 0x10u + 16u * i, p = rd64(e + 8);
        if (rd32(e) != crc || rd32(e + 4) != size || !p || (p & 7u)) continue;
        if (mapped(p, 0) && mapped(p + size - 1, 0) && rd32(p) == HIF_MAGIC && crc_mem(0, p, size) == crc) return p;
    }
    return 0;
}
static int freg_add(uint32_t crc, uint32_t size, uint64_t p)
{
    uint32_t n = rd32(FREG + 4);
    if (n >= FREG_MAX) return -1;
    uint64_t e = FREG + 0x10u + 16u * n;
    wr32(e, crc); wr32(e + 4, size); wr64(e + 8, p); dsb();
    wr32(FREG + 4, n + 1); dsb();
    return 0;
}
static uint32_t fcache_count(void) { uint32_t n = rd32(FCACHE); return n > 24u ? 24u : n; }
static int fcache_has(uint32_t slot, uint64_t font)
{
    uint32_t n = fcache_count();
    for (uint32_t i = 0; i < n; i++) {
        uint64_t e = FCACHE + 0x10u + 40u * i;
        if (rd64(e) && rd32(e + 8) == slot && rd64(e + 0x10) == font) return 1;
    }
    return 0;
}
/* the font table and sizes at fv/sv usable as a base: 24 mapped "hif" files of sane size */
static int fonts_sane(uint64_t fv, uint64_t sv)
{
    if (!fv || !sv || (fv & 7u) || (sv & 3u) || !mapped(fv, 0) || !mapped(fv + FONTS * 8u - 1, 0) || !mapped(sv, 0) || !mapped(sv + FONTS * 4u - 1, 0)) return 0;
    for (uint32_t i = 0; i < FONTS; i++) {
        uint64_t p = rd64(fv + 8u * i); uint32_t z = rd32(sv + 4u * i);
        if (!p || !z || z > FONT_MAX || !mapped(p, 0) || rd32(p) != HIF_MAGIC) return 0;
    }
    return 1;
}
static int read_at(const struct host *a, int fd, uint32_t off, uint64_t dst, uint32_t n)
{
    if (a->seek(fd, off) != (int)off) return -1;
    return read_exact(a, fd, dst, n);
}

/* ---- layout copies made since power-on (kept: a screen may be building from one) ---- */
static void lreg_init(void)
{
    if (rd32(LREG) == LREG_MAGIC && rd32(LREG + 4) <= LREG_MAX) return;
    for (uint32_t i = 0; i < 0x10u + 16u * LREG_MAX; i += 4) wr32(LREG + i, 0);
    wr32(LREG, LREG_MAGIC);
    dsb();
}
static uint32_t lbytes(uint32_t nrec) { return ((nrec + 1u) * LREC + 15u) & ~15u; }
/* a copy of the array at `start` made since power-on, 0: none. With crc 0 any copy of that array. */
static uint64_t lreg_find(uint32_t start, uint32_t nrec, uint32_t crc)
{
    uint32_t n = rd32(LREG + 4);
    for (uint32_t i = 0; i < n && i < LREG_MAX; i++) {
        uint64_t e = LREG + 0x10u + 16u * i, p = rd64(e + 8);
        if (rd32(e) != start || (crc && rd32(e + 4) != crc) || !p || (p & 7u)) continue;
        if (!mapped(p, 0) || !mapped(p + (nrec + 1u) * LREC - 1, 0)) continue;
        if (crc && crc_mem(0, p, (nrec + 1u) * LREC) != crc) continue;
        return p;
    }
    return 0;
}
static int lreg_is_copy(uint32_t start, uint64_t p)
{
    uint32_t n = rd32(LREG + 4);
    for (uint32_t i = 0; i < n && i < LREG_MAX; i++)
        if (rd32(LREG + 0x10u + 16u * i) == start && rd64(LREG + 0x10u + 16u * i + 8) == p) return 1;
    return 0;
}
static int lreg_add(uint32_t start, uint32_t crc, uint64_t p, uint32_t bytes)
{
    uint32_t n = rd32(LREG + 4);
    if (n >= LREG_MAX || rd32(LREG + 8) + bytes > LREG_BYTES) return -1;
    uint64_t e = LREG + 0x10u + 16u * n;
    wr32(e, start); wr32(e + 4, crc); wr64(e + 8, p); dsb();
    wr32(LREG + 8, rd32(LREG + 8) + bytes); wr32(LREG + 4, n + 1); dsb();
    return 0;
}
/* the camera's own layout descriptor at `slot` (file address): its array and records, 0 if it is none */
static uint32_t lay_known(uint32_t slot, uint32_t *nrec)
{
    uint32_t lo = 0, hi = FT_LAY_N;
    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2u, v = ft_lay[3u * mid];
        if (v == slot) { *nrec = ft_lay[3u * mid + 2u]; return ft_lay[3u * mid + 1u]; }
        if (v < slot) lo = mid + 1u; else hi = mid;
    }
    return 0;
}
/* descriptors changed since power-on (whatever block or program version did it) */
static void lsl_init(void)
{
    if (rd32(LSL) == LSL_MAGIC && rd32(LSL + 4) <= LSL_MAX) return;
    for (uint32_t i = 0; i < 0x10u + 8u * LSL_MAX; i += 4) wr32(LSL + i, 0);
    wr32(LSL, LSL_MAGIC);
    dsb();
}
static int lsl_add(uint32_t slot, uint32_t start)
{
    uint32_t n = rd32(LSL + 4);
    for (uint32_t i = 0; i < n && i < LSL_MAX; i++) if (rd32(LSL + 0x10u + 8u * i) == slot) return 0;
    if (n >= LSL_MAX) return -1;
    wr32(LSL + 0x10u + 8u * n, slot); wr32(LSL + 0x10u + 8u * n + 4, start); dsb();
    wr32(LSL + 4, n + 1); dsb();
    return 0;
}
/* keep only the entries whose descriptor holds one of our copies now (the others have nothing to put back) */
static void lsl_compact(void)
{
    uint32_t n = rd32(LSL + 4), k = 0;
    for (uint32_t i = 0; i < n && i < LSL_MAX; i++) {
        uint32_t sl = rd32(LSL + 0x10u + 8u * i), st = rd32(LSL + 0x10u + 8u * i + 4), nr;
        if (!st || lay_known(sl, &nr) != st || !lreg_is_copy(st, rd64(sl + DATA_RW))) continue;
        wr32(LSL + 0x10u + 8u * k, sl); wr32(LSL + 0x10u + 8u * k + 4, st); ++k;
    }
    dsb(); wr32(LSL + 4, k); dsb();
}
/* the first change since the firmware started: the copies and fonts listed in the handler page were in the
   heap of the last run. Descriptors still pointing at such a copy go back to the camera's arrays first. */
static uint32_t lists_restart(void)
{
    uint32_t back = 0;
    lreg_init(); lsl_init();
    uint32_t n = rd32(LSL + 4);
    for (uint32_t i = 0; i < n && i < LSL_MAX; i++) {
        uint32_t sl = rd32(LSL + 0x10u + 8u * i), st = rd32(LSL + 0x10u + 8u * i + 4), nr;
        if (lay_known(sl, &nr) != st || !st) continue;
        uint64_t v = rd64(sl + DATA_RW);
        if (v != st && lreg_is_copy(st, v)) { wr64(sl + DATA_RW, st); ++back; }
    }
    dsb();
    wr32(LREG + 4, 0); wr32(LREG + 8, 0); wr32(LSL + 4, 0); wr32(FREG + 4, 0);
    dsb();
    return back;
}

/* Load `path` (0: the camera's own look) into a new block and switch to it. 0 or a negative reason.
   *warn gets 1 when the theme's fonts were left out (font cache nearly full), 2 when its colours were
   (another tool changed the palette), 4 when a font could not be loaded, 8 when a screen's layout was left
   out because another tool changed that screen, 16 when layout was left out for want of memory, 32 when the
   menu background was left out (its handlers could not be put in). */
static int32_t apply(const struct host *a, const char *path, const char *shown, uint32_t *warn)
{
    *warn = 0;
    int f = fw_ok();
    if (f == 0) return -1;
    if (f < 0) return -2;
    if (crc_mem(0, STOCK_TBL, TBL_BYTES) != FT_TABLE_CRC) return -3;
    if (crc_mem(0, STOCK_PAL, PAL_N * 4u) != FT_PAL_CRC || crc_mem(0, STOCK_GRAD, GRAD_BYTES) != FT_GRAD_CRC) return -3;
    if (crc_mem(crc_mem(0, STOCK_FONT, FONTS * 8u), STOCK_FSZ, FONTS * 4u) != FT_FONT_CRC) return -3;
    int64_t cur = current();
    if (cur < 0) return -4;                                    /* another tool's table: leave it */
    int32_t q = install(a);
    if (q) return q;
    freg_init(); lreg_init(); lsl_init();
    if (cur == 0) { uint32_t back = lists_restart(); logval("first change since the camera started; descriptors put back ", (int32_t)back); }

    struct thdr h; memset(&h, 0, sizeof h);
    struct shdr cs, fs, ls, gs; memset(&cs, 0, sizeof cs); memset(&fs, 0, sizeof fs); memset(&ls, 0, sizeof ls); memset(&gs, 0, sizeof gs);
    int fd = -1;
    if (path) {
        if ((q = read_header(a, path, &h)) != 0) return q;
        fd = a->open(path, HOST_READ);
        if (fd < 0) return -30;
        int bad = 0;
        if (h.colr_off && (read_at(a, fd, h.colr_off, (uint64_t)(uintptr_t)&cs, sizeof cs) || cs.magic != COLR_MAGIC
                           || !cs.count || cs.count > PAL_N + GRAD_N * 4u || cs.bytes != cs.count * 8u)) bad = -39;
        if (!bad && h.font_off && (read_at(a, fd, h.font_off, (uint64_t)(uintptr_t)&fs, sizeof fs) || fs.magic != FONT_MAGIC
                           || !fs.count || fs.count > FONTS || fs.bytes != fs.count * 16u)) bad = -39;
        if (!bad && h.layt_off && (read_at(a, fd, h.layt_off, (uint64_t)(uintptr_t)&ls, sizeof ls) || ls.magic != LAYT_MAGIC
                           || !ls.count || ls.count > LARR_MAX || ls.bytes < 24u || ls.bytes > LSEC_MAX || (ls.bytes & 3u))) bad = -61;
        if (!bad && h.bkgd_off && (read_at(a, fd, h.bkgd_off, (uint64_t)(uintptr_t)&gs, sizeof gs) || gs.magic != BKGD_MAGIC
                           || !gs.count || gs.bytes < TBG_BODY_HDR || gs.bytes > BKGD_MAX || (gs.bytes & 3u))) bad = -65;
        if (bad) { a->close(fd); return bad; }
    }
    uint32_t dir_bytes = (h.count * DIR_ENTRY + 15u) & ~15u;
    uint32_t data_bytes = (h.data_bytes + 15u) & ~15u;
    uint32_t lpad = (ls.bytes + 7u) & ~7u;
    uint32_t gpad = gs.count ? ((gs.bytes + 7u) & ~7u) + TBG_SCR_BYTES : 0;   /* the background and the handlers' work area */
    uint32_t total = B_LAYEND + dir_bytes + data_bytes + cs.bytes + fs.bytes + lpad + gpad;
    uint64_t at = (uint64_t)(uintptr_t)fw_alloc(total);
    loghex("block ", at); logval("bytes ", (int32_t)total);
    if (!at) { if (fd >= 0) a->close(fd); return -40; }
    if ((at & 7u) || !mapped(at, 1) || !mapped(at + total - 1, 1)) { fw_free((void *)(uintptr_t)at); if (fd >= 0) a->close(fd); return -41; }
    volatile struct blk *b = (volatile struct blk *)(uintptr_t)at;
    b->magic = 0;
    uint64_t tbl = at + BLK_HDR, dir = at + B_LAYEND, data = dir + dir_bytes, cl = data + data_bytes, fdir = cl + cs.bytes, lsec = fdir + fs.bytes;
    uint64_t bsec = lsec + lpad, bscr = bsec + ((gs.bytes + 7u) & ~7u);
    wr32(at + B_LAY, 0);
    for (uint32_t i = 0; i < TBL_BYTES; i += 8) wr64(tbl + i, rd64(STOCK_TBL + i));
    for (uint32_t i = 0; i < PAL_N * 4u; i += 4) wr32(at + B_PAL + i, rd32(STOCK_PAL + i));
    for (uint32_t i = 0; i < GRAD_BYTES; i += 4) wr32(at + B_GRAD + i, rd32(STOCK_GRAD + i));
    if (crc_mem(0, tbl, TBL_BYTES) != FT_TABLE_CRC || crc_mem(0, at + B_PAL, PAL_N * 4u) != FT_PAL_CRC) { fw_free((void *)(uintptr_t)at); if (fd >= 0) a->close(fd); return -42; }

    uint32_t replaced = 0, colours = 0, fonts = 0;
    int bad = 0;
    if (path) {
        if (h.count) {
            if (read_at(a, fd, h.hdr, dir, h.count * DIR_ENTRY)) bad = -35;
            if (!bad && read_at(a, fd, h.data_off, data, h.data_bytes)) bad = -36;
            if (!bad && crc_mem(0, dir, h.count * DIR_ENTRY) != h.dir_crc) bad = -37;
            if (!bad && crc_mem(0, data, h.data_bytes) != h.data_crc) bad = -38;
        }
        for (uint32_t k = 0; !bad && k < h.count; ++k) {
            uint64_t e = dir + k * DIR_ENTRY;
            uint32_t idx = rd32(e) & 0xffffu, kind = rd32(e) >> 16, off = rd32(e + 4), size = rd32(e + 8), crc = rd32(e + 12);
            if (idx >= ICONS || off > h.data_bytes || size > h.data_bytes - off || size < 33) { bad = -50; break; }
            uint64_t png = data + off, st = rd64(STOCK_TBL + idx * ENTRY + 16);
            uint32_t sflags = rd32(STOCK_TBL + idx * ENTRY);
            if (rd32(png) != 0x474e5089u || rd32(png + 4) != 0x0a1a0a0du || be32(png + 8) != 13 || rd32(png + 12) != 0x52444849u) { bad = -51; break; }
            if (be32(png + 16) != be32(st + 16) || be32(png + 20) != be32(st + 20)) { bad = -52; break; }        /* width, height */
            if (rd8(png + 24) != rd8(st + 24) || rd8(png + 25) != rd8(st + 25) || rd8(png + 28)) { bad = -53; break; }   /* depth, colour type, no interlace */
            if (kind != !!(sflags & MASK_FLAG)) { bad = -54; break; }
            if (crc_mem(0, png, size) != crc) { bad = -55; break; }
            wr32(tbl + idx * ENTRY + 4, size);
            wr64(tbl + idx * ENTRY + 16, png);
            ++replaced;
        }
        /* colours: {table, index, RGBA}: table 0 the palette, 1 the gradients (4 colours each) */
        if (!bad && cs.count) {
            if (read_at(a, fd, h.colr_off + 16u, cl, cs.bytes) || crc_mem(0, cl, cs.bytes) != cs.crc) bad = -56;
            for (uint32_t k = 0; !bad && k < cs.count; ++k) {
                uint32_t w = rd32(cl + 8u * k), t = w & 0xffffu, i = w >> 16, v = rd32(cl + 8u * k + 4);
                if (t == 0 && i < PAL_N) wr32(at + B_PAL + 4u * i, v);
                else if (t == 1 && i < GRAD_N * 4u) wr32(at + B_GRAD + 4u * i, v);
                else { bad = -57; break; }
                ++colours;
            }
        }
        if (!bad && fs.count && (read_at(a, fd, h.font_off + 16u, fdir, fs.bytes) || crc_mem(0, fdir, fs.bytes) != fs.crc)) bad = -58;
        for (uint32_t k = 0; !bad && k < fs.count; ++k) {
            uint32_t slot = rd32(fdir + 16u * k), off = rd32(fdir + 16u * k + 4), size = rd32(fdir + 16u * k + 8);
            if (slot >= FONTS) bad = -59;
            else if (off & 0x80000000u) { if ((off & 0xffu) >= FONTS) bad = -59; }
            else if (size < 64 || size > FONT_MAX || off < 16u + fs.bytes) bad = -59;
            for (uint32_t j = 0; !bad && j < k; ++j) if (rd32(fdir + 16u * j) == slot) bad = -59;
        }
        /* the layout section, all of it, before anything is loaded: a refused theme leaves nothing behind */
        if (!bad && ls.count) {
            if (read_at(a, fd, h.layt_off + 16u, lsec, ls.bytes) || crc_mem(0, lsec, ls.bytes) != ls.crc) bad = -61;
            uint32_t o = 0, slots = 0;
            for (uint32_t k = 0; !bad && k < ls.count; ++k) {           /* pass 1: every entry sane, the camera's arrays as expected */
                if (o + 24u > ls.bytes) { bad = -61; break; }
                uint32_t start = rd32(lsec + o), nrec = rd32(lsec + o + 4) & 0xffffu, ns = rd32(lsec + o + 4) >> 16;
                uint32_t scrc = rd32(lsec + o + 8), nm = rd32(lsec + o + 12) & 0xffffu;
                if (start < ROD_LO || start >= ROD_HI || (start & 3u) || !nrec || nrec > LREC_MAX || !ns || ns > LSLOTS_ARR || !nm || nm > nrec) { bad = -62; break; }
                if (o + 24u + 4u * ns + LMOD_BYTES * nm > ls.bytes) { bad = -61; break; }
                if (!mapped(start, 0) || !mapped(start + (nrec + 1u) * LREC - 1, 0)) { bad = -62; break; }
                if (crc_mem(0, start, (nrec + 1u) * LREC) != scrc || rd32(start + nrec * LREC + 4)) { bad = -63; break; }
                for (uint32_t j = 0; !bad && j < ns; ++j) {       /* one of the camera's descriptors of this very array, once */
                    uint32_t sl = rd32(lsec + o + 24u + 4u * j), nr = 0;
                    if (sl < DESC_LO || sl >= DESC_HI || (sl & 7u) || !mapped(sl + DATA_RW, 1) || lay_known(sl, &nr) != start || nr != nrec) bad = -62;
                    uint32_t o2 = 0;
                    for (uint32_t k2 = 0; !bad && k2 < k; ++k2) {   /* not in an earlier entry, nor its array */
                        uint32_t ns2 = rd32(lsec + o2 + 4) >> 16, nm2 = rd32(lsec + o2 + 12) & 0xffffu;
                        if (rd32(lsec + o2) == start) bad = -62;
                        for (uint32_t j2 = 0; j2 < ns2; ++j2) if (rd32(lsec + o2 + 24u + 4u * j2) == sl) bad = -62;
                        o2 += 24u + 4u * ns2 + LMOD_BYTES * nm2;
                    }
                    for (uint32_t j2 = 0; j2 < j; ++j2) if (rd32(lsec + o + 24u + 4u * j2) == sl) bad = -62;
                }
                uint64_t m = lsec + o + 24u + 4u * ns;
                for (uint32_t j = 0; !bad && j < nm; ++j) {
                    uint32_t idx = rd32(m + LMOD_BYTES * j) & 0xffffu;
                    if (idx >= nrec) bad = -62;
                    for (uint32_t c = 0; c < 8; ++c) {
                        int32_t v = (int16_t)(rd32(m + LMOD_BYTES * j + 4u + 4u * (c / 2u)) >> (16u * (c & 1u)));
                        if (v < LRECT_LO || v > LRECT_HI) bad = -62;
                    }
                }
                slots += ns;
                o += 24u + 4u * ns + LMOD_BYTES * nm;
            }
            if (!bad && (o != ls.bytes || slots > LSLOT_MAX)) bad = -61;
        }
        /* the background, all of it */
        if (!bad && gs.count) {
            if (read_at(a, fd, h.bkgd_off + 16u, bsec, gs.bytes) || crc_mem(0, bsec, gs.bytes) != gs.crc) bad = -65;
            else bad = bkgd_check(bsec, gs.bytes);
            if (!bad) for (uint32_t i = 0; i < 256u; ++i) wr32(bscr + 4u * i, crc_tab[i]);   /* the handlers' CRC table */
        }
        if (bad) { a->close(fd); logval("entry ", (int32_t)replaced); fw_free((void *)(uintptr_t)at); return bad; }
    }

    /* the fonts: the base the theme's fonts go into */
    volatile struct blk *cb = cur > 0 ? ours((uint64_t)cur) : 0;
    uint64_t fv = rd64(FONT_VAR), sv = rd64(FSZ_VAR);
    int font_ours = cb && (cb->has & 2u) && fv == (uint64_t)cur + B_FONT && sv == (uint64_t)cur + B_FSZ;
    int font_stock = fv == STOCK_FONT && sv == STOCK_FSZ;
    uint64_t bf = font_ours ? (uint64_t)cur + B_BFONT : fv, bs = font_ours ? (uint64_t)cur + B_BFSZ : sv;
    int base_ok = font_ours || font_stock || fonts_sane(fv, sv);
    if (base_ok) {
        for (uint32_t i = 0; i < FONTS; i++) {
            wr64(at + B_BFONT + 8u * i, rd64(bf + 8u * i)); wr32(at + B_BFSZ + 4u * i, rd32(bs + 4u * i));
            wr64(at + B_FONT + 8u * i, rd64(bf + 8u * i)); wr32(at + B_FSZ + 4u * i, rd32(bs + 4u * i));
        }
    }
    logval("fonts in theme ", (int32_t)fs.count); logval("font cache ", (int32_t)rd32(FCACHE));
    if (fs.count && !base_ok) { *warn |= 4; logline("fonts: the font table is another tool's and not as expected"); }
    if (fs.count && base_ok) {
        /* how many new cache entries the theme's fonts can take; fonts loaded before are found again */
        uint32_t need = 0;
        for (uint32_t k = 0; k < fs.count; ++k) {
            uint32_t slot = rd32(fdir + 16u * k), off = rd32(fdir + 16u * k + 4), size = rd32(fdir + 16u * k + 8), crc = rd32(fdir + 16u * k + 12);
            uint64_t p = (off & 0x80000000u) ? rd64(STOCK_FONT + 8u * (off & 0xffu)) : freg_find(crc, size);
            if (!p || !fcache_has(slot, p)) ++need;
        }
        logval("font cache entries needed ", (int32_t)need);
        if (fcache_count() + need > FCACHE_ROOM) *warn |= 1;
        else for (uint32_t k = 0; k < fs.count; ++k) {
            uint32_t slot = rd32(fdir + 16u * k), off = rd32(fdir + 16u * k + 4), size = rd32(fdir + 16u * k + 8), crc = rd32(fdir + 16u * k + 12);
            uint64_t p;
            if (off & 0x80000000u) { p = rd64(STOCK_FONT + 8u * (off & 0xffu)); size = rd32(STOCK_FSZ + 4u * (off & 0xffu)); }
            else if ((p = freg_find(crc, size)) == 0) {
                p = (uint64_t)(uintptr_t)fw_alloc((size + 15u) & ~15u);
                if (!p || (p & 7u) || !mapped(p, 1) || !mapped(p + size - 1, 1)) { if (p) fw_free((void *)(uintptr_t)p); *warn |= 4; continue; }
                if (read_at(a, fd, h.font_off + off, p, size) || rd32(p) != HIF_MAGIC || crc_mem(0, p, size) != crc || freg_add(crc, size, p)) {
                    fw_free((void *)(uintptr_t)p); *warn |= 4; continue;
                }
                loghex("font loaded ", p);
            }
            wr64(at + B_FONT + 8u * slot, p); wr32(at + B_FSZ + 4u * slot, size);
            ++fonts;
        }
    }
    /* the layout copies (the section was checked with the icons, before any font was loaded) */
    uint32_t lnew = 0, lsame = 0, larr = 0, lset = 0;
    if (!bad && ls.count) {
        lsl_compact();                                          /* screens back at the camera's array need no entry */
        uint32_t o = 0;
        for (uint32_t k = 0; !bad && k < ls.count; ++k) {           /* pass 2: the copies */
            uint32_t start = rd32(lsec + o), nrec = rd32(lsec + o + 4) & 0xffffu, ns = rd32(lsec + o + 4) >> 16, nm = rd32(lsec + o + 12) & 0xffffu;
            uint64_t m = lsec + o + 24u + 4u * ns;
            uint32_t nb = lbytes(nrec);
            uint64_t cp = (uint64_t)(uintptr_t)fw_alloc(nb);
            if (!cp || (cp & 7u) || !mapped(cp, 1) || !mapped(cp + nb - 1, 1)) { if (cp) fw_free((void *)(uintptr_t)cp); *warn |= 16; o += 24u + 4u * ns + LMOD_BYTES * nm; continue; }
            for (uint32_t i = 0; i < (nrec + 1u) * LREC; i += 4) wr32(cp + i, rd32(start + i));
            for (uint32_t j = 0; j < nm; ++j) {
                uint64_t e = m + LMOD_BYTES * j, r = cp + LREC * (rd32(e) & 0xffffu);
                for (uint32_t i = 0; i < 16u; i += 4) wr32(r + 0x18u + i, rd32(e + 4u + i));          /* the two rectangles, nothing else */
            }
            dsb();
            uint32_t ccrc = crc_mem(0, cp, (nrec + 1u) * LREC);
            uint64_t old = lreg_find(start, nrec, ccrc);
            if (old == cp) ++lnew;                                   /* a stale entry naming this very block: it is ours now */
            else if (old) { fw_free((void *)(uintptr_t)cp); cp = old; ++lsame; }
            else if (lreg_add(start, ccrc, cp, nb)) { fw_free((void *)(uintptr_t)cp); *warn |= 16; o += 24u + 4u * ns + LMOD_BYTES * nm; continue; }
            else { ++lnew; if (lnew <= 8u) loghex("layout copy ", cp); }
            for (uint32_t j = 0; j < ns; ++j) {
                uint32_t sl = rd32(lsec + o + 24u + 4u * j);
                if (lsl_add(sl, start)) { *warn |= 16; continue; }
                uint32_t n = rd32(at + B_LAY);
                uint64_t e = at + B_LAY + 16u + 24u * n;
                wr64(e, (uint64_t)sl + DATA_RW); wr64(e + 8, start); wr64(e + 16, cp);
                wr32(at + B_LAY, n + 1);
            }
            ++larr;
            o += 24u + 4u * ns + LMOD_BYTES * nm;
        }
    }
    if (fd >= 0) a->close(fd);

    /* the menu background's handlers (they stay; they do nothing while the theme in use has no picture) */
    uint32_t bgok = 0;
    if (gs.count) {
        if ((q = tbg_install(a)) != 0) { logval("background handlers: not put in, ", q); *warn |= 32; bg_why = q; }
        else bgok = 1;
    }

    /* colours: only when the palette is the camera's or ours */
    int pal_ours = cb && (cb->has & 1u) && rd64(PAL_VAR) == (uint64_t)cur + B_PAL && rd64(GRAD_VAR) == (uint64_t)cur + B_GRAD;
    int pal_stock = rd64(PAL_VAR) == STOCK_PAL && rd64(GRAD_VAR) == STOCK_GRAD;
    int pal_free = (pal_ours || pal_stock) && rd32(PAL_TYPE) == 0 && rd32(GRAD_TYPE) == 0x2000u;
    uint32_t has = 0;
    if (colours) {
        if (!pal_free) { *warn |= 2; colours = 0; }
        else if ((q = pal_install(a)) != 0) { logval("palette stubs ", q); *warn |= 2; colours = 0; }
        else has |= 1u;
    }
    int base_stock = 1;
    for (uint32_t i = 0; i < FONTS; i++)
        if (rd64(at + B_BFONT + 8u * i) != rd64(STOCK_FONT + 8u * i) || rd32(at + B_BFSZ + 4u * i) != rd32(STOCK_FSZ + 4u * i)) base_stock = 0;
    if (fonts || (font_ours && base_ok && !base_stock)) has |= 2u;     /* another tool's fonts stay, now from this block */

    b->version = 4; b->self = at; b->prev = 0; b->icons = replaced; b->bytes = total; b->dir_crc = path ? theme_id(&h) : 0; b->seq = 0;
    b->colours = colours; b->fonts = fonts; b->has = has; b->rsv = 0;
    for (uint32_t i = 0; i < sizeof b->name; i++) b->name[i] = 0;
    for (uint32_t i = 0; shown[i] && i + 1 < sizeof b->name; i++) b->name[i] = shown[i];
    b->magic = BLK_MAGIC;

    /* blocks replaced earlier: freed once every flush asked for was done */
    uint32_t req = rd32(ST_REQ), done = rd32(ST_DONE), freed = 0;
    logval("flush requests ", (int32_t)req); logval("flushes done ", (int32_t)done); logval("flushes ", (int32_t)rd32(ST_FLUSHES));
    if (cur == 0) wr32(ST_REQ, done);                          /* the camera's table (a restart): old requests are void */
    else if (req == done) {
        volatile struct blk *c = ours((uint64_t)cur);
        freed = free_chain(c->prev); c->prev = 0;
    }
    logval("blocks freed ", (int32_t)freed);
    b->prev = (uint64_t)cur;
    dsb();
    /* the switches: palette and gradients, fonts (sizes first), then the icons */
    if (has & 1u) { wr64(PAL_VAR, at + B_PAL); wr64(GRAD_VAR, at + B_GRAD); }
    else if (pal_ours) { wr64(PAL_VAR, STOCK_PAL); wr64(GRAD_VAR, STOCK_GRAD); }
    if (has & 2u) { wr64(FSZ_VAR, at + B_FSZ); dsb(); wr64(FONT_VAR, at + B_FONT); }
    else if (font_ours && base_stock) { wr64(FSZ_VAR, STOCK_FSZ); dsb(); wr64(FONT_VAR, STOCK_FONT); }
    /* the layout: every descriptor changed since power-on that this block does not change goes back to the
       camera's array (where it still points at one of our copies of it), then this block's descriptors are
       pointed at its copies (where they hold the camera's array or one of our copies; anything else is left) */
    uint32_t lback = 0;
    {
        uint32_t n = rd32(LSL + 4), nb = rd32(at + B_LAY);
        for (uint32_t i = 0; i < n && i < LSL_MAX; ++i) {
            uint32_t sl = rd32(LSL + 0x10u + 8u * i), st = rd32(LSL + 0x10u + 8u * i + 4), nr, mine = 0;
            if (!st || lay_known(sl, &nr) != st) continue;
            for (uint32_t j = 0; j < nb; ++j) if (rd64(at + B_LAY + 16u + 24u * j) == (uint64_t)sl + DATA_RW) mine = 1;
            uint64_t v = rd64(sl + DATA_RW);
            if (!mine && v != st && lreg_is_copy(st, v)) { wr64(sl + DATA_RW, st); ++lback; }
        }
        for (uint32_t i = 0; i < nb; ++i) {
            uint64_t e = at + B_LAY + 16u + 24u * i, sl = rd64(e), st = rd64(e + 8), cp = rd64(e + 16), v = rd64(sl);
            if (v == st || v == cp || lreg_is_copy((uint32_t)st, v)) { wr64(sl, cp); ++lset; }
            else *warn |= 8;                                /* not ours to change */
        }
    }
    lsl_compact();
    dsb();
    /* the background: the handlers follow the new block from the moment the table variable names it */
    if (tbg_page_ours()) {
        logval("background pictures drawn ", (int32_t)rd32(TBG_ST_RW + TS_NFULL)); logval("background put back ", (int32_t)rd32(TBG_ST_RW + TS_NREST));
        logval("background draws ", (int32_t)rd32(TBG_ST_RW + TS_NDRAW)); logval("menu ends ", (int32_t)rd32(TBG_ST_RW + TS_NEXIT));
        if (bgok) wr32(TBG_ST_RW + TS_WIPE, 0);
        else if (rd64(TBG_ST_RW + TS_TBL)) wr32(TBG_ST_RW + TS_WIPE, 1);   /* a picture may be on screen: black it out */
        wr64(TBG_ST_RW + TS_TBL, 0); dsb();
        /* with no table named, no handler starts drawing: the flags a handler may have left set (the camera
           switched off in the middle of a drawing; the menu left while the handlers were idle) start afresh */
        wr32(TBG_ST_RW + TS_ACTIVE, 0); wr32(TBG_ST_RW + TS_BUSY, 0); dsb();
        if (bgok) {
            wr64(TBG_ST_RW + TS_BODY, bsec); wr32(TBG_ST_RW + TS_TILEIDX, rd32(bsec + 12));
            wr64(TBG_ST_RW + TS_RAW, bsec + rd32(bsec + 32)); wr64(TBG_ST_RW + TS_SCR, bscr); dsb();
            wr64(TBG_ST_RW + TS_TBL, tbl); dsb();
        }
    }
    wr64(TBL_VAR, tbl);
    dsb();
    wr32(ST_REQ, rd32(ST_REQ) + 2u);                            /* two flushes: one may meet a lookup made before the switch */
    b->seq = rd32(ST_REQ);
    dsb();
    logval("icons replaced ", (int32_t)replaced); logval("colours set ", (int32_t)colours); logval("fonts set ", (int32_t)fonts);
    logval("layout screens ", (int32_t)larr); logval("layout copies new ", (int32_t)lnew); logval("layout copies again ", (int32_t)lsame);
    logval("layout descriptors set ", (int32_t)lset); logval("layout descriptors put back ", (int32_t)lback);
    logval("background format ", bgok ? TBG_FORMAT : 0);
    if (rd32(LREG) == LREG_MAGIC) logval("layout bytes since power-on ", (int32_t)rd32(LREG + 8));
    loghex("palette ", rd64(PAL_VAR)); loghex("font table ", rd64(FONT_VAR)); logval("warnings ", (int32_t)*warn);
    return rd64(TBL_VAR) == tbl ? 0 : -60;
}

/* ---- menu ---- */
static int32_t pick(const struct host *a, const char *title, const char *const *rows, uint32_t n, uint32_t sel)
{
    __asm__ volatile("" : : "r"(rows) : "memory");
    return a->menu(title, rows, n, sel);
}
static __attribute__((noinline)) void page(const struct host *a, const char *l0, const char *l1, const char *l2)
{
    const char *rows[3]; uint32_t n = 0;
    rows[n++] = l0; if (l1) rows[n++] = l1; rows[n++] = l2;
    (void)pick(a, "Themes", rows, n, n - 1);
}
/* the reason as text, written into `o` (if-chains with a call each: no table of string pointers,
   so the program needs no relocations) */
static __attribute__((noinline)) char *say(char *o, const char *s) { return put(o, s); }
static char *why(char *o, int32_t r)
{
    if (r == -1) return say(o, "Not firmware C2.01");
    if (r == -2 || r == -20 || r == -27) return say(o, "Another tool hooks icon drawing");
    if (r == -3) return say(o, "Camera icon or colour table differs");
    if (r == -4) return say(o, "Icon table changed by another tool");
    if (r <= -21 && r >= -26) return say(o, "Memory for the handler in use");
    if (r == -30 || r == -31) return say(o, "Cannot read the theme file");
    if (r == -32) return say(o, "Not a theme file");
    if (r == -33) return say(o, "Theme made for other firmware");
    if (r == -34) return say(o, "Theme file damaged or too large");
    if ((r <= -35 && r >= -39) || (r <= -56 && r >= -59)) return say(o, "Theme file damaged");
    if (r == -40) return say(o, "Not enough camera memory");
    if (r == -61 || r == -62) return say(o, "Theme layout damaged");
    if (r == -63) return say(o, "Camera screen layout differs");
    if (r <= -65 && r >= -67) return say(o, "Theme background damaged");
    if (r == -68) return say(o, "Old theme file: pack it again");
    if (r == -52 || r == -53 || r == -54) return say(o, "Theme icon has wrong size or kind");
    if (r <= -50 && r >= -55) return say(o, "Theme icon damaged");
    o = say(o, "Could not apply, code ");
    return snum(o, r);
}

static char t_path[THEMES_MAX][HOST_PATH_MAX];
static char t_name[THEMES_MAX][44];
static uint32_t t_crc[THEMES_MAX], t_icons[THEMES_MAX], t_extra[THEMES_MAX];
static char names[THEMES_MAX * HOST_NAME_MAX];
static char rowtxt[THEMES_MAX + 2][112];

typedef uint32_t (*each_fn)(const uint8_t *info);
#define INFO_SHORT 0x000u                /* 8-bit short name */
#define INFO_LONG  0x00eu                /* UTF-16LE long name */
#define INFO_ATTR  0x20eu
static uint32_t n_found;
/* one directory entry (called by the enumerator): keep the names of the theme files */
static uint32_t each(const uint8_t *info)
{
    if (info[INFO_ATTR] & 0x10u || n_found >= THEMES_MAX) return 0;
    char *d = names + n_found * HOST_NAME_MAX; uint32_t n = 0;
    for (;; n++) {
        uint32_t c = info[INFO_LONG + 2 * n] | (uint32_t)info[INFO_LONG + 2 * n + 1] << 8;
        if (!c) break;
        if (c < 0x21 || c > 0x7e || c == '\\' || c == '/' || c == ':' || n + 1 >= 48) { n = 0; break; }
        d[n] = (char)c;
    }
    if (!n)
        for (; n < 12; n++) {
            uint8_t c = info[INFO_SHORT + n];
            if (!c) break;
            if (c < 0x21 || c > 0x7e || c == '\\' || c == '/' || c == ':') { n = 0; break; }
            d[n] = (char)c;
        }
    d[n] = 0;
    if (n < 5) return 0;
    const char *e = d + n - 4;
    if (e[0] != '.' || (e[1] | 32) != 'z' || e[2] != '6' || (e[3] | 32) != 't') return 0;
    n_found++;
    return 0;
}
static int enum_ok(void)
{
    for (uint32_t k = 0; k < sizeof sig_enum / 4; k++) if (rd32(FW_ENUM + 4 * k) != sig_enum[k]) return 0;
    return 1;
}
static uint32_t scan(const struct host *a)
{
    uint32_t n = 0;
    n_found = 0;
    if (a->card_root[0] && enum_ok()) {
        char dir[40], *o = dir;
        *o++ = a->card_root[0]; *o++ = ':'; *o++ = '\\';
        o = put(o, a->folder && a->folder[0] && a->folder[0] != '\\' ? a->folder : "NLOADER"); o = put(o, "\\THEMES"); *o = 0;
        uint32_t r = ((uint32_t (*)(const char *, uint32_t, each_fn))FW_ENUM)(dir, 0x77u, each);
        logval("listing ", (int32_t)r);
    } else logline("no listing: card root or enumerator not as expected");
    for (uint32_t i = 0; i < n_found && n < THEMES_MAX; i++) {
        const char *nm = names + i * HOST_NAME_MAX;
        uint32_t L = 0; while (L < HOST_NAME_MAX && nm[L]) L++;
        if (L + 8 >= HOST_PATH_MAX) continue;
        char *o = put(t_path[n], "THEMES/"); for (uint32_t k = 0; k <= L; k++) o[k] = nm[k];
        struct thdr h;
        int32_t q = read_header(a, t_path[n], &h);
        if (q) { char b[96], *p = put(b, "skipped "); p = put(p, nm); p = put(p, ": "); p = snum(p, q); *p = 0; logline(b); continue; }
        if (h.name[0] && h.name[0] != ' ') { char tmp[41]; for (int k = 0; k < 40; k++) tmp[k] = h.name[k]; tmp[40] = 0; clean_name(t_name[n], tmp, sizeof t_name[n]); }
        else { char tmp[44]; uint32_t k = 0; for (; k < L - 4 && k < 40; k++) tmp[k] = nm[k]; tmp[k] = 0; clean_name(t_name[n], tmp, sizeof t_name[n]); }
        t_crc[n] = theme_id(&h); t_icons[n] = h.count;
        t_extra[n] = (h.colr_off ? 1u : 0u) | (h.font_off ? 2u : 0u) | (h.layt_off ? 4u : 0u) | (h.bkgd_off ? 8u : 0u);
        n++;
    }
    return n;
}

int32_t theme_run(const struct host *a)
{
    crc_init();
    logline("Themes 4");
    uint32_t n = scan(a);
    logval("themes found ", (int32_t)n);
    uint32_t sel = 1;
    for (;;) {
        int64_t cur = current();
        volatile struct blk *cb = cur > 0 ? ours((uint64_t)cur) : 0;
        const char *rows[THEMES_MAX + 2];
        char *o = put(rowtxt[0], "Now: ");
        if (cur < 0) o = put(o, "a table from another tool");
        else if (!cb || !cb->dir_crc) o = put(o, "Original Nikon look");
        else { char tmp[41]; for (int k = 0; k < 40; k++) tmp[k] = cb->name[k]; tmp[40] = 0; o = put(o, tmp); }
        *o = 0;
        rows[0] = rowtxt[0];
        for (uint32_t i = 0; i < n; i++) {
            int on = cb && cb->dir_crc == t_crc[i] && cb->dir_crc;
            o = put(rowtxt[i + 1], on ? "> " : "  "); o = put(o, t_name[i]); o = put(o, "  (");
            const char *sep = "";
            if (t_extra[i] & 8u) {                       /* a menu picture: the rest would not fit on the row */
                o = put(o, "picture");
                if (t_icons[i]) { o = put(o, ", "); o = num(o, t_icons[i]); o = put(o, " icons"); }
            } else {
                if (t_icons[i]) { o = num(o, t_icons[i]); o = put(o, " icons"); sep = ", "; }
                if (t_extra[i] & 1u) { o = put(o, sep); o = put(o, "colours"); sep = ", "; }
                if (t_extra[i] & 2u) { o = put(o, sep); o = put(o, "fonts"); sep = ", "; }
                if (t_extra[i] & 4u) { o = put(o, sep); o = put(o, "layout"); }
            }
            o = put(o, ")"); *o = 0;
            rows[i + 1] = rowtxt[i + 1];
        }
        o = put(rowtxt[n + 1], (cb && cb->dir_crc) || cur < 0 ? "  Original Nikon look" : "> Original Nikon look"); *o = 0;
        rows[n + 1] = rowtxt[n + 1];
        int32_t r = pick(a, "Themes", rows, n + 2, sel);
        if (r == HOST_BACK || r < 0) break;
        if (r == 0) continue;
        sel = (uint32_t)r;
        const char *path = (uint32_t)r <= n ? t_path[r - 1] : 0;
        const char *shown = path ? t_name[r - 1] : "Original Nikon look";
        if (g_len > sizeof g_log / 2u) { g_len = 0; logline("Themes 4 (log restarted)"); }
        logline(path ? path : "original icons");
        uint32_t warn = 0;
        int32_t q = apply(a, path, shown, &warn);
        logval("result ", q);
        log_save(a);
        char l0[96], l1[64]; o = put(l0, q ? "Failed: " : "Applied: ");
        if (q) o = why(o, q);
        else { uint32_t k = 0; while (shown[k] && k < 40) *o++ = shown[k++]; }
        *o = 0;
        const char *note = 0; char *e = 0;
        if (!q && (warn & 1u)) e = say(l1, "Fonts left out: restart the camera");
        else if (!q && (warn & 4u)) e = say(l1, "Some fonts could not be loaded");
        else if (!q && (warn & 2u)) e = say(l1, "Colours left out: another tool's");
        else if (!q && (warn & 16u)) e = say(l1, "Layout left out: restart the camera");
        else if (!q && (warn & 8u)) e = say(l1, "Some layout left out: another tool's");
        else if (!q && (warn & 32u))
            e = say(l1, bg_why == -73 ? "Background left out: code in use"
                      : bg_why == -76 || bg_why == -77 ? "Background left out: camera code differs"
                      : bg_why >= -72 && bg_why <= -70 ? "Background left out: memory not free"
                      : "Background left out: see THEME.LOG");
        if (e) { *e = 0; note = l1; }
        page(a, l0, note, "OK");
    }
    log_save(a);
    return 0;
}

/* ---- for loaders without a blocking menu (Fenestra): list, show, apply one ---- */
static uint32_t g_listed;
uint32_t theme_list(const struct host *a)
{
    crc_init();
    if (g_len > sizeof g_log / 2u) g_len = 0;
    logline("Themes 4 (list)");
    g_listed = scan(a);
    logval("themes found ", (int32_t)g_listed);
    return g_listed;
}
/* the theme's name, or "Original Nikon look" for i == count */
const char *theme_label(uint32_t i) { return i < g_listed ? t_name[i] : "Original Nikon look"; }
/* what identifies a theme across power cycles (0: the original look) */
uint32_t theme_key(uint32_t i) { return i < g_listed ? t_crc[i] : 0u; }
/* the listed theme shown now: its index, count for the original look, -1 another tool's table,
   -2 a theme no longer listed */
int32_t theme_now(void)
{
    int64_t cur = current();
    if (cur < 0) return -1;
    volatile struct blk *cb = cur > 0 ? ours((uint64_t)cur) : 0;
    if (!cb || !cb->dir_crc) return (int32_t)g_listed;
    for (uint32_t i = 0; i < g_listed; i++) if (t_crc[i] == cb->dir_crc) return (int32_t)i;
    return -2;
}
/* apply theme i (i == count: the original look); logs to THEME.LOG */
int32_t theme_apply_at(const struct host *a, uint32_t i, uint32_t *warn)
{
    if (i > g_listed) return -30;
    const char *path = i < g_listed ? t_path[i] : 0;
    const char *shown = theme_label(i);
    if (g_len > sizeof g_log / 2u) { g_len = 0; logline("Themes 4 (log restarted)"); }
    logline(path ? path : "original icons");
    *warn = 0;
    int32_t q = apply(a, path, shown, warn);
    logval("result ", q);
    log_save(a);
    return q;
}
/* a short reason for a failed apply, or the first warning of a good one; 0 when there is none */
char *theme_reason(char *o, int32_t q, uint32_t warn)
{
    if (q) return why(o, q);
    if (warn & 1u) return say(o, "Fonts left out: restart the camera");
    if (warn & 4u) return say(o, "Some fonts could not be loaded");
    if (warn & 2u) return say(o, "Colours left out: another tool's");
    if (warn & 16u) return say(o, "Layout left out: restart the camera");
    if (warn & 8u) return say(o, "Some layout left out: another tool's");
    if (warn & 32u) return say(o, "Background left out");
    return 0;
}
void theme_note(const char *line) { logline(line); }
void theme_log_save(const struct host *a) { log_save(a); }
