/* Entry points, job sequence, per-group writing sequence, naming and logs (SPEC 1.2, 2.7, 7, 8). */
#include "psm_int.h"

#define LOG_HALF 65536u
#define WORK_ALIGN(x) (((x) + 63u) & ~63u)

typedef struct {
    Scan scan;
    Frame fr[PSM_MAX_N];
    uint16_t targets[PSM_MAX_GROUPS];
} Job;

typedef struct {
    int status;
    uint32_t rows, named;
    char out_engine[PSM_PATH];
    char out_card[PSM_PATH];
    uint32_t open_ms, rows_ms, finish_ms, decode_ms, merge_ms, pack_ms, read_ms, write_ms;
    uint32_t reads, read_kib, writes, write_kib, cache_kib, work_bytes;
} TRes;

static char *log_buf;                    /* [0, 64K): old log tail, [64K, 128K): this job's text */
static Sb lg;
static Job *job;

static const char NO_MERGED[] = "状态: 请先建 FENESTRA\\MERGED";
static const char PREPARING[] = "状态: 正在准备";

/* ---- small pieces ---- */
static void job_reset(void)
{
    psm_g.cancel = 0;
    psm_g.press[0] = fxh_presses(0);
    psm_g.press[1] = fxh_presses(1);
    psm_g.last_text = 0;
    rd_reset();
}

static int merged_probe(void)
{
    if (fxh_save("MERGED\\PSMPROBE.TMP", "", 0) != 0) return 0;
    (void)fxh_remove("MERGED\\PSMPROBE.TMP");
    return 1;
}

static int job_alloc(void)
{
    log_buf = (char *)psm_alloc(2u * LOG_HALF);
    job = (Job *)psm_alloc((uint32_t)sizeof(Job));
    if (!log_buf || !job || !psm_g.names) {
        psm_free(log_buf); psm_free(job);
        log_buf = 0; job = 0;
        return 0;
    }
    memset(job, 0, sizeof *job);
    sb_init(&lg, log_buf + LOG_HALF, LOG_HALF);
    return 1;
}

static void job_free(void)
{
    psm_free(log_buf); psm_free(job);
    log_buf = 0; job = 0;
}

static void final_text(int st, uint32_t merged, uint32_t attempted, uint32_t ms, int run)
{
    char t[96];
    Sb b;
    sb_init(&b, t, sizeof t);
    if (st == ST_OK) {
        sb_s(&b, "完成: 合成 "); sb_u(&b, merged); sb_c(&b, '/'); sb_u(&b, attempted);
        sb_s(&b, " 组, "); sb_u(&b, ms / 1000u); sb_s(&b, " 秒");
    } else if (st == ST_NOTHING && run) {
        sb_s(&b, "没有新的像素位移组");
    } else if (st == ST_CANCEL) {
        sb_s(&b, "已取消");
    } else {
        sb_s(&b, "出错 "); sb_u(&b, (uint32_t)st); sb_s(&b, ", 见 PSMERGE.LOG");
    }
    ui_text(t);
}

static void write_read_log(int st, uint32_t merged, uint32_t attempted, uint32_t groups, uint32_t ms)
{
    char t[256];
    Sb b;
    sb_init(&b, t, sizeof t);
    sb_s(&b, "status "); sb_u(&b, (uint32_t)st); sb_s(&b, ", merged "); sb_u(&b, merged); sb_c(&b, '/');
    sb_u(&b, attempted); sb_s(&b, ", groups "); sb_u(&b, groups); sb_s(&b, ", "); sb_u(&b, ms); sb_s(&b, " ms\r\n");
    rd_report(&b);
    sb_s(&b, "\r\n");
    (void)fxh_save("PSMREAD.LOG", t, b.len);
    rd_release();
}

