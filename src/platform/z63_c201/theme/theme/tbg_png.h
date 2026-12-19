/* Menu background picture: one PNG made from rows of RGB pixels. SPDX-License-Identifier: MPL-2.0.
 *
 * Included by tbg.c (the handlers) and by the PC test (camera/tests/tbg_png_test.c); the includer defines u8 and u32.
 * The PNG is 8-bit RGB, unfiltered, its row bytes in one stored (uncompressed) deflate block, so making it costs
 * a copy, an Adler-32 and a CRC-32. The camera's own decoder reads it like any other PNG.
 */
#ifndef TBG_PNG_H_INCLUDED
#define TBG_PNG_H_INCLUDED

/* CRC-32 (PNG's) of n bytes at p, with tab the usual 256-entry table */
static u32 tp_crc(const u32 *tab, const u8 *p, u32 n)
{
    u32 c = 0xffffffffu;
    while (n--) c = tab[(c ^ *p++) & 0xffu] ^ (c >> 8);
    return ~c;
}

static void tp_be(u8 *p, u32 v)
{
    p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v;
}

/* the PNG of the w x h pixels at x0, y0 of a picture pw pixels wide (rgb: its first row, 3 bytes a pixel), written
   at o; h * (1 + 3 w) must be at most 65535 (one stored block). Returns the PNG's size. */
static u32 tp_make(const u32 *tab, u8 *o, const u8 *rgb, u32 pw, u32 x0, u32 y0, u32 w, u32 h)
{
    static const u8 head[16] = { 0x89, 'P', 'N', 'G', 13, 10, 26, 10, 0, 0, 0, 13, 'I', 'H', 'D', 'R' };
    static const u8 iend[12] = { 0, 0, 0, 0, 'I', 'E', 'N', 'D', 0xae, 0x42, 0x60, 0x82 };
    u8 *p = o;
    for (u32 i = 0; i < 16; ++i) *p++ = head[i];
    tp_be(p, w); tp_be(p + 4, h);
    p[8] = 8; p[9] = 2; p[10] = 0; p[11] = 0; p[12] = 0;          /* 8-bit RGB, deflate, no filter choice, not interlaced */
    tp_be(p + 13, tp_crc(tab, p - 4, 17));
    p += 17;
    u32 n = h * (1u + 3u * w);                                       /* the row bytes: a filter byte (0) and the pixels */
    tp_be(p, 2u + 5u + n + 4u);
    u8 *t = p + 4;                                                   /* the CRC runs from the chunk's type */
    t[0] = 'I'; t[1] = 'D'; t[2] = 'A'; t[3] = 'T';
    t[4] = 0x78; t[5] = 0x01;                                        /* zlib: deflate, 32 KiB window, check bits */
    t[6] = 1;                                                        /* the last block, stored */
    t[7] = (u8)n; t[8] = (u8)(n >> 8); t[9] = (u8)~n; t[10] = (u8)(~n >> 8);
    u8 *d = t + 11;
    u32 a = 1, b = 0, k = 0;
    for (u32 r = 0; r < h; ++r) {
        const u8 *s = rgb + ((y0 + r) * pw + x0) * 3u;
        *d++ = 0;
        b += a;
        if (++k == 5552u) { a %= 65521u; b %= 65521u; k = 0; }
        for (u32 i = 0; i < 3u * w; ++i) {
            u8 v = s[i];
            *d++ = v; a += v; b += a;
            if (++k == 5552u) { a %= 65521u; b %= 65521u; k = 0; }
        }
    }
    a %= 65521u; b %= 65521u;
    tp_be(d, b << 16 | a); d += 4;                                   /* Adler-32 of the row bytes */
    tp_be(d, tp_crc(tab, t, (u32)(d - t))); d += 4;
    for (u32 i = 0; i < 12; ++i) *d++ = iend[i];
    return (u32)(d - o);
}
#endif
