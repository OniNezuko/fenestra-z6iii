/* The .NEFX file: frame 1's structure (SPEC 6.2), edits (6.3), two-pass layout and emission (6.4, 6.5). */
#include "psm_int.h"

static const uint8_t TSZ[14] = {0, 1, 1, 2, 4, 8, 1, 1, 2, 4, 8, 4, 8, 4};
static const uint8_t TIFF_HDR[8] = {0x49, 0x49, 0x2A, 0x00, 0x08, 0x00, 0x00, 0x00};
static const uint8_t MN_HEAD[18] = {0x4E, 0x69, 0x6B, 0x6F, 0x6E, 0x00, 0x02, 0x11, 0x00,
                                    0x00, 0x49, 0x49, 0x2A, 0x00, 0x08, 0x00, 0x00, 0x00};
static const uint8_t NI_HEAD[18] = {0x4E, 0x69, 0x6B, 0x6F, 0x6E, 0x00, 0x01, 0x03, 0x00,
                                    0x00, 0x49, 0x49, 0x2A, 0x00, 0x08, 0x00, 0x00, 0x00};
#define EDIT_MAX 65536u

/* ---- IFD tables ---- */
static int ifd_alloc(Lay *L, Ifd *d, uint32_t cap)
{
    if (L->store_used + cap + 8u > LAY_STORE) return ST_PARAM;
    d->e = L->store + L->store_used;
    d->cap = cap + 8u;
    d->n = 0;
    L->store_used += cap + 8u;
    return 0;
}

static Ent *ifd_find(Ifd *d, uint32_t tag)
{
    for (uint32_t i = 0; i < d->n; ++i)
        if (d->e[i].tag == tag) return &d->e[i];
    return 0;
}

static void ifd_remove(Ifd *d, uint32_t tag)
{
    for (uint32_t i = 0; i < d->n; ++i)
        if (d->e[i].tag == tag) {
            for (uint32_t j = i + 1u; j < d->n; ++j) d->e[j - 1u] = d->e[j];
            d->n--;
            return;
        }
}

/* Find or insert (in tag order) an entry and give it a fresh inline shape. */
static Ent *ifd_set(Ifd *d, uint32_t tag, uint32_t type, uint32_t count)
{
    Ent *e = ifd_find(d, tag);
    if (!e) {
        if (d->n >= d->cap) return 0;
        uint32_t i = d->n;
        while (i > 0 && d->e[i - 1u].tag > tag) { d->e[i] = d->e[i - 1u]; --i; }
        d->n++;
        e = &d->e[i];
    }
    memset(e, 0, sizeof *e);
    e->tag = (uint16_t)tag;
    e->type = (uint16_t)type;
    e->count = count;
    e->kind = K_INLINE;
    e->size = count * TSZ[type];
    return e;
}

static void set_inl(Ent *e, uint32_t v)
{
    if (!e) return;
    memset(e->inl, 0, 4);
    if (e->type == 3u) wr16(e->inl, v);
    else wr32(e->inl, v);
}

/* Inline SHORT/LONG/IFD scalar of count 1. */
static int inl_u32(const Ent *e, uint32_t *v)
{
    if (!e || e->kind != K_INLINE || e->count != 1u) return -1;
    if (e->type == 3u) *v = rd16(e->inl);
    else if (e->type == 4u || e->type == 13u) *v = rd32(e->inl);
    else return -1;
    return 0;
}

static uint8_t *arena(Lay *L, uint32_t n)
{
    if (L->arena_used + n > sizeof L->arena) return 0;
    uint8_t *p = L->arena + L->arena_used;
    L->arena_used += n;
    return p;
}