static void write_merge_log(void)
{
    char *nt = log_buf + LOG_HALF, *start = nt;
    int fd = fxh_open("PSMERGE.LOG", HOST_READ);
    if (fd >= 0) {
        int64_t sz = fxh_size(fd);
        if (sz > 0) {
            uint32_t keep = (uint64_t)sz > LOG_HALF ? LOG_HALF : (uint32_t)sz;
            if (!rd_at(fd, (uint64_t)sz - keep, nt - keep, keep)) {
                start = nt - keep;
                if ((uint64_t)sz > keep) {               /* cut: drop the partial first line */
                    while (start < nt && *start != '\n') ++start;
                    if (start < nt) ++start;
                }
            }
        }
        (void)fxh_close(fd);
    }
    (void)fxh_remove("PSMERGE.LOG");
    (void)fxh_save("PSMERGE.LOG", start, (uint32_t)(nt - start) + lg.len);
}

static void log_card(const Scan *sc, int st)
{
    sb_s(&lg, "card A folders "); sb_u(&lg, sc->c_folders);
    sb_s(&lg, " nef "); sb_u(&lg, sc->c_nef);
    sb_s(&lg, " ordinary "); sb_u(&lg, sc->c_ordinary);
    sb_s(&lg, " frames "); sb_u(&lg, sc->c_frames);
    sb_s(&lg, " other "); sb_u(&lg, sc->c_other);
    sb_s(&lg, " refused "); sb_u(&lg, sc->c_refused);
    if (sc->c_refused) {
        sb_s(&lg, " status "); sb_u(&lg, sc->refused_status);
        sb_s(&lg, " first "); sb_s(&lg, sc->refused_path);
    }
    sb_s(&lg, " scan_ms "); sb_u(&lg, sc->scan_ms);
    if (st) { sb_s(&lg, " status "); sb_u(&lg, (uint32_t)st); sb_s(&lg, " scan\n"); return; }
    sb_s(&lg, "\ncard B absent\n");
}

static void log_groups(const Scan *sc)
{
    char p[PSM_PATH];
    sb_s(&lg, "groups "); sb_u(&lg, sc->ngroups); sb_c(&lg, '\n');
    for (uint32_t i = 0; i < sc->ngroups; ++i) {
        const Grp *g = &sc->groups[sc->order[i]];
        uint32_t lo = 0;
        while (lo < g->n && g->slot[lo] == NO_SLOT) ++lo;
        frm_path(sc, &sc->frames[g->slot[lo < g->n ? lo : 0]], p);
        sb_s(&lg, "group "); sb_u(&lg, i + 1u); sb_c(&lg, ' '); sb_s(&lg, p);
        sb_s(&lg, " frames "); sb_u(&lg, g->present); sb_c(&lg, '/'); sb_u(&lg, g->n);
        sb_s(&lg, " start "); sb_u(&lg, g->start); sb_s(&lg, " id "); sb_u(&lg, g->id); sb_s(&lg, " time ");
        for (int k = 0; k < 19; ++k) sb_c(&lg, g->time[k] == ' ' ? '_' : g->time[k] ? (char)g->time[k] : '_');
        sb_s(&lg, g->merged ? " merged" : " unmerged");
        if (g->dup) sb_s(&lg, " duplicate");
        if (g->status) { sb_s(&lg, " status "); sb_u(&lg, g->status); }
        else if (!grp_mergeable(g)) sb_s(&lg, " incomplete");
        sb_c(&lg, '\n');
    }
}

static void log_key(const char *k, uint32_t v) { sb_c(&lg, ' '); sb_s(&lg, k); sb_c(&lg, ' '); sb_u(&lg, v); }

