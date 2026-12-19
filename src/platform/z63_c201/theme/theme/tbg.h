/* Menu background picture: what the camera program (theme_core.c) and the handlers (tbg.c, tbg.S) share.
 * SPDX-License-Identifier: MPL-2.0.
 *
 * The handlers live in one page of never-loaded memory, 0x416fd000 (the page below the icon handler's):
 * magic at +0, code from +0x40, the state words at +0xe00. Only the camera program writes tbl, body and the
 * picture's numbers; only the handlers write active, fresh, busy and the counters.
 *
 * A theme's BKGD section ("body", kept in the theme's block), format 2:
 *   +0  u16 width (720), u16 height (480), u16 format (2), u16 bytes per pixel (3)
 *   +8  u32 flags (bit 0: a whole picture is there), u32 palette index for the tab tiles (0: as they are)
 *   +16 u32 whole picture (an RGBA PNG): offset, size, crc, 0
 *   +32 u32 the picture's pixels (RGB, rows top-down, 720 * 3 bytes a row): offset, size, crc, 0
 *   (offsets from the body's start)
 * The camera's graphics engine leaves out a cropped draw that does not start at the PNG's own corner, so a
 * rectangle is put back as PNGs made for it: rows of the pixels, stored uncompressed, drawn uncropped.
 * The block also holds a work area for that (TS_SCR): the CRC table, then one PNG.
 */
/* no number suffixes: tbg.S includes this too */
#ifndef TBG_H_INCLUDED
#define TBG_H_INCLUDED
#define TBG_PAGE      0x416fd000
#define TBG_PAGE_RW   0xa170fd000
#define TBG_PMAGIC    0x4742365a     /* 'Z6BG' at the page's start */
#define TBG_ST_RW     (TBG_PAGE_RW + 0xe00)
#define TBG_SMAGIC    0x5342365a     /* 'Z6BS': the state words are set up */
#define TBG_W         720
#define TBG_H         480
#define TBG_COLUMN_IDX 39            /* the palette number of the menu's tab column (the camera's, any theme) */
#define TBG_BODY_HDR  48
#define TBG_FORMAT    2
#define TBG_BPP       3
#define TBG_PNG_DATA  65535          /* one stored deflate block: a PNG made here holds at most this many row bytes */
#define TBG_PNG_MAX   (8 + 25 + 12 + 2 + 5 + TBG_PNG_DATA + 4 + 12)
#define TBG_SCR_BYTES (1024 + ((TBG_PNG_MAX + 15) & ~15))
/* state word offsets (from TBG_ST_RW) */
#define TS_MAGIC    0x00
#define TS_ACTIVE   0x04    /* 1: the menu's tab column was drawn since the last whole-screen box or erase */
#define TS_TBL      0x08    /* u64: the icon table of the block whose picture is shown; 0: no picture */
#define TS_BODY     0x10    /* u64: that block's BKGD body */
#define TS_WIPE     0x18    /* 1: a picture was shown and the theme now has none: the next menu redraw starts black */
#define TS_BUSY     0x1c    /* a handler is drawing */
#define TS_TILEIDX  0x20    /* palette number the tab tiles' background takes; 0: as it is */
#define TS_NFULL    0x34    /* counters, for the log */
#define TS_NREST    0x38
#define TS_NEXIT    0x3c    /* menu ends seen */
#define TS_NDRAW    0x44
#define TS_RAW      0x48    /* u64: that block's pixels (format 2) */
#define TS_SCR      0x50    /* u64: that block's work area: the CRC table (1 KiB), then room for one PNG */
#define TS_BYTES    0x80
#endif
