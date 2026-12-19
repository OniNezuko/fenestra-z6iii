/* RAW location (SPEC 3.2) and the Nikon 14-bit lossless decoder (SPEC 4). */
#include "psm_int.h"

static const uint8_t TSZ[14] = {0, 1, 1, 2, 4, 8, 1, 1, 2, 4, 8, 4, 8, 4};
static const uint8_t NIKON10[10] = {'N', 'i', 'k', 'o', 'n', 0, 2, 0x11, 0, 0};

static uint32_t g16(const uint8_t *p, int be) { return be ? (uint32_t)p[0] << 8 | p[1] : rd16(p); }
static uint32_t g32(const uint8_t *p, int be)
{
    return be ? (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3] : rd32(p);
}

/* Read a frame's bytes; frames that are not held open are opened for the read (SPEC 7.2). */
int frame_read(Frame *f, uint64_t off, void *dst, uint32_t n)
{
    if (f->fd >= 0) return rd_at(f->fd, off, dst, n);
    int fd = fxh_open(f->path, HOST_READ);
    if (fd < 0) return ST_READ;
    int64_t sz = fxh_size(fd);
    int st = (sz < 0 || (uint64_t)sz != f->size) ? ST_READ : rd_at(fd, off, dst, n);
    if (fxh_close(fd) && !st) st = ST_READ;
    return st;
}

typedef struct { uint32_t pos, n, have; const uint8_t *e; } WIfd;

static int wifd_load(Frame *f, uint64_t lo, uint64_t hi, uint64_t at, uint8_t *buf, WIfd *d, int be)
{
    if (at < lo || at + 2u > hi) return ST_MALFORMED;
    uint64_t avail = hi - at;
    uint32_t want = avail < PSM_IFDBUF ? (uint32_t)avail : PSM_IFDBUF;
    int st = frame_read(f, at, buf, want);
    if (st) return st;
    uint32_t n = g16(buf, be);
    if (n > 512u || 2u + 12u * n > want) return ST_MALFORMED;
    d->pos = (uint32_t)at; d->n = n; d->e = buf + 2; d->have = want;
    return 0;
}

/* Scalar SHORT/LONG value with count 1 (inline). -1: absent, -2: wrong shape. */
static int64_t scalar(const WIfd *d, uint32_t tag, int be)
{
    for (uint32_t i = 0; i < d->n; ++i) {
        const uint8_t *e = d->e + 12u * i;
        if (g16(e, be) != tag) continue;
        uint32_t type = g16(e + 2, be);
        if (g32(e + 4, be) != 1u) return -2;
        if (type == 3u) return g16(e + 8, be);
        if (type == 4u) return g32(e + 8, be);
        return -2;
    }
    return -1;
}

static const uint8_t *find(const WIfd *d, uint32_t tag, int be)
{
    for (uint32_t i = 0; i < d->n; ++i)
        if (g16(d->e + 12u * i, be) == tag) return d->e + 12u * i;
    return 0;
}

static int maker_note(Frame *f, uint8_t *buf, uint32_t type, uint32_t count, uint32_t off, int *have_seeds)
{
    uint8_t h[18];
    if (type != 7u || count < 18u || (uint64_t)off + count > f->size) return ST_MALFORMED;
    int st = frame_read(f, off, h, 18);
    if (st) return st;
    if (memcmp(h, NIKON10, 10)) return ST_UNSUPPORTED;
    int mbe;
    if (h[10] == 'I' && h[11] == 'I' && h[12] == 42 && h[13] == 0) mbe = 0;
    else if (h[10] == 'M' && h[11] == 'M' && h[12] == 0 && h[13] == 42) mbe = 1;
    else return ST_MALFORMED;
    uint64_t B = (uint64_t)off + 10u, L = (uint64_t)off + count;
    WIfd d;
    st = wifd_load(f, B, L, B + g32(h + 14, mbe), buf, &d, mbe);
    if (st) return st;
    const uint8_t *pick[2] = {0, 0};                /* 0x008C, 0x0096 */
    for (uint32_t i = 0; i < d.n; ++i) {
        const uint8_t *e = d.e + 12u * i;
        uint32_t tag = g16(e, mbe);
        int w = tag == 0x008Cu ? 0 : tag == 0x0096u ? 1 : -1;
        if (w < 0) continue;
        if (pick[w]) return ST_MALFORMED;
        uint32_t c = g32(e + 4, mbe);
        if (g16(e + 2, mbe) != 7u || c < 10u || B + g32(e + 8, mbe) + c > L) return ST_MALFORMED;
        pick[w] = e;
    }
    const uint8_t *e = pick[1] ? pick[1] : pick[0];
    if (!e) return 0;
    if (*have_seeds) return ST_MALFORMED;
    uint8_t v[10];
    st = frame_read(f, B + g32(e + 8, mbe), v, 10);
    if (st) return st;
    if (v[0] != 0x46 || v[1] != 0x30) return ST_UNSUPPORTED;
    for (int i = 0; i < 4; ++i) {
        uint32_t s = g16(v + 2 + 2 * i, mbe);
        if (s > 16383u) return ST_MALFORMED;
        f->seed[i] = (uint16_t)s;
    }
    *have_seeds = 1;
    return 0;
}