static void log_target(const Scan *sc, const Grp *g, uint32_t i, uint32_t n, const TRes *r)
{
    char p[PSM_PATH];
    frm_path(sc, &sc->frames[g->slot[0]], p);
    sb_s(&lg, "target "); sb_u(&lg, i); sb_c(&lg, '/'); sb_u(&lg, n); sb_c(&lg, ' '); sb_s(&lg, p);
    sb_s(&lg, " status "); sb_u(&lg, (uint32_t)r->status);
    if (r->named) { sb_s(&lg, " output "); sb_s(&lg, r->out_engine); }
    log_key("rows", r->rows);
    log_key("open_ms", r->open_ms); log_key("rows_ms", r->rows_ms); log_key("finish_ms", r->finish_ms);
    log_key("merge_ms", r->merge_ms); log_key("decode_ms", r->decode_ms); log_key("pack_ms", r->pack_ms);
    log_key("read_ms", r->read_ms); log_key("write_ms", r->write_ms);
    log_key("reads", r->reads); log_key("read_kib", r->read_kib);
    log_key("writes", r->writes); log_key("write_kib", r->write_kib);
    log_key("cache_kib", r->cache_kib); log_key("memory_bytes", r->work_bytes);
    sb_c(&lg, '\n');
}

/* ---- naming (SPEC 7.1) ---- */
static int name_ok(const char *p)
{
    uint32_t n = slen(p);
    if (n < 4u || n >= 128u || p[0] != 'A' || p[1] != ':' || p[2] != '\\') return 0;
    for (uint32_t i = 3, s = 3;; ++i) {
        char c = p[i];
        if (c == '\\' || !c) {
            if (i == s || p[s] == '.') return 0;
            if (!c) return 1;
            s = i + 1u;
        } else if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                     c == '_' || c == '-' || c == '.')) {
            return 0;
        }
    }
}

static int choose_name(const Scan *sc, const Grp *g, const Frame *fr, TRes *r)
{
    uint32_t N = g->n, L = slen(fr[0].path);
    if (L < 5u || L + 9u > 128u) return ST_GROUP;
    Sb b;
    sb_init(&b, r->out_engine, PSM_PATH);
    sb_n(&b, fr[0].path, L - 4u);
    sb_s(&b, "_MERGED.NEFX");
    for (uint32_t k = 0; k < N; ++k)
        if (!name_ok(fr[k].path)) return ST_CONFIG;
    if (!name_ok(r->out_engine)) return ST_CONFIG;
    for (uint32_t a = 0; a < N; ++a)
        for (uint32_t c = a + 1u; c < N; ++c)
            if (ieq(fr[a].path, fr[c].path)) return ST_GROUP;
    r->named = 1;
    const Frm *f1 = &sc->frames[g->slot[0]];
    for (uint32_t n = 1; n <= 99u; ++n) {
        char ok[PSM_PATH + 4];
        sb_init(&b, r->out_card, PSM_PATH);
        sb_s(&b, "MERGED\\"); sb_s(&b, sc->folders[f1->folder]); sb_c(&b, '_');
        sb_n(&b, f1->name, slen(f1->name) - 4u); sb_s(&b, "_MERGED");
        if (n > 1u) { sb_c(&b, '_'); sb_u(&b, n); }
        sb_s(&b, ".NEFX");
        sb_init(&b, ok, sizeof ok);
        sb_s(&b, r->out_card); sb_s(&b, ".OK");
        if (!file_nonempty(r->out_card) || !file_nonempty(ok)) return 0;
    }
    return ST_EXISTS;
}

static void remove_output(const char *path)
{
    if (!fxh_remove(path)) return;
    int fd = fxh_open(path, HOST_READ);
    if (fd < 0) return;                       /* missing: fine */
    (void)fxh_close(fd);
    fd = fxh_open(path, HOST_WRITE);          /* deleting refused: truncate */
    if (fd >= 0) (void)fxh_close(fd);
}

static void remove_ok(const char *card)
{
    char ok[PSM_PATH + 4];
    Sb b;
    sb_init(&b, ok, sizeof ok);
    sb_s(&b, card); sb_s(&b, ".OK");
    remove_output(ok);
}

