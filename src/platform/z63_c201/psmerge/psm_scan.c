/* Card scan: listing, metadata probe of each candidate NEF, groups, merged outputs, order (SPEC 2). */
#include "psm_int.h"

static const uint8_t TSZ[14] = {0, 1, 1, 2, 4, 8, 1, 1, 2, 4, 8, 4, 8, 4};
static const uint8_t MN_HEAD14[14] = {'N', 'i', 'k', 'o', 'n', 0, 2, 0x11, 0, 0, 'I', 'I', 42, 0};

typedef struct { uint64_t base, limit; uint32_t n; const uint8_t *e; } PIfd;

/* Load an IFD for tag reads: position in [base, limit-2], at most 512 entries, all inside limit. */
static int pifd_load(int fd, uint64_t base, uint64_t limit, uint64_t at, uint8_t *buf, PIfd *d)
{
    if (at < base || at + 2u > limit) return -1;
    uint64_t avail = limit - at;
    uint32_t want = PSM_IFDBUF;
    if (avail < want) want = (uint32_t)avail;
    if (rd_at(fd, at, buf, want)) return -1;
    uint32_t n = rd16(buf);
    if (n > 512u || 2u + 12u * n > want) return -1;
    d->base = base; d->limit = limit; d->n = n; d->e = buf + 2;
    return 0;
}

static const uint8_t *pifd_one(const PIfd *d, uint32_t tag)
{
    const uint8_t *hit = 0;
    for (uint32_t i = 0; i < d->n; ++i) {
        const uint8_t *e = d->e + 12u * i;
        if (rd16(e) == tag) {
            if (hit) return 0;
            hit = e;
        }
    }
    return hit;
}

/* Tag with exactly this type and count; value bytes into out. */
static int pifd_get(int fd, const PIfd *d, uint32_t tag, uint32_t type, uint32_t count, uint8_t *out)
{
    const uint8_t *e = pifd_one(d, tag);
    if (!e || rd16(e + 2) != type || rd32(e + 4) != count || type > 13u) return -1;
    uint32_t size = count * TSZ[type];
    if (size <= 4u) { memcpy(out, e + 8, size); return 0; }
    uint64_t at = d->base + rd32(e + 8);
    if (at + size > d->limit) return -1;
    return rd_at(fd, at, out, size) ? -1 : 0;
}

static int start_word_ok(uint32_t s)
{
    uint32_t folder = (s >> 19) & 0x3FFu, file = (s >> 5) & 0x3FFFu;
    return !(s >> 30) && folder >= 100u && folder <= 999u && file >= 1u && file <= 9999u && (s & 31u) == 2u;
}

