/* Group geometry and validation (SPEC 3.1, 5.1) and the row loop: merge, pack, preview map (5.2-5.4, 6.6). */
#include "psm_int.h"

static const uint8_t RGGB[4] = {0, 1, 1, 2};

static int32_t imod(int32_t a, int32_t m) { int32_t r = a % m; return r < 0 ? r + m : r; }

int geo_build(Frame *fr, uint32_t N, Geo *g)
{
    const Rec *r1 = &fr[0].rec;
    const size_t wb_off = offsetof(Rec, wb), wb_len = offsetof(Rec, n) - offsetof(Rec, wb);
    for (uint32_t k = 0; k < N; ++k) {
        const Rec *r = &fr[k].rec;
        if (r->n != N || r->k != k + 1u || r->start != r1->start || r->id != r1->id || memcmp(r->serial, r1->serial, 8))
            return ST_GROUP;
        if (memcmp((const uint8_t *)r + wb_off, (const uint8_t *)r1 + wb_off, wb_len) ||
            memcmp(r->expo, r1->expo, 24))
            return ST_GROUP;
    }
    if (N != 4u && N != 8u && N != 16u && N != 32u) return ST_COUNT;                    /* 5.1(1) */
    uint32_t s = N >= 16u ? 2u : 1u;
    int32_t t[PSM_MAX_N][2], mn[2] = {0x7FFFFFFF, 0x7FFFFFFF};
    for (uint32_t k = 0; k < N; ++k)
        for (int a = 0; a < 2; ++a) {
            int32_t v = fr[k].rec.num[a] * (int32_t)s;
            int32_t m = v < 0 ? -v : v, q = (m + 128) / 256, e = m - 256 * q;
            if (e < 0) e = -e;
            if (4 * e >= 256 * (int32_t)s) return ST_LATTICE;
            t[k][a] = (v < 0 ? q : -q) * (int32_t)(2u / s);
            if (t[k][a] < mn[a]) mn[a] = t[k][a];
        }
    for (uint32_t k = 0; k < N; ++k) {
        Frame *f = &fr[k];
        f->Dx = t[k][0] - mn[0];
        f->Dy = t[k][1] - mn[1];
        if (f->Dx < -16 || f->Dx > 16 || f->Dy < -16 || f->Dy > 16 ||                    /* 5.1(2) */
            ((f->Dx * (int32_t)s) & 1) || ((f->Dy * (int32_t)s) & 1))
            return ST_LATTICE;
        f->dx = f->Dx * (int32_t)s / 2;
        f->dy = f->Dy * (int32_t)s / 2;
    }
    for (uint32_t k = 0; k < N; ++k)                                                      /* 5.1(3) */
        for (int i = 0; i < 4; ++i)
            if (fr[k].rec.black[i] >= 15311u) return ST_PARAM;
    g->N = N; g->s = s;
    g->P = (N == 8u || N == 32u) ? N / 2u : 0u;
    g->nplace = g->P ? g->P : N;
    g->W = 6048u * s; g->H = 4032u * s;
    g->x0 = 8u * s; g->y0 = 4u * s;
    g->row_bytes = ((21u * g->W / 4u) + 15u) & ~15u;
    g->strip_bytes = (uint64_t)g->row_bytes * g->H;
    for (uint32_t k = 0; k < N; ++k) {                                                    /* 5.1(4) */
        const Frame *f = &fr[k];
        if ((int32_t)g->x0 < f->dx || (int32_t)g->y0 < f->dy ||
            (int32_t)(g->x0 + g->W - 1u) > f->dx + (int32_t)(s * (SENSOR_W - 1u)) ||
            (int32_t)(g->y0 + g->H - 1u) > f->dy + (int32_t)(s * (SENSOR_H - 1u)))
            return ST_CROP;
    }
    for (uint32_t i = 0; i < g->P; ++i)                                                   /* 5.1(5) */
        if (fr[i + g->P].Dx != fr[i].Dx || fr[i + g->P].Dy != fr[i].Dy + 4) return ST_LATTICE;
    for (int32_t py = 0; py < 2 * (int32_t)s; ++py)                                       /* 5.1(6) */
        for (int32_t px = 0; px < 2 * (int32_t)s; ++px) {
            uint32_t cnt[3] = {0, 0, 0};
            for (uint32_t k = 0; k < g->nplace; ++k) {
                int32_t ex = px - fr[k].dx, ey = py - fr[k].dy;
                if (imod(ex, (int32_t)s) || imod(ey, (int32_t)s)) continue;
                cnt[RGGB[imod(ey / (int32_t)s, 2) * 2 + imod(ex / (int32_t)s, 2)]]++;
            }
            if (cnt[0] != 1u || cnt[1] != 2u || cnt[2] != 1u) return ST_LATTICE;
        }
    return 0;
}