int raw_setup(Frame *f, uint8_t (*bufs)[PSM_IFDBUF])
{
    uint8_t h[8];
    if (f->size >= 0x80000000ull) return ST_MALFORMED;
    int st = frame_read(f, 0, h, 8);
    if (st) return st;
    int be;
    if (h[0] == 'I' && h[1] == 'I' && h[2] == 42 && h[3] == 0) be = 0;
    else if (h[0] == 'M' && h[1] == 'M' && h[2] == 0 && h[3] == 42) be = 1;
    else return ST_MALFORMED;
    uint32_t ring[64], rh = 0, rn = 0, seen[64], ns = 0, cfa_ifd = 0, ncfa = 0;
    int seeds = 0;
    ring[0] = g32(h + 4, be);
    rn = 1;
    while (rn) {
        uint32_t at = ring[rh];
        rh = (rh + 1u) & 63u;
        rn--;
        for (uint32_t i = 0; i < ns; ++i)
            if (seen[i] == at) return ST_MALFORMED;
        if (ns >= 64u) return ST_MALFORMED;
        seen[ns++] = at;
        WIfd d;
        st = wifd_load(f, 0, f->size, at, bufs[0], &d, be);
        if (st) return st;
        for (uint32_t i = 0; i < d.n; ++i) {
            const uint8_t *e = d.e + 12u * i;
            uint32_t tag = g16(e, be), type = g16(e + 2, be), count = g32(e + 4, be);
            if (tag == 0x014Au || tag == 0x8769u) {
                if (count < 1u || count > 16u || !(type == 1u || type == 3u || type == 4u || type == 13u))
                    return ST_MALFORMED;
                uint32_t tsz = TSZ[type], size = tsz * count;
                uint8_t v[64];
                if (size <= 4u) {
                    memcpy(v, e + 8, 4);
                } else {
                    uint32_t o = g32(e + 8, be);
                    if ((uint64_t)o + size > f->size) return ST_MALFORMED;
                    st = frame_read(f, o, v, size);
                    if (st) return st;
                }
                for (uint32_t j = 0; j < count; ++j) {
                    uint32_t o = tsz == 1u ? v[j] : tsz == 2u ? g16(v + 2u * j, be) : g32(v + 4u * j, be);
                    if (!o) continue;
                    if (rn >= 64u) return ST_MALFORMED;
                    ring[(rh + rn) & 63u] = o;
                    rn++;
                }
            } else if (tag == 0x927Cu) {
                st = maker_note(f, bufs[1], type, count, g32(e + 8, be), &seeds);
                if (st) return st;
            } else if (tag == 0x0106u && count == 1u &&
                       ((type == 3u && g16(e + 8, be) == 32803u) || (type == 4u && g32(e + 8, be) == 32803u))) {
                ncfa++;
                cfa_ifd = at;
            }
        }
        if (2u + 12u * d.n + 4u <= d.have) {
            uint32_t o = g32(d.e + 12u * d.n, be);
            if (o) {
                if (rn >= 64u) return ST_MALFORMED;
                ring[(rh + rn) & 63u] = o;
                rn++;
            }
        }
    }
    if (ncfa != 1u) return ST_UNSUPPORTED;
    WIfd d;
    st = wifd_load(f, 0, f->size, cfa_ifd, bufs[0], &d, be);
    if (st) return st;
    int64_t w = scalar(&d, 0x0100, be), hh = scalar(&d, 0x0101, be), bits = scalar(&d, 0x0102, be);
    int64_t comp = scalar(&d, 0x0103, be), spp = scalar(&d, 0x0115, be), fill = scalar(&d, 0x010A, be);
    int64_t so = scalar(&d, 0x0111, be), sb = scalar(&d, 0x0117, be);
    if (w < 1 || w > 20000 || hh < 1 || hh > 20000 || bits != 14 || comp != 34713 || spp != 1 ||
        fill == -2 || (fill >= 0 && fill != 1) || so < 0 || sb < 0)
        return ST_UNSUPPORTED;
    const uint8_t *rp = find(&d, 0x828D, be), *cp = find(&d, 0x828E, be);
    if (!rp || g32(rp + 4, be) != 2u || !cp || g32(cp + 4, be) != 4u) return ST_UNSUPPORTED;
    uint32_t rt = g16(rp + 2, be), ct = g16(cp + 2, be);
    uint32_t r0, r1;
    if (rt == 3u) { r0 = g16(rp + 8, be); r1 = g16(rp + 10, be); }
    else if (rt == 1u || rt == 7u) { r0 = rp[8]; r1 = rp[9]; }
    else return ST_UNSUPPORTED;
    if (r0 != 2u || r1 != 2u || !(ct == 1u || ct == 7u)) return ST_UNSUPPORTED;
    if (!sb || (uint64_t)so + (uint64_t)sb > f->size) return ST_MALFORMED;
    for (int i = 0; i < 4; ++i) {
        if (cp[8 + i] > 2u) return ST_MALFORMED;
        f->cfa[i] = cp[8 + i];
    }
    if (!seeds) return ST_UNSUPPORTED;
    f->raw_w = (uint32_t)w;
    f->raw_h = (uint32_t)hh;
    f->strip_off = (uint32_t)so;
    f->strip_bytes = (uint32_t)sb;
    f->v[0][0] = f->seed[0]; f->v[0][1] = f->seed[1];
    f->v[1][0] = f->seed[2]; f->v[1][1] = f->seed[3];
    f->next_row = 0;
    f->p = f->pend = 0;
    f->err = 0;
    return 0;
}