int psm_probe(uint8_t (*bufs)[PSM_IFDBUF], int fd, uint64_t fsize, Rec *r, int *klass)
{
    uint8_t b[32];
    PIfd i0, ex, mn;
    memset(r, 0, sizeof *r);
    *klass = PK_OTHER;
    if (rd_at(fd, 0, b, 8)) return ST_READ;                                       /* 1 */
    if (b[0] != 'I' || b[1] != 'I' || b[2] != 42 || b[3] != 0) return ST_UNSUPPORTED;
    if (pifd_load(fd, 0, fsize, rd32(b + 4), bufs[0], &i0) ||                     /* 2 */
        pifd_get(fd, &i0, 0x0110, 2, 11, b) || memcmp(b, "NIKON Z6_3", 11))
        return ST_UNSUPPORTED;
    *klass = PK_REFUSED;
    if (pifd_get(fd, &i0, 0x8769, 4, 1, b)) return ST_MALFORMED;                 /* 3 */
    if (pifd_load(fd, 0, fsize, rd32(b), bufs[1], &ex)) return ST_MALFORMED;      /* 4 */
    const uint8_t *e = pifd_one(&ex, 0x927C);
    if (!e || rd16(e + 2) != 7u || rd32(e + 4) < 18u || (uint64_t)rd32(e + 8) + rd32(e + 4) > fsize)
        return ST_MALFORMED;
    uint64_t mns = rd32(e + 8), mnl = rd32(e + 4);
    if (rd_at(fd, mns, b, 18) || memcmp(b, MN_HEAD14, 14)) return ST_MALFORMED;  /* 5 */
    uint64_t B = mns + 10u, L = mns + mnl;
    uint32_t mo = rd32(b + 14);
    if (mo > L - B || pifd_load(fd, B, L, B + mo, bufs[2], &mn)) return ST_MALFORMED;
    if (pifd_get(fd, &mn, 0x005E, 7, 28, b)) return ST_MALFORMED;                /* 6 */
    if (memcmp(b, "0100", 4)) return ST_UNSUPPORTED;
    if (b[4] == 0) { *klass = PK_ORDINARY; return ST_CONFIG; }
    if (b[4] > 4) return ST_UNSUPPORTED;
    uint32_t N = 4u << (b[4] - 1u), place = b[5];
    if (pifd_get(fd, &mn, 0x0056, 7, 16, b) || memcmp(b, "0100", 4)) return ST_GROUP;   /* 7 */
    uint32_t S = rd32(b + 4), k = rd32(b + 8);
    if (!start_word_ok(S) || rd32(b + 12) != 1u || k < 1u || k > N) return ST_GROUP;
    if (pifd_get(fd, &mn, 0x00A7, 4, 1, b)) return ST_GROUP;                     /* 8 */
    uint32_t count = rd32(b);
    if (count < k) return ST_GROUP;
    if (pifd_get(fd, &mn, 0x001D, 2, 8, r->serial) ||                             /* 9 */
        pifd_get(fd, &ex, 0x9003, 2, 20, r->time) || r->time[19] != 0)
        return ST_GROUP;
    *klass = PK_FRAME;
    r->n = (uint8_t)N; r->k = (uint8_t)k; r->id = S; r->start = count - k + 1u;
    uint32_t h = (N == 8u || N == 32u) ? N / 2u : N;                              /* 10 */
    uint32_t want = k <= h ? k : 16u + k - h;
    if (place != want) return ST_GROUP;
    if (pifd_get(fd, &mn, 0x0054, 7, 20, b)) return ST_LATTICE;                  /* 11 */
    if (memcmp(b, "0100", 4)) return ST_GROUP;
    for (int a = 0; a < 2; ++a) {
        int32_t num = (int32_t)rd32(b + 4 + 8 * a);
        uint32_t den = rd32(b + 8 + 8 * a);
        r->num[a] = num; r->den[a] = den;
        if (den != 256u || num < -4096 || num > 4096) return ST_LATTICE;
    }
    if (pifd_get(fd, &mn, 0x000C, 5, 4, b)) return ST_GROUP;                     /* 12 */
    for (int i = 0; i < 8; ++i) {
        r->wb[i] = rd32(b + 4 * i);
        if (r->wb[i] < 1u || r->wb[i] > 1000000u) return ST_GROUP;
    }
    if (pifd_get(fd, &mn, 0x003D, 3, 4, b)) return ST_GROUP;                     /* 13 */
    for (int i = 0; i < 4; ++i) r->black[i] = (uint16_t)rd16(b + 2 * i);
    if (pifd_get(fd, &mn, 0x0045, 3, 4, b)) return ST_GROUP;                     /* 14 */
    for (int i = 0; i < 4; ++i) r->crop[i] = (uint16_t)rd16(b + 2 * i);
    if (pifd_get(fd, &mn, 0x001B, 3, 7, b)) return ST_GROUP;                     /* 15 */
    for (int i = 0; i < 7; ++i) r->sizes[i] = (uint16_t)rd16(b + 2 * i);
    if (r->sizes[1] != SENSOR_W || r->sizes[2] != SENSOR_H || r->sizes[3] != SENSOR_W ||   /* 16 */
        r->sizes[4] != SENSOR_H || r->crop[0] != 8 || r->crop[1] != 4 || r->crop[2] != 6048 || r->crop[3] != 4032)
        return ST_CROP;
    if (pifd_get(fd, &ex, 0x829A, 5, 1, r->expo) || pifd_get(fd, &ex, 0x829D, 5, 1, r->fnum) ||   /* 17 */
        pifd_get(fd, &ex, 0x8827, 3, 1, b) || pifd_get(fd, &ex, 0x920A, 5, 1, r->focal))
        return ST_GROUP;
    r->iso = (uint16_t)rd16(b);
    return ST_OK;
}