/* ---- one group (SPEC 7.2) ---- */
static int merge_group(Job *jb, Grp *g, uint32_t ti, uint32_t tn, uint32_t wsize, TRes *res, int *created)
{
    Scan *sc = &jb->scan;
    Frame *fr = jb->fr;
    uint32_t N = g->n;
    int st = 0, out_fd = -1;
    uint8_t *work = 0, *batch = 0;
    Lay *L = 0;
    Geo geo;
    Wr wr;
    RowJob rj;
    uint64_t t_start = psm_ticks(), t_rows = 0, t_fin = 0, rt0 = psm_g.read_ticks;
    uint32_t reads0 = psm_g.nreads;
    uint64_t rbytes0 = psm_g.read_bytes;
    memset(res, 0, sizeof *res);
    memset(&wr, 0, sizeof wr);
    memset(&rj, 0, sizeof rj);
    memset(&geo, 0, sizeof geo);
    *created = 0;
    for (uint32_t k = 0; k < PSM_MAX_N; ++k) { memset(&fr[k], 0, sizeof fr[k]); fr[k].fd = -1; }
    /* progress line of this group */
    {
        const Frm *f1 = &sc->frames[g->slot[0]];
        char w[32];
        Sb b;
        sb_init(&b, w, 13);
        sb_s(&b, "A:"); sb_s(&b, sc->folders[f1->folder]);
        sb_init(&b, rj.where, sizeof rj.where);
        sb_s(&b, w); sb_c(&b, ' ');
        uint32_t sl = slen(f1->name) - 4u;
        sb_n(&b, f1->name + (sl > 4u ? sl - 4u : 0u), sl > 4u ? 4u : sl);
        rj.target = ti; rj.ntargets = tn;
        geo.H = 0;
        rj.g = &geo;
        psm_g.last_text = 0;
        progress_text(&rj);
    }
    /* 1: open and check the frames */
    for (uint32_t k = 0; k < N; ++k) {
        Frame *F = &fr[k];
        const Frm *sf = &sc->frames[g->slot[k]];
        if (psm_cancelled()) { st = ST_CANCEL; goto done; }
        ui_step("状态: 正在读取");
        frm_path(sc, sf, F->path);
        F->fd = fxh_open(F->path, HOST_READ);
        if (F->fd < 0) { st = ST_READ; goto done; }
        int64_t sz = fxh_size(F->fd);
        if (sz < 0) { st = ST_READ; goto done; }
        F->size = (uint64_t)sz;
        if (F->size != sf->lsize) { st = ST_GROUP; goto done; }
        int klass;
        if ((st = psm_probe(sc->ifdbuf, F->fd, F->size, &F->rec, &klass))) goto done;
        if (memcmp(&F->rec, &sf->r, sizeof(Rec))) { st = ST_GROUP; goto done; }
        if ((st = raw_setup(F, sc->ifdbuf))) goto done;
        F->keep = N < 16u || k < 11u;
        if (!F->keep) {
            int c = fxh_close(F->fd);
            F->fd = -1;
            if (c) { st = ST_READ; goto done; }
        }
    }
    /* 2: geometry */
    if ((st = geo_build(fr, N, &geo))) goto done;
    for (uint32_t k = 0; k < N; ++k)
        if (fr[k].raw_w != SENSOR_W || fr[k].raw_h != SENSOR_H || fr[k].cfa[0] != 0 || fr[k].cfa[1] != 1 ||
            fr[k].cfa[2] != 1 || fr[k].cfa[3] != 2) { st = ST_GROUP; goto done; }
    /* 3: name */
    ui_step(PREPARING);
    if ((st = choose_name(sc, g, fr, res))) goto done;
    /* 4: memory, frame order, layout */
    ui_step(PREPARING);
    {
        uint32_t W = geo.W;
        uint32_t o_acc = 0, o_ra = o_acc + WORK_ALIGN(3u * W * 2u), o_rb = o_ra + WORK_ALIGN(SENSOR_W * 2u);
        uint32_t o_lut = o_rb + WORK_ALIGN(SENSOR_W * 2u), o_xe = o_lut + WORK_ALIGN((1u << HUFF_BITS) * 4u);
        uint32_t o_ye = o_xe + WORK_ALIGN((MAP_W + 1u) * 4u), o_cs = o_ye + WORK_ALIGN((MAP_H + 1u) * 4u);
        uint32_t o_map = o_cs + WORK_ALIGN(MAP_W * 3u * 4u), o_lay = o_map + WORK_ALIGN(16u * MAP_W * 6u);
        uint32_t total = o_lay + WORK_ALIGN((uint32_t)sizeof(Lay));
        res->work_bytes = total + BATCH_BYTES + N * wsize;
        res->cache_kib = N * wsize / 1024u;
        work = (uint8_t *)psm_alloc(total);
        batch = (uint8_t *)psm_alloc(BATCH_BYTES);
        for (uint32_t k = 0; k < N && work && batch; ++k) {
            fr[k].win = (uint8_t *)psm_alloc(wsize);
            fr[k].wcap = wsize;
            if (!fr[k].win) break;
        }
        if (!work || !batch || !fr[N - 1u].win) { st = ST_NOMEM; goto done; }
        rj.acc = (uint16_t *)(void *)(work + o_acc);
        rj.rowa = (uint16_t *)(void *)(work + o_ra);
        rj.rowb = (uint16_t *)(void *)(work + o_rb);
        rj.lut = (const int32_t *)(void *)(work + o_lut);
        rj.xe = (uint32_t *)(void *)(work + o_xe);
        rj.ye = (uint32_t *)(void *)(work + o_ye);
        rj.csum = (uint32_t *)(void *)(work + o_cs);
        rj.mapbuf = (uint16_t *)(void *)(work + o_map);
        L = (Lay *)(void *)(work + o_lay);
        huff_build((int32_t *)(void *)(work + o_lut));
        for (uint32_t j = 0; j <= MAP_W; ++j) rj.xe[j] = (uint32_t)((uint64_t)j * geo.W / MAP_W);
        for (uint32_t i = 0; i <= MAP_H; ++i) rj.ye[i] = (uint32_t)((uint64_t)i * geo.H / MAP_H);
    }
    if ((st = geo_frame_order(fr, &geo))) goto done;
    if ((st = lay_prepare(L, &fr[0], &geo))) goto done;
    /* 5: create */
    ui_step(PREPARING);
    remove_ok(res->out_card);
    out_fd = fxh_open(res->out_card, HOST_WRITE);
    if (out_fd < 0) { st = ST_WRITE; goto done; }
    *created = 1;
    /* 6: header */
    ui_step(PREPARING);
    wr_init(&wr, out_fd, batch, BATCH_BYTES);
    if ((st = lay_emit(L, &wr, fr[0].fd))) goto done;
    /* 7: rows */
    t_rows = psm_ticks();
    rj.fr = fr;
    rj.wr = &wr;
    rj.map_pos = L->map_out;
    st = rows_run(&rj);
    res->rows = rj.rows_done;
    t_fin = psm_ticks();
    if (st) goto done;
    /* 8: close */
    if ((st = wr_flush(&wr))) goto done;
    for (uint32_t k = 0; k < N; ++k)
        if (fr[k].fd >= 0) {
            int c = fxh_close(fr[k].fd);
            fr[k].fd = -1;
            if (c && !st) st = ST_READ;
        }
    if (st) goto done;
    {
        int c = fxh_close(out_fd);
        out_fd = -1;
        if (c) { st = ST_WRITE; goto done; }
    }
    /* 9: completion marker */
    {
        char ok[PSM_PATH + 4];
        Sb b;
        sb_init(&b, ok, sizeof ok);
        sb_s(&b, res->out_card); sb_s(&b, ".OK");
        if (fxh_save(ok, "ok\n", 3)) st = ST_WRITE;
    }
done:
    for (uint32_t k = 0; k < N; ++k)
        if (fr[k].fd >= 0) { (void)fxh_close(fr[k].fd); fr[k].fd = -1; }
    if (out_fd >= 0) (void)fxh_close(out_fd);
    if (st && *created) {
        remove_output(res->out_card);
        remove_ok(res->out_card);
    }
    for (uint32_t k = 0; k < N; ++k) { psm_free(fr[k].win); fr[k].win = 0; }
    psm_free(batch);
    psm_free(work);
    uint64_t t_end = psm_ticks();
    res->status = st;
    if (!t_rows) t_rows = t_end;
    if (!t_fin) t_fin = t_end;
    res->open_ms = psm_ticks_ms(t_rows - t_start);
    res->rows_ms = psm_ticks_ms(t_fin - t_rows);
    res->finish_ms = psm_ticks_ms(t_end - t_fin);
    res->decode_ms = psm_ticks_ms(rj.t_decode);
    res->merge_ms = psm_ticks_ms(rj.t_merge);
    res->pack_ms = psm_ticks_ms(rj.t_pack);
    res->read_ms = psm_ticks_ms(psm_g.read_ticks - rt0);
    res->write_ms = wr.ticks_ms;
    res->reads = psm_g.nreads - reads0;
    res->read_kib = (uint32_t)((psm_g.read_bytes - rbytes0) / 1024u);
    res->writes = wr.writes;
    res->write_kib = (uint32_t)(wr.bytes / 1024u);
    return st;
}