/* ---- Huffman table: one lookup on the next HUFF_BITS bits ----
 * fast entry: bits 0..7 = bits consumed, bit 8 clear, bits 16..31 = signed difference;
 * slow entry: bits 0..7 = code length, bit 8 set, bits 9..12 = payload length. */
void huff_build(int32_t *lut)
{
    static const uint8_t counts[9] = {0, 0, 1, 4, 2, 2, 3, 1, 2};
    static const uint8_t syms[15] = {7, 6, 8, 5, 9, 4, 10, 3, 11, 12, 2, 0, 1, 13, 14};
    uint32_t code = 0, si = 0;
    for (uint32_t len = 1; len <= 8u; ++len) {
        for (uint32_t c = 0; c < counts[len]; ++c, ++code, ++si) {
            uint32_t L = syms[si];
            uint32_t first = code << (HUFF_BITS - len), span = 1u << (HUFF_BITS - len);
            for (uint32_t x = 0; x < span; ++x) {
                uint32_t idx = first + x;
                if (len + L <= HUFF_BITS) {
                    int32_t d = 0;
                    if (L) {
                        uint32_t p = (x >> (HUFF_BITS - len - L)) & ((1u << L) - 1u);
                        d = (p >> (L - 1u)) ? (int32_t)p : (int32_t)p - (int32_t)((1u << L) - 1u);
                    }
                    lut[idx] = (int32_t)((uint32_t)d << 16) | (int32_t)(len + L);
                } else {
                    lut[idx] = (int32_t)(len | 0x100u | L << 9);
                }
            }
        }
        code <<= 1;
    }
}

static void next_window(Frame *f)
{
    uint64_t ns = f->wstart + f->wlen, end = (uint64_t)f->strip_off + f->strip_bytes;
    f->wstart = ns;
    if (ns >= end) {                     /* past the strip: zeros (caught by the bit count check) */
        memset(f->win, 0, 64);
        f->wlen = 64;
    } else {
        uint64_t len = end - ns;
        f->wlen = len > f->wcap ? f->wcap : (uint32_t)len;
        int st = frame_read(f, ns, f->win, f->wlen);
        if (st) { f->err = st; memset(f->win, 0, f->wlen); }
    }
    f->p = f->win;
    f->pend = f->win + f->wlen;
}