static int load_ifd(Lay *L, int fd, uint64_t fs, uint64_t pos, uint64_t base, Ifd *d, uint32_t cap)
{
    uint8_t raw[160u * 12u];
    uint8_t c[2];
    int st = ifd_alloc(L, d, cap);
    if (st) return st;
    if (pos + 2u > fs) return ST_MALFORMED;
    if ((st = rd_at(fd, pos, c, 2))) return st;
    uint32_t n = rd16(c);
    if (n < 1u || n + 4u > cap) return ST_UNSUPPORTED;
    if (pos + 2u + 12u * n > fs) return ST_MALFORMED;
    if ((st = rd_at(fd, pos + 2u, raw, 12u * n))) return st;
    for (uint32_t i = 0; i < n; ++i) {
        const uint8_t *q = raw + 12u * i;
        uint32_t tag = rd16(q), type = rd16(q + 2), count = rd32(q + 4);
        if (type == 0 || type > 13u) return ST_MALFORMED;
        uint64_t size = (uint64_t)count * TSZ[type];
        if (size > fs) return ST_MALFORMED;
        Ent e;
        memset(&e, 0, sizeof e);
        e.tag = (uint16_t)tag; e.type = (uint16_t)type; e.count = count; e.size = (uint32_t)size;
        memcpy(e.inl, q + 8, 4);
        if (size > 4u) {
            uint64_t src = base + rd32(q + 8);
            if (src + size > fs) return ST_MALFORMED;
            e.kind = K_FILE;
            e.src = (uint32_t)src;
        } else {
            e.kind = K_INLINE;
        }
        uint32_t j = d->n;
        while (j > 0 && d->e[j - 1u].tag > tag) { d->e[j] = d->e[j - 1u]; --j; }
        if (j > 0 && d->e[j - 1u].tag == tag) return ST_MALFORMED;
        d->e[j] = e;
        d->n++;
    }
    return 0;
}

/* An out-of-line value of frame 1 to be edited: present, out-of-line, at least `min` bytes. */
static Ent *editable(Ifd *d, uint32_t tag, uint32_t min, uint32_t edit)
{
    Ent *e = ifd_find(d, tag);
    if (!e || e->kind != K_FILE || e->size < min || e->size > EDIT_MAX) return 0;
    e->edit = (uint8_t)edit;
    return e;
}