/* Merge the targets in order (SPEC 7.3). */
static int run_targets(Job *jb, uint32_t nt, uint32_t *merged, uint32_t *attempted)
{
    static const uint32_t wsizes[4] = {262144u, 131072u, 65536u, 65536u};
    int first = 0;
    for (uint32_t i = 0; i < nt; ++i) {
        if (psm_cancelled()) break;
        Grp *g = &jb->scan.groups[jb->targets[i]];
        TRes res;
        int st = 0, created = 0;
        (*attempted)++;
        for (uint32_t a = 0; a < 4u; ++a) {
            st = merge_group(jb, g, i + 1u, nt, wsizes[a], &res, &created);
            if (a || st == ST_NOMEM) {
                sb_s(&lg, "setup_attempt "); sb_u(&lg, a + 1u); sb_s(&lg, " target "); sb_u(&lg, i + 1u);
                sb_s(&lg, " status "); sb_u(&lg, (uint32_t)st); log_key("read_buffer_kib", wsizes[a] / 1024u);
                sb_c(&lg, '\n');
            }
            if (st != ST_NOMEM || created || psm_cancelled()) break;
        }
        log_target(&jb->scan, g, i + 1u, nt, &res);
        if (!st) (*merged)++;
        else if (!first) first = st;
        if (st == ST_CANCEL || st == ST_WRITE || st == ST_NOMEM || st == ST_NOCARD || psm_cancelled()) break;
    }
    (void)psm_cancelled();
    if (*merged == nt) return 0;
    if (psm_cancelled()) return ST_CANCEL;
    return first ? first : ST_CANCEL;
}