static void refill_slow(Frame *f)
{
    for (int i = 0; i < 4; ++i) {
        if (f->p == f->pend) next_window(f);
        f->acc |= (uint64_t)*f->p++ << (56 - f->nb);
        f->nb += 8;
    }
}

static int first_window(Frame *f)
{
    uint64_t end = (uint64_t)f->strip_off + f->strip_bytes;
    f->wstart = f->strip_off & ~(uint64_t)(f->wcap - 1u);
    uint64_t len = end - f->wstart;
    f->wlen = len > f->wcap ? f->wcap : (uint32_t)len;
    int st = frame_read(f, f->wstart, f->win, f->wlen);
    if (st) return st;
    f->p = f->win + (f->strip_off - f->wstart);
    f->pend = f->win + f->wlen;
    f->acc = 0;
    f->nb = 0;
    return 0;
}

#define REFILL()                                                                                 \
    do {                                                                                         \
        if (nb < 32) {                                                                           \
            if (pend - p >= 4) {                                                                 \
                acc |= (uint64_t)((uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]) \
                       << (32 - nb);                                                             \
                p += 4;                                                                          \
                nb += 32;                                                                        \
            } else {                                                                             \
                f->p = p; f->acc = acc; f->nb = nb;                                              \
                refill_slow(f);                                                                  \
                p = f->p; pend = f->pend; acc = f->acc; nb = f->nb;                              \
            }                                                                                    \
        }                                                                                        \
    } while (0)

#define DECODE(d)                                                                                \
    do {                                                                                         \
        int32_t e_ = lut[acc >> (64 - HUFF_BITS)];                                               \
        if (!(e_ & 0x100)) {                                                                     \
            int n_ = e_ & 0xFF;                                                                  \
            (d) = e_ >> 16;                                                                      \
            acc <<= n_;                                                                          \
            nb -= n_;                                                                            \
        } else {                                                                                 \
            int cl_ = e_ & 0xFF, L_ = (e_ >> 9) & 15;                                            \
            acc <<= cl_;                                                                         \
            nb -= cl_;                                                                           \
            if (L_) {                                                                            \
                uint32_t p_ = (uint32_t)(acc >> (64 - L_));                                      \
                acc <<= L_;                                                                      \
                nb -= L_;                                                                        \
                (d) = (p_ >> (L_ - 1)) ? (int32_t)p_ : (int32_t)p_ - (int32_t)((1u << L_) - 1u); \
            } else {                                                                             \
                (d) = 0;                                                                         \
            }                                                                                    \
        }                                                                                        \
    } while (0)

static int decode_row(Frame *f, uint16_t *out, const int32_t *lut)
{
    uint64_t acc = f->acc;
    int nb = f->nb;
    const uint8_t *p = f->p, *pend = f->pend;
    uint32_t par = f->next_row & 1u, w = f->raw_w;
    int32_t d0, d1, h0, h1;
    REFILL(); DECODE(d0);
    REFILL(); DECODE(d1);
    h0 = f->v[par][0] += d0;
    h1 = f->v[par][1] += d1;
    out[0] = (uint16_t)h0;
    out[1] = (uint16_t)h1;
    uint32_t orv = (uint32_t)h0 | (uint32_t)h1;
    for (uint32_t c = 2; c < w; c += 2) {
        REFILL(); DECODE(d0);
        REFILL(); DECODE(d1);
        h0 += d0;
        h1 += d1;
        out[c] = (uint16_t)h0;
        out[c + 1] = (uint16_t)h1;
        orv |= (uint32_t)h0 | (uint32_t)h1;
    }
    f->acc = acc; f->nb = nb; f->p = p; f->pend = pend;
    f->next_row++;
    if (f->err) return f->err;
    uint64_t used = (f->wstart + (uint64_t)(p - f->win) - f->strip_off) * 8u - (uint64_t)nb;
    if (used > (uint64_t)f->strip_bytes * 8u || (orv & ~0x3FFFu)) return ST_MALFORMED;
    return 0;
}

/* Decode the frame's rows up to `row` (rows only ever increase) into out. */
int raw_row(Frame *f, uint32_t row, uint16_t *out, const int32_t *lut)
{
    if (!f->p) {
        int st = first_window(f);
        if (st) return st;
    }
    if (row < f->next_row || row >= f->raw_h) return ST_PARAM;
    while (f->next_row <= row) {
        int st = decode_row(f, out, lut);
        if (st) return st;
    }
    return 0;
}