int lay_prepare(Lay *L, Frame *f1, const Geo *g)
{
    int fd = f1->fd, st;
    uint64_t fs = f1->size;
    uint8_t b[64];
    uint32_t v, w;
    Ent *e;
    memset(L, 0, sizeof *L);
    L->s = g->s;
    if ((g->W & 3u) || g->W < 640u || g->H < 424u || g->W > 65535u || g->H > 65535u || g->strip_bytes > 0x7F000000ull)
        return ST_PARAM;
    if (!(((g->N == 4u || g->N == 8u) && g->s == 1u) || ((g->N == 16u || g->N == 32u) && g->s == 2u))) return ST_COUNT;
    if ((st = rd_at(fd, 0, b, 8))) return st;
    if (memcmp(b, TIFF_HDR, 4)) return ST_UNSUPPORTED;
    if ((st = load_ifd(L, fd, fs, rd32(b + 4), 0, &L->ifd0, 64))) return st;
    e = ifd_find(&L->ifd0, 0x8769);
    if (inl_u32(e, &v)) return ST_UNSUPPORTED;
    if ((st = load_ifd(L, fd, fs, v, 0, &L->exif, 96))) return st;
    e = ifd_find(&L->ifd0, 0x8825);
    if (e) {
        if (inl_u32(e, &v)) return ST_UNSUPPORTED;
        if ((st = load_ifd(L, fd, fs, v, 0, &L->gps, 64))) return st;
        L->has_gps = 1;
    }
    e = ifd_find(&L->exif, 0x927C);
    if (!e || e->kind != K_FILE || e->type != 7u || e->size < 18u) return ST_UNSUPPORTED;
    uint32_t mn_src = e->src, mnb = e->src + 10u;
    if ((st = rd_at(fd, mn_src, b, 18))) return st;
    if (memcmp(b, MN_HEAD, 18)) return ST_UNSUPPORTED;
    e->kind = K_MAKERNOTE;
    if ((st = load_ifd(L, fd, fs, (uint64_t)mn_src + 18u, mnb, &L->mn, 160))) return st;
    if (inl_u32(ifd_find(&L->mn, 0x0011), &v)) return ST_UNSUPPORTED;
    if ((st = load_ifd(L, fd, fs, (uint64_t)mnb + v, mnb, &L->prev, 32))) return st;
    if (inl_u32(ifd_find(&L->prev, 0x0201), &v) || inl_u32(ifd_find(&L->prev, 0x0202), &w) ||
        (uint64_t)mnb + v + w > fs)
        return ST_UNSUPPORTED;
    L->prev_src = mnb + v;
    L->prev_len = w;
    /* SubIFDs */
    e = ifd_find(&L->ifd0, 0x014A);
    if (!e || !(e->type == 4u || e->type == 13u) || e->count < 1u || e->count > 8u) return ST_UNSUPPORTED;
    L->nsub = e->count;
    if (e->count == 1u) memcpy(b, e->inl, 4);
    else if ((st = rd_at(fd, e->src, b, 4u * e->count))) return st;
    uint32_t offs[8];
    for (uint32_t i = 0; i < L->nsub; ++i) offs[i] = rd32(b + 4u * i);
    for (uint32_t i = 0; i < L->nsub; ++i)
        if ((st = load_ifd(L, fd, fs, offs[i], 0, &L->sub[i], 40))) return st;
    L->raw_sub = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < L->nsub && L->raw_sub == 0xFFFFFFFFu; ++i)
        if (!inl_u32(ifd_find(&L->sub[i], 0x0106), &v) && v == 32803u) L->raw_sub = i;
    if (L->raw_sub == 0xFFFFFFFFu) return ST_UNSUPPORTED;
    Ifd *raw = &L->sub[L->raw_sub];
    e = ifd_find(raw, 0xC7D5);
    if (!e || e->kind != K_FILE || e->type != 7u || e->size < 20u) return ST_UNSUPPORTED;
    uint32_t ni_src = e->src, ni_len = e->size;
    if ((st = rd_at(fd, ni_src, b, 18))) return st;
    if (memcmp(b, NI_HEAD, 18)) return ST_UNSUPPORTED;
    e->kind = K_NEFINFO;
    if ((st = load_ifd(L, fd, fs, (uint64_t)ni_src + 18u, (uint64_t)ni_src + 10u, &L->ni, 40))) return st;
    for (uint32_t i = 0; i < L->ni.n; ++i) {
        const Ent *x = &L->ni.e[i];
        if (x->kind == K_FILE && (x->src < ni_src || (uint64_t)x->src + x->size > (uint64_t)ni_src + ni_len))
            return ST_UNSUPPORTED;
    }
    /* IFD0 thumbnail */
    if (inl_u32(ifd_find(&L->ifd0, 0x0201), &v) || inl_u32(ifd_find(&L->ifd0, 0x0202), &w) || (uint64_t)v + w > fs)
        return ST_UNSUPPORTED;
    L->thumb_src = v;
    L->thumb_len = w;
    /* SubIFD data blocks, ascending source offset (ties: lower SubIFD first); RAW strip last */
    for (uint32_t i = 0; i < L->nsub; ++i) {
        Ifd *d = &L->sub[i];
        uint32_t otag = 0x0201u, len, off;
        if (inl_u32(ifd_find(d, 0x0202), &len) || !len || !ifd_find(d, 0x0201)) {
            otag = 0x0111u;
            if (!ifd_find(d, 0x0111) || inl_u32(ifd_find(d, 0x0117), &len) || !len) continue;
        }
        if (inl_u32(ifd_find(d, otag), &off)) return ST_UNSUPPORTED;
        Blk *k = &L->blk[L->nblk++];
        k->src = off; k->sub = i; k->tag = otag; k->raw = i == L->raw_sub;
        k->len = k->raw ? (uint32_t)g->strip_bytes : len;
        if (!k->raw && (uint64_t)off + len > fs) return ST_MALFORMED;
    }
    for (uint32_t i = 1; i < L->nblk; ++i) {
        Blk t = L->blk[i];
        uint32_t j = i;
        while (j > 0 && (L->blk[j - 1u].src > t.src || (L->blk[j - 1u].src == t.src && L->blk[j - 1u].sub > t.sub))) {
            L->blk[j] = L->blk[j - 1u];
            --j;
        }
        L->blk[j] = t;
    }
    if (!L->nblk || !L->blk[L->nblk - 1u].raw) return ST_UNSUPPORTED;
    /* ---- edits (SPEC 6.3) ---- */
    e = ifd_find(&L->ifd0, 0x0131);                                   /* Software */
    if (!e || e->type != 2u || e->size > sizeof b) return ST_UNSUPPORTED;
    uint32_t sl = e->size;
    if (e->kind == K_INLINE) memcpy(b, e->inl, 4);
    else if ((st = rd_at(fd, e->src, b, sl))) return st;
    while (sl && !b[sl - 1u]) --sl;
    if (sl > 63u) return ST_UNSUPPORTED;
    uint8_t *soft = arena(L, sl + 1u);
    if (!soft) return ST_PARAM;
    memcpy(soft, b, sl);
    soft[sl] = 0;
    e = ifd_set(&L->ifd0, 0x0131, 2, sl + 1u);
    if (sl + 1u <= 4u) memcpy(e->inl, soft, sl + 1u);
    else { e->kind = K_MEM; e->mem = soft; }
    if (L->nsub > 1u) {                                               /* SubIFD array, filled after layout */
        e = ifd_find(&L->ifd0, 0x014A);
        e->kind = K_MEM;
        e->mem = arena(L, 4u * L->nsub);
        e->size = 4u * L->nsub;
        if (!e->mem) return ST_PARAM;
    }
    ifd_remove(&L->mn, 0x0058);                                       /* maker note */
    ifd_remove(&L->mn, 0x0096);
    uint8_t *m = arena(L, 8);
    if (!m || !(e = ifd_set(&L->mn, 0x0045, 3, 4))) return ST_PARAM;
    wr16(m, 0); wr16(m + 2, 0); wr16(m + 4, g->W); wr16(m + 6, g->H);
    e->kind = K_MEM; e->mem = m;
    e = editable(&L->mn, 0x0051, 11, E_MN51);
    if (!e || (st = rd_at(fd, e->src, b, 11))) return e ? st : ST_UNSUPPORTED;
    if (b[10] != 3u) return ST_UNSUPPORTED;
    if (!editable(&L->mn, 0x0054, 20, E_MN54)) return ST_UNSUPPORTED;
    if (g->s == 2u && !editable(&L->mn, 0x00B7, 80, E_MNB7)) return ST_UNSUPPORTED;
    m = arena(L, 16);
    if (!m || !(e = ifd_set(&L->mn, 0x0E2D, 7, 16))) return ST_PARAM;
    memset(m, 0, 16);
    memcpy(m, "0100", 4);
    m[4] = 2;
    m[6] = m[7] = (uint8_t)(g->N == 4u ? 1 : g->N == 8u ? 2 : g->N == 16u ? 3 : 4);
    e->kind = K_MEM; e->mem = m;
    m = arena(L, 16);
    if (!m || !(e = ifd_set(&L->mn, 0x0E2E, 7, 16u + MAP_BYTES))) return ST_PARAM;
    memcpy(m, "0100", 4);
    wr32(m + 4, 16); wr16(m + 8, MAP_W); wr16(m + 10, MAP_H);
    m[12] = 3; m[13] = m[14] = m[15] = 0x0E;
    e->kind = K_MAP; e->mem = m;
    ifd_remove(&L->ni, 0x0007);                                       /* NEFInfo */
    ifd_remove(&L->ni, 0x000F);
    if (!editable(&L->ni, 0x0008, 22, E_NI08)) return ST_UNSUPPORTED;
    m = arena(L, 14);
    if (!m || !(e = ifd_set(&L->ni, 0x000B, 7, 14))) return ST_PARAM;
    memcpy(m, "0100", 4);
    wr16(m + 4, 0); wr16(m + 6, 0); wr16(m + 8, g->W); wr16(m + 10, g->H);
    wr16(m + 12, psm_crc16(m, 12));
    e->kind = K_MEM; e->mem = m;
    e = editable(&L->ni, 0x000D, 7, E_NI0D);
    if (!e || (st = rd_at(fd, e->src, b, 7))) return e ? st : ST_UNSUPPORTED;
    if (b[4] != 3u) return ST_UNSUPPORTED;
    static const struct { uint16_t tag, type; } sets[] = {
        {0x0100, 4}, {0x0101, 4}, {0x0106, 3}, {0x0115, 3}, {0x0116, 4}, {0x0117, 4}};
    const uint32_t vals[6] = {g->W, g->H, 2u, 3u, g->H, (uint32_t)g->strip_bytes};
    for (int i = 0; i < 6; ++i) {                                     /* RAW SubIFD */
        if (!(e = ifd_set(raw, sets[i].tag, sets[i].type, 1))) return ST_UNSUPPORTED;
        set_inl(e, vals[i]);
    }
    m = arena(L, 6);
    if (!m || !(e = ifd_set(raw, 0x0102, 3, 3))) return ST_UNSUPPORTED;
    wr16(m, 14); wr16(m + 2, 14); wr16(m + 4, 14);
    e->kind = K_MEM; e->mem = m;
    return lay_emit(L, 0, fd);
}