int geo_frame_order(const Frame *fr, const Geo *g)
{
    if (g->P) return 0;
    for (uint32_t b = 0; b + 4u <= g->N; b += 4u)
        if (fr[b + 3u].Dx != fr[b].Dx || fr[b + 3u].Dy != fr[b].Dy + 2) return ST_LATTICE;
    return 0;
}

/* 32 samples of 14 bits -> 7 little-endian 64-bit words. */
static inline void pack32(const uint16_t *s, uint64_t *o)
{
    uint64_t v[32];
    for (int i = 0; i < 32; ++i) v[i] = s[i];
    o[0] = v[0] | v[1] << 14 | v[2] << 28 | v[3] << 42 | v[4] << 56;
    o[1] = v[4] >> 8 | v[5] << 6 | v[6] << 20 | v[7] << 34 | v[8] << 48 | v[9] << 62;
    o[2] = v[9] >> 2 | v[10] << 12 | v[11] << 26 | v[12] << 40 | v[13] << 54;
    o[3] = v[13] >> 10 | v[14] << 4 | v[15] << 18 | v[16] << 32 | v[17] << 46 | v[18] << 60;
    o[4] = v[18] >> 4 | v[19] << 10 | v[20] << 24 | v[21] << 38 | v[22] << 52;
    o[5] = v[22] >> 12 | v[23] << 2 | v[24] << 16 | v[25] << 30 | v[26] << 44 | v[27] << 58;
    o[6] = v[27] >> 6 | v[28] << 8 | v[29] << 22 | v[30] << 36 | v[31] << 50;
}

static void pack_row(const uint16_t *s, uint32_t ns, uint8_t *out, uint32_t row_bytes)
{
    uint32_t i = 0, ob = 0;
    if (!((uintptr_t)out & 7u)) {
        uint64_t *o = (uint64_t *)(void *)out;
        for (; i + 32u <= ns; i += 32u, o += 7) pack32(s + i, o);
        ob = i / 32u * 56u;
    }
    uint64_t acc = 0;
    uint32_t nb = 0;
    for (; i < ns; ++i) {                         /* rest (and unaligned buffers): bit by bit */
        acc |= (uint64_t)s[i] << nb;
        nb += 14u;
        while (nb >= 8u) { out[ob++] = (uint8_t)acc; acc >>= 8; nb -= 8u; }
    }
    if (nb) out[ob++] = (uint8_t)acc;
    while (ob < row_bytes) out[ob++] = 0;
}

void progress_text(const RowJob *rj)
{
    char t[96];
    Sb b;
    uint32_t total = rj->g->H, pct = total ? (uint32_t)((uint64_t)rj->rows_done * 100u / total) : 0u;
    sb_init(&b, t, sizeof t);
    sb_s(&b, "合成中 "); sb_u(&b, rj->target); sb_c(&b, '/'); sb_u(&b, rj->ntargets); sb_c(&b, ' ');
    sb_s(&b, rj->where); sb_c(&b, ' '); sb_u(&b, pct); sb_c(&b, '%');
    ui_text(t);
    psm_g.last_text = psm_ms();
}

static void add_plain(uint16_t *a, const uint16_t *r, uint32_t cnt, uint32_t step, uint32_t c0, uint32_t c1)
{
    uint32_t i = 0, st2 = 2u * step;
    uint16_t *b = a + step;
    for (; i + 1u < cnt; i += 2u) {
        a[c0] = (uint16_t)(a[c0] + r[i]);
        b[c1] = (uint16_t)(b[c1] + r[i + 1u]);
        a += st2;
        b += st2;
    }
    if (i < cnt) a[c0] = (uint16_t)(a[c0] + r[i]);
}

static void add_pair(uint16_t *a, const uint16_t *r, const uint16_t *q, uint32_t cnt, uint32_t step,
                     uint32_t c0, uint32_t c1)
{
    uint32_t i = 0, st2 = 2u * step;
    uint16_t *b = a + step;
    for (; i + 1u < cnt; i += 2u) {
        a[c0] = (uint16_t)(a[c0] + ((r[i] + q[i]) >> 1));
        b[c1] = (uint16_t)(b[c1] + ((r[i + 1u] + q[i + 1u]) >> 1));
        a += st2;
        b += st2;
    }
    if (i < cnt) a[c0] = (uint16_t)(a[c0] + ((r[i] + q[i]) >> 1));
}