static void finish_job(int st, uint32_t merged, uint32_t attempted, uint32_t nt, uint32_t ms, int run)
{
    sb_s(&lg, "job status "); sb_u(&lg, (uint32_t)st); sb_s(&lg, " merged "); sb_u(&lg, merged);
    sb_c(&lg, '/'); sb_u(&lg, nt); sb_s(&lg, " ms "); sb_u(&lg, ms); sb_c(&lg, '\n');
    uint32_t groups = job->scan.ngroups;
    write_merge_log();
    write_read_log(st, merged, attempted, groups, ms);
    job_free();
    final_text(st, merged, attempted, ms, run);
}

static void log_head(const char *mode)
{
    sb_s(&lg, "psmerge cleanroom 1\nmode "); sb_s(&lg, mode); sb_s(&lg, "\nclock_hz 1000\n");
}

/* ---- entry points ---- */
int psm_core_supported(void) { return fxd_supported(); }

int psm_core_init(void)
{
    if (psm_g.names && psm_g.sizes) return 1;
    psm_g.names = (char (*)[FXD_NAME_MAX])psm_alloc(PSM_LIST_CAP * FXD_NAME_MAX);
    psm_g.sizes = (uint64_t *)psm_alloc(PSM_LIST_CAP * 8u);
    if (!psm_g.names || !psm_g.sizes) {
        psm_free(psm_g.names); psm_free(psm_g.sizes);
        psm_g.names = 0; psm_g.sizes = 0;
        return 0;
    }
    rd_reset();
    return 1;
}