void frm_path(const Scan *sc, const Frm *f, char *out)
{
    Sb b;
    sb_init(&b, out, PSM_PATH);
    sb_s(&b, "A:\\"); sb_s(&b, sc->dcim); sb_c(&b, '\\');
    sb_s(&b, sc->folders[f->folder]); sb_c(&b, '\\'); sb_s(&b, f->name);
}

int grp_mergeable(const Grp *g)
{
    return (g->n == 4 || g->n == 8 || g->n == 16 || g->n == 32) && g->present == g->n && !g->dup && !g->status;
}

static void refused(Scan *sc, int st, const char *path)
{
    if (!sc->c_refused++) {
        sc->refused_status = (uint32_t)st;
        uint32_t i = 0;
        for (; i < 47u && path[i]; ++i) sc->refused_path[i] = path[i];
        sc->refused_path[i] = 0;
    }
}

static int add_frame(Scan *sc, uint32_t folder, const char *name, uint64_t lsize, const Rec *r, int st)
{
    if (sc->nframes >= PSM_MAX_FRAMES) return ST_LIMIT;
    uint32_t fi = sc->nframes;
    Frm *f = &sc->frames[fi];
    memcpy(&f->r, r, sizeof *r);
    f->lsize = (uint32_t)lsize;
    f->folder = (uint16_t)folder;
    f->status = (uint8_t)st;
    uint32_t i = 0;
    for (; i < 12u && name[i]; ++i) f->name[i] = name[i];
    f->name[i] = 0;
    Grp *g = 0;
    for (uint32_t gi = sc->ngroups; gi-- > 0;) {
        Grp *c = &sc->groups[gi];
        if (c->card == 0 && c->start == r->start && c->id == r->id && c->n == r->n && !memcmp(c->serial, r->serial, 8)) {
            g = c;
            break;
        }
    }
    if (!g) {
        if (sc->ngroups >= PSM_MAX_GROUPS) return ST_LIMIT;
        g = &sc->groups[sc->ngroups++];
        memset(g, 0, sizeof *g);
        g->start = r->start; g->id = r->id; g->n = r->n;
        memcpy(g->serial, r->serial, 8);
        memcpy(g->time, r->time, 20);
        for (uint32_t k = 0; k < PSM_MAX_N; ++k) g->slot[k] = NO_SLOT;
    }
    sc->nframes++;
    sc->c_frames++;
    uint32_t k = r->k - 1u;
    if (g->slot[k] != NO_SLOT) {
        g->dup = 1;
    } else {
        g->slot[k] = (uint16_t)fi;
        g->present++;
        if (k == 0) memcpy(g->time, r->time, 20);
    }
    if (!g->status && st) g->status = (uint8_t)st;
    return 0;
}