int rows_run(RowJob *rj)
{
    const Geo *g = rj->g;
    Frame *fr = rj->fr;
    uint32_t W = g->W, H = g->H, s = g->s, ns = 3u * W;
    uint16_t *acc = rj->acc;
    uint32_t mi = 0, mfirst = 0;
    memset(rj->csum, 0, MAP_W * 3u * sizeof(uint32_t));
    rj->rows_done = 0;
    for (uint32_t y = 0; y < H; ++y) {
        if (psm_cancelled()) return ST_CANCEL;
        uint64_t t0 = psm_ticks(), tdec = 0;
        memset(acc, 0, ns * sizeof(uint16_t));
        for (uint32_t k = 0; k < g->nplace; ++k) {
            Frame *f = &fr[k];
            int32_t Y = (int32_t)(g->y0 + y) - f->dy;
            if (Y < 0 || Y % (int32_t)s) continue;
            uint32_t sy = (uint32_t)Y / s;
            uint64_t td = psm_ticks();
            int st = raw_row(f, sy, rj->rowa, rj->lut);
            if (!st && g->P) st = sy >= 2u ? raw_row(&fr[k + g->P], sy - 2u, rj->rowb, rj->lut) : ST_PARAM;
            tdec += psm_ticks() - td;
            if (st) return st;
            int32_t X0 = (int32_t)g->x0 - f->dx;
            uint32_t xs = (uint32_t)((int32_t)s - X0 % (int32_t)s) % s, sx0 = ((uint32_t)X0 + xs) / s;
            uint32_t cnt = (W - xs + s - 1u) / s;
            uint32_t py = sy & 1u, ce = RGGB[py * 2u], co = RGGB[py * 2u + 1u];
            uint32_t c0 = (sx0 & 1u) ? co : ce, c1 = (sx0 & 1u) ? ce : co;
            if (g->P) add_pair(acc + 3u * xs, rj->rowa + sx0, rj->rowb + sx0, cnt, 3u * s, c0, c1);
            else add_plain(acc + 3u * xs, rj->rowa + sx0, cnt, 3u * s, c0, c1);
        }
        uint32_t orv = 0;
        for (uint32_t i = 0; i < ns; i += 3u) {
            acc[i + 1u] = (uint16_t)(acc[i + 1u] >> 1);
            orv |= (uint32_t)acc[i] | acc[i + 1u] | acc[i + 2u];
        }
        uint64_t t1 = psm_ticks();
        rj->t_decode += tdec;
        rj->t_merge += t1 - t0 - tdec;
        if (orv > 16383u) return ST_PARAM;
        uint8_t *o = wr_reserve(rj->wr, g->row_bytes);
        if (!o) return rj->wr->err ? rj->wr->err : ST_WRITE;
        pack_row(acc, ns, o, g->row_bytes);
        /* preview map: column sums, then a finished cell row */
        uint32_t *cs = rj->csum;
        const uint16_t *a = acc;
        for (uint32_t j = 0; j < MAP_W; ++j, cs += 3) {
            uint32_t r = 0, gg = 0, b = 0;
            for (uint32_t x = rj->xe[j]; x < rj->xe[j + 1u]; ++x, a += 3) { r += a[0]; gg += a[1]; b += a[2]; }
            cs[0] += r; cs[1] += gg; cs[2] += b;
        }
        if (y + 1u == rj->ye[mi + 1u]) {
            uint32_t rows = rj->ye[mi + 1u] - rj->ye[mi];
            uint16_t *m = rj->mapbuf + (mi - mfirst) * MAP_W * 3u;
            cs = rj->csum;
            for (uint32_t j = 0; j < MAP_W; ++j) {
                uint32_t n = rows * (rj->xe[j + 1u] - rj->xe[j]);
                for (int c = 0; c < 3; ++c) { m[3u * j + (uint32_t)c] = (uint16_t)(cs[3u * j + (uint32_t)c] / n); cs[3u * j + (uint32_t)c] = 0; }
            }
            mi++;
            if (mi - mfirst == 16u || mi == MAP_H) {
                int st = wr_patch(rj->wr, (uint64_t)rj->map_pos + (uint64_t)mfirst * MAP_W * 6u, rj->mapbuf,
                                  (mi - mfirst) * MAP_W * 6u);
                if (st) return st;
                mfirst = mi;
            }
        }
        rj->t_pack += psm_ticks() - t1;
        rj->rows_done = y + 1u;
        if (rj->rows_done == H || psm_ms() - psm_g.last_text >= 500u) progress_text(rj);
        else if (!(rj->rows_done & 7u)) fxh_sleep(0u);
    }
    return 0;
}