/* ---- emission: pass 1 (w == 0) computes positions, pass 2 writes the same bytes ---- */
typedef struct { Lay *L; Wr *w; int fd; uint64_t pos; int st; } Em;

static void fail(Em *e, int st) { if (!e->st) e->st = st; }

static uint8_t *take(Em *e, uint32_t n)
{
    e->pos += n;
    if (!e->w || e->st) return 0;
    uint8_t *p = wr_reserve(e->w, n);
    if (!p) fail(e, e->w->err ? e->w->err : ST_WRITE);
    return p;
}

static void zeros(Em *e, uint64_t n)
{
    while (n) {
        uint32_t k = n > 65536u ? 65536u : (uint32_t)n;
        uint8_t *p = take(e, k);
        if (p) memset(p, 0, k);
        n -= k;
    }
}

static void bytes(Em *e, const void *s, uint32_t n)
{
    uint8_t *p = take(e, n);
    if (p) memcpy(p, s, n);
}

static void align(Em *e) { zeros(e, (16u - (e->pos & 15u)) & 15u); }

static void copy(Em *e, uint64_t src, uint64_t n)
{
    while (n) {
        uint32_t k = n > 65536u ? 65536u : (uint32_t)n;
        uint8_t *p = take(e, k);
        if (p) {
            int st = rd_at(e->fd, src, p, k);
            if (st) fail(e, st);
        }
        src += k;
        n -= k;
    }
}