static int probe_one(Scan *sc, uint32_t folder, const char *name, uint64_t lsize)
{
    char path[PSM_PATH];
    Sb b;
    sb_init(&b, path, sizeof path);
    sb_s(&b, "A:\\"); sb_s(&b, sc->dcim); sb_c(&b, '\\'); sb_s(&b, sc->folders[folder]); sb_c(&b, '\\'); sb_s(&b, name);
    sc->c_nef++;
    int fd = fxh_open(path, HOST_READ);
    if (fd < 0) { refused(sc, ST_READ, path); return 0; }
    Rec rec;
    int klass = PK_REFUSED, st;
    int64_t fs = fxh_size(fd);
    if (fs < 0) { st = ST_READ; memset(&rec, 0, sizeof rec); }
    else st = psm_probe(sc->ifdbuf, fd, (uint64_t)fs, &rec, &klass);
    if (fxh_close(fd)) return ST_READ;
    switch (klass) {
    case PK_ORDINARY: sc->c_ordinary++; return 0;
    case PK_OTHER: sc->c_other++; return 0;
    case PK_REFUSED: refused(sc, st, path); return 0;
    default:
        if (!st && (uint64_t)fs != lsize) st = ST_GROUP;
        return add_frame(sc, folder, name, lsize, &rec, st);
    }
}

static int is_digit(char c) { return c >= '0' && c <= '9'; }

/* Completed outputs in FENESTRA\MERGED that belong to DCIM folder f (SPEC 2.5). */
static int collect_merged(Scan *sc, uint32_t f)
{
    char (*names)[FXD_NAME_MAX] = psm_g.names;
    const char *folder = sc->folders[f];
    uint32_t fl = slen(folder);
    int32_t n = fxd_list("A:\\FENESTRA\\MERGED", FXD_FILES, names, psm_g.sizes, PSM_LIST_CAP);
    if (n < 0) n = 0;
    for (uint32_t i = 0; i < (uint32_t)n; ++i) {
        if ((i + 1u) % 16u == 0) fxh_sleep(0u);
        const char *nm = names[i];
        uint32_t len = slen(nm);
        if (len <= fl + 1u || !ieqn(nm, folder, fl) || nm[fl] != '_') continue;
        const char *R = nm + fl + 1u;
        uint32_t rl = len - fl - 1u;
        if (rl < 13u || len + 7u > 120u || !ieq(R + rl - 5u, ".NEFX")) continue;
        uint32_t core = rl - 5u, pe = core;
        if (!(core >= 7u && ieqn(R + core - 7u, "_MERGED", 7))) {
            pe = 0;
            if (core >= 3u && is_digit(R[core - 1u]) && is_digit(R[core - 2u]) && R[core - 3u] == '_' && R[core - 2u] != '0')
                pe = core - 3u;
            else if (core >= 2u && R[core - 2u] == '_' && R[core - 1u] >= '2' && R[core - 1u] <= '9')
                pe = core - 2u;
            if (pe < 7u || !ieqn(R + pe - 7u, "_MERGED", 7)) continue;
        }
        uint32_t stem = pe - 7u;
        if (stem < 1u || stem > 8u) continue;
        char p[PSM_PATH];
        Sb b;
        sb_init(&b, p, sizeof p);
        sb_s(&b, "MERGED\\"); sb_s(&b, nm);
        if (!file_nonempty(p)) continue;
        sb_s(&b, ".OK");
        if (!file_nonempty(p)) continue;
        if (sc->nmrec >= PSM_MAX_MREC) return ST_LIMIT;
        MRec *m = &sc->mrec[sc->nmrec++];
        m->folder = (uint16_t)f;
        for (uint32_t j = 0; j < stem; ++j) m->stem[j] = R[j];
        m->stem[stem] = 0;
    }
    return 0;
}