int psm_core_run(uint32_t mode)
{
    job_reset();
    uint32_t t0 = psm_ms();
    if (!merged_probe()) { ui_text(NO_MERGED); return ST_WRITE; }
    ui_text("状态: 开始");
    if (mode > 1u) {
        write_read_log(ST_PARAM, 0, 0, 0, psm_ms() - t0);
        final_text(ST_PARAM, 0, 0, 0, 1);
        return ST_PARAM;
    }
    if (!job_alloc()) { rd_release(); final_text(ST_NOMEM, 0, 0, 0, 1); return ST_NOMEM; }
    Scan *sc = &job->scan;
    log_head(mode ? "all" : "newest");
    int st = psm_scan(sc);
    log_card(sc, st);
    uint32_t merged = 0, attempted = 0, nt = 0;
    if (!st) {
        log_groups(sc);
        for (uint32_t i = 0; i < sc->ngroups && !(mode == 0 && nt); ++i) {
            const Grp *g = &sc->groups[sc->order[i]];
            if (grp_mergeable(g) && !g->merged) job->targets[nt++] = sc->order[i];
        }
        if (!sc->ngroups) st = ST_CONFIG;
        else if (!nt) st = ST_NOTHING;
        else st = run_targets(job, nt, &merged, &attempted);
    }
    finish_job(st, merged, attempted, nt, psm_ms() - t0, 1);
    return st;
}

int psm_core_run_frames(const char *const *paths, uint32_t count)
{
    job_reset();
    uint32_t t0 = psm_ms();
    if (!merged_probe()) { ui_text(NO_MERGED); return ST_WRITE; }
    if (!count || count > PSM_MAX_N) { ui_text("所选照片不是一组像素位移"); return ST_GROUP; }
    if (!job_alloc()) { ui_text("状态: 内存不足"); return ST_NOMEM; }
    Scan *sc = &job->scan;
    ui_text("状态: 正在查找");
    psm_g.last_text = psm_ms();
    int st = psm_scan(sc);
    if (st) {
        write_read_log(st, 0, 0, sc->ngroups, psm_ms() - t0);
        job_free();
        final_text(st, 0, 0, 0, 0);
        return st;
    }
    int found = -1;
    for (uint32_t i = 0; i < sc->ngroups && found < 0; ++i) {
        const Grp *g = &sc->groups[i];
        if (!grp_mergeable(g) || g->n != count) continue;
        uint32_t k = 0;
        for (; k < g->n; ++k) {
            char p[PSM_PATH];
            frm_path(sc, &sc->frames[g->slot[k]], p);
            uint32_t j = 0;
            while (j < count && !(paths[j] && ieq(paths[j], p))) ++j;
            if (j == count) break;
        }
        if (k == g->n) found = (int)i;
    }
    if (found < 0) {
        job_free();
        rd_release();
        ui_text("所选照片不是一组未合成的像素位移");
        return ST_GROUP;
    }
    uint32_t t1 = psm_ms(), merged = 0, attempted = 0;
    log_head("all");
    log_card(sc, 0);
    log_groups(sc);
    job->targets[0] = (uint16_t)found;
    st = run_targets(job, 1, &merged, &attempted);
    finish_job(st, merged, attempted, 1, psm_ms() - t1, 0);
    return st;
}