/* Record a position in pass 1, check it in pass 2. */
static void at(Em *e, uint32_t *where)
{
    if (e->w && *where != e->pos) fail(e, ST_PARAM);
    *where = (uint32_t)e->pos;
}

static void mul_s(uint8_t *p, uint32_t s) { wr32(p, (uint32_t)((int32_t)rd32(p) * (int32_t)s)); }

static void apply_edit(const Lay *L, const Ent *x, uint8_t *p)
{
    uint32_t n = x->size;
    switch (x->edit) {
    case E_MN51: p[10] = 0x0A; break;
    case E_MN54: mul_s(p + 4, L->s); mul_s(p + 12, L->s); break;
    case E_MNB7: memset(p + 62, 0, 18); break;
    case E_NI08: mul_s(p + 4, L->s); mul_s(p + 12, L->s); wr16(p + n - 2u, psm_crc16(p, n - 2u)); break;
    case E_NI0D: p[4] = 10; wr16(p + n - 2u, psm_crc16(p, n - 2u)); break;
    default: break;
    }
}

static void em_ifd(Em *e, Ifd *d, uint32_t base);

static void em_value(Em *e, Ent *x)
{
    Lay *L = e->L;
    uint32_t start = (uint32_t)e->pos, cnt;
    switch (x->kind) {
    case K_FILE:
        if (x->edit == E_NONE) {
            copy(e, x->src, x->size);
        } else {
            uint8_t *p = take(e, x->size);
            if (p) {
                int st = rd_at(e->fd, x->src, p, x->size);
                if (st) fail(e, st);
                else apply_edit(L, x, p);
            }
        }
        break;
    case K_MEM:
        bytes(e, x->mem, x->size);
        break;
    case K_MAP:
        bytes(e, x->mem, 16);
        at(e, &L->map_out);
        zeros(e, MAP_BYTES);
        break;
    case K_MAKERNOTE:
    case K_NEFINFO:
        bytes(e, x->kind == K_MAKERNOTE ? MN_HEAD : NI_HEAD, 18);
        if (x->kind == K_MAKERNOTE) { L->mnbase = start + 10u; em_ifd(e, &L->mn, L->mnbase); }
        else { L->nibase = start + 10u; em_ifd(e, &L->ni, L->nibase); }
        align(e);
        cnt = (uint32_t)e->pos - start;
        if (e->w && cnt != x->count) fail(e, ST_PARAM);
        x->count = cnt;
        x->size = cnt;
        break;
    default:
        break;
    }
}