static int scan_inner(Scan *sc)
{
    char (*names)[FXD_NAME_MAX] = psm_g.names;
    char path[PSM_PATH];
    Sb b;
    sc->c_folders = 1;
    int32_t n = fxd_list("A:\\", FXD_FOLDERS, names, psm_g.sizes, PSM_LIST_CAP);
    int found = 0;
    for (int32_t i = 0; i < n && i < (int32_t)PSM_LIST_CAP; ++i)
        if (slen(names[i]) == 4u && ieq(names[i], "DCIM")) {
            memcpy(sc->dcim, names[i], 5);
            found = 1;
            break;
        }
    if (!found) return 0;
    sb_init(&b, path, sizeof path);
    sb_s(&b, "A:\\"); sb_s(&b, sc->dcim);
    n = fxd_list(path, FXD_FOLDERS, names, psm_g.sizes, PSM_LIST_CAP);
    if (n < 0) { ui_text("状态: 读取文件夹失败"); return ST_READ; }
    if ((uint32_t)n >= PSM_LIST_CAP) { ui_text("状态: 文件夹中文件太多"); return ST_READ; }
    for (uint32_t i = 0; i < (uint32_t)n; ++i) {
        uint32_t len = slen(names[i]);
        if (len < 1u || len > 12u || names[i][0] == '.') continue;
        if (sc->nfolders >= PSM_MAX_FOLDERS) return ST_LIMIT;
        memcpy(sc->folders[sc->nfolders++], names[i], len + 1u);
    }
    for (uint32_t f = 0; f < sc->nfolders; ++f) {
        sc->c_folders++;
        int st = collect_merged(sc, f);
        if (st) return st;
        sb_init(&b, path, sizeof path);
        sb_s(&b, "A:\\"); sb_s(&b, sc->dcim); sb_c(&b, '\\'); sb_s(&b, sc->folders[f]);
        n = fxd_list(path, FXD_FILES, names, psm_g.sizes, PSM_LIST_CAP);
        if (n < 0) { ui_text("状态: 读取文件夹失败"); return ST_READ; }
        if ((uint32_t)n >= PSM_LIST_CAP) { ui_text("状态: 文件夹中文件太多"); return ST_READ; }
        for (uint32_t i = 0; i < (uint32_t)n; ++i) {
            const char *nm = names[i];
            uint32_t len = slen(nm);
            uint64_t sz = psm_g.sizes[i];
            int cand = len >= 5u && len <= 12u && nm[0] != '.' && ieq(nm + len - 4u, ".NEF") && sz >= 1u && sz <= 0xFFFFFFFFull;
            if (cand) {
                if (psm_cancelled()) return ST_CANCEL;
                ui_step("状态: 正在查找");
                st = probe_one(sc, f, nm, sz);
                if (st) return st;
            }
            if ((i + 1u) % 16u == 0) fxh_sleep(0u);
        }
    }
    return 0;
}

/* Newer first: time (19 bytes), group start, card A first, group id (SPEC 2.6). */
static int newer(const Grp *a, const Grp *b)
{
    for (int i = 0; i < 19; ++i)
        if (a->time[i] != b->time[i]) return a->time[i] > b->time[i];
    if (a->start != b->start) return a->start > b->start;
    if (a->card != b->card) return a->card < b->card;
    return a->id > b->id;
}

int psm_scan(Scan *sc)
{
    uint32_t t0 = psm_ms();
    int st = scan_inner(sc);
    sc->scan_ms = psm_ms() - t0;
    for (uint32_t i = 0; i < sc->ngroups; ++i) {          /* stable insertion sort */
        uint32_t j = i;
        while (j > 0 && newer(&sc->groups[i], &sc->groups[sc->order[j - 1u]])) {
            sc->order[j] = sc->order[j - 1u];
            --j;
        }
        sc->order[j] = (uint16_t)i;
    }
    for (uint32_t i = 0; i < sc->ngroups; ++i) {
        Grp *g = &sc->groups[i];
        g->merged = 0;
        if (g->slot[0] == NO_SLOT) continue;
        const Frm *f = &sc->frames[g->slot[0]];
        uint32_t sl = slen(f->name) - 4u;
        for (uint32_t m = 0; m < sc->nmrec; ++m) {
            const MRec *r = &sc->mrec[m];
            if (r->folder == f->folder && slen(r->stem) == sl && ieqn(r->stem, f->name, sl)) { g->merged = 1; break; }
        }
    }
    return st;
}