static void em_ifd(Em *e, Ifd *d, uint32_t base)
{
    at(e, &d->out);
    uint8_t *p = take(e, 2u + 12u * d->n + 4u);
    if (p) {
        wr16(p, d->n);
        for (uint32_t i = 0; i < d->n; ++i) {
            const Ent *x = &d->e[i];
            uint8_t *q = p + 2u + 12u * i;
            wr16(q, x->tag); wr16(q + 2, x->type); wr32(q + 4, x->count);
            if (x->kind == K_INLINE) memcpy(q + 8, x->inl, 4);
            else wr32(q + 8, x->out - base);
        }
        wr32(p + 2u + 12u * d->n, 0);
    }
    for (uint32_t i = 0; i < d->n; ++i) {
        Ent *x = &d->e[i];
        if (x->kind == K_INLINE) continue;
        align(e);
        at(e, &x->out);
        em_value(e, x);
    }
}

static void fixups(Lay *L)
{
    set_inl(ifd_find(&L->ifd0, 0x8769), L->exif.out);
    if (L->has_gps) set_inl(ifd_find(&L->ifd0, 0x8825), L->gps.out);
    set_inl(ifd_find(&L->ifd0, 0x0201), L->thumb_out);
    Ent *e = ifd_find(&L->ifd0, 0x014A);
    if (L->nsub == 1u) set_inl(e, L->sub[0].out);
    else if (e) for (uint32_t i = 0; i < L->nsub; ++i) wr32((uint8_t *)e->mem + 4u * i, L->sub[i].out);
    set_inl(ifd_find(&L->mn, 0x0011), L->prev.out - L->mnbase);
    set_inl(ifd_find(&L->prev, 0x0201), L->prev_out - L->mnbase);
    for (uint32_t i = 0; i < L->nblk; ++i)
        set_inl(ifd_find(&L->sub[L->blk[i].sub], L->blk[i].tag), L->blk[i].out);
}

int lay_emit(Lay *L, Wr *w, int fd)
{
    Em e = {L, w, fd, 0, 0};
    bytes(&e, TIFF_HDR, 8);                                           /* 1 */
    em_ifd(&e, &L->ifd0, 0);                                          /* 2 */
    align(&e); em_ifd(&e, &L->exif, 0);                               /* 3 (maker note inside) */
    align(&e); em_ifd(&e, &L->prev, L->mnbase);                       /* 4 */
    align(&e); at(&e, &L->prev_out); copy(&e, L->prev_src, L->prev_len); align(&e);
    if (L->has_gps) em_ifd(&e, &L->gps, 0);                           /* 5 */
    align(&e); at(&e, &L->thumb_out); copy(&e, L->thumb_src, L->thumb_len);   /* 6 */
    for (uint32_t i = 0; i < L->nsub; ++i) { align(&e); em_ifd(&e, &L->sub[i], 0); }   /* 7 */
    align(&e);                                                        /* 8 */
    for (uint32_t i = 0; i < L->nblk; ++i) {
        align(&e);
        at(&e, &L->blk[i].out);
        if (L->blk[i].raw) break;
        copy(&e, L->blk[i].src, L->blk[i].len);
    }
    at(&e, &L->strip_out);
    if (e.pos > 0x7FFFFFFFull) fail(&e, ST_PARAM);
    if (!w && !e.st) fixups(L);
    L->total = (uint32_t)e.pos;
    return e.st;
}
