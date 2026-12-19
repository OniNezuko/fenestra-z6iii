/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Tripod pixel-shift merge for the Nikon Z6III C2.01, built into the Fenestra C2.01 Port.
 * This is psmerge.wlm's main.c with only its module entry replaced (end of file): the Port's
 * psmerge_builtin.c provides the fxh_* host (psm_host.h) over the same card functions the module
 * used, runs the jobs on its own task and shows the status in Retouch > pixel shift merge.
 * Engine: z8pixelshift (NikonFirmwarePatch, GPL-3.0-or-later) ported to the Z6III (engine/, PSM_NO_RENAME),
 * the same code as the NLoader program PSMERGE.NLB; only the platform below changed.
 *
 * The engine sees one card, "A:\", and these paths:
 *   A:\                       -> a synthetic root holding only DCIM
 *   A:\DCIM[\<dir>[\<file>]]  -> A:\DCIM\...                       (read only)
 *   A:\DCIM\<dir>\<stem>_MERGED[_n].NEFX -> A:\FENESTRA\MERGED\<dir>_<stem>_MERGED[_n].NEFX
 *   A:\PSMERGE.LOG            -> A:\FENESTRA\PSMERGE.LOG
 *   B:\...                    -> no card
 * The Port lets a module write only below A:\FENESTRA, so outputs go to FENESTRA\MERGED (the folder must exist).
 * The engine writes an output under its final name; rename(tmp, final) marks it complete with <output>.OK. An
 * output counts as present only when it and its .OK are non-empty, so a run stopped half way blocks nothing.
 *
 * Menu (Retouch > pixel shift merge): "合成最新一组" and "合成全部未合成的组" start a job; pressing either
 * again while a job runs cancels it. The status row shows the progress and the result.
 * The engine uses double-precision FP (afrow.c): this file is built without -mgeneral-regs-only. The
 * firmware's exception entry saves Q0..Q31, FPCR and FPSR (0x4016901c), so the merge task keeps its FP state.
 */
#include <stdint.h>
#include "psm_host.h"
#include "fxdir.h"

/* the Port's runtime (src/memory.c) provides these */
extern void *memcpy(void *, const void *, unsigned long);
extern void *memset(void *, int, unsigned long);
extern int memcmp(const void *, const void *, unsigned long);

#define PSM_NO_RENAME 1
#include "engine/job.c"
#include "engine/io_pipe.c"
#include "engine/thumbnail.c"
#include "engine/group.c"
#include "engine/nefx.c"
#include "engine/nef.c"
#include "engine/psm.c"
#include "engine/af_window.c"
#include "engine/afrow.c"

#define OUT_DIR "MERGED"
#define PATH_MAX_ 120u
enum { P_NONE, P_ROOT, P_DCIM, P_OUTPUT, P_LOG, P_NOCARD };

static struct {
    uint32_t last_text, group_index, group_count, cancelled, seen0, seen1;
    char where[24];
} g;
static void *(*mem_get)(uint32_t, uint32_t);
static void (*mem_put)(void *);

static uint32_t slen(const char *s) { uint32_t n = 0; while (s[n]) ++n; return n; }
static void scopy(char *d, const char *s) { while ((*d++ = *s++)) {} }
static int send(const char *s, const char *suffix)
{
    uint32_t a = slen(s), b = slen(suffix);
    if (b > a) return 0;
    for (uint32_t i = 0; i < b; ++i) {
        char x = s[a - b + i], y = suffix[i];
        if (x >= 'a' && x <= 'z') x = (char)(x - 32);
        if (x != y) return 0;
    }
    return 1;
}
static int ieq_n(const char *a, const char *b, uint32_t n)
{
    for (uint32_t i = 0; i < n; ++i) {
        char x = a[i];
        if (x >= 'a' && x <= 'z') x = (char)(x - 32);
        if (x != b[i]) return 0;
    }
    return 1;
}
/* "<stem>_MERGED.NEFX" or "<stem>_MERGED_<n>.NEFX", stem nonempty */
static int is_output_name(const char *name)
{
    uint32_t n = slen(name);
    if (!send(name, ".NEFX")) return 0;
    uint32_t e = n - 5;
    while (e && name[e - 1] >= '0' && name[e - 1] <= '9') --e;
    if (e < n - 5) { if (!e || name[e - 1] != '_') return 0; --e; }
    return e >= 8 && ieq_n(name + e - 7, "_MERGED", 7);
}
static uint32_t ms(void)
{
    uint64_t t, f;
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(t));
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(f));
    return f ? (uint32_t)(t / (f / 1000u ? f / 1000u : 1u)) : 0u;
}

/* Maps an engine path to a card path; returns the P_* kind. Output and log paths are below A:\FENESTRA. */
static int map_path(const char *in, char *out)
{
    out[0] = 0;
    if ((in[0] != 'A' && in[0] != 'a') || in[1] != ':' || in[2] != '\\') return in[0] == 'B' ? P_NOCARD : P_NONE;
    const char *r = in + 3;
    if (!*r) return P_ROOT;
    if (slen(r) > 60) return P_NONE;
    if (send(r, "PSMERGE.LOG") && slen(r) == 11) { scopy(out, "PSMERGE.LOG"); return P_LOG; }
    if (!(r[0] == 'D' && r[1] == 'C' && r[2] == 'I' && r[3] == 'M' && (r[4] == 0 || r[4] == '\\'))) return P_NONE;
    const char *dir = r[4] ? r + 5 : 0, *file = 0;
    if (dir) for (const char *c = dir; *c; ++c) if (*c == '\\') { file = c + 1; break; }
    if (file && is_output_name(file)) {
        char *o = out;
        scopy(o, OUT_DIR "\\"); o += slen(o);
        for (const char *c = dir; *c != '\\'; ++c) *o++ = *c;
        *o++ = '_';
        scopy(o, file);
        return P_OUTPUT;
    }
    scopy(out, in);
    return P_DCIM;
}

static int64_t file_size(const char *path)
{
    int fd = fxh_open(path, HOST_READ);
    if (fd < 0) return -1;
    int64_t n = fxh_size(fd);
    fxh_close(fd);
    return n;
}
static int output_complete(const char *mapped)
{
    char ok[PATH_MAX_ + 8];
    scopy(ok, mapped); scopy(ok + slen(ok), ".OK");
    return file_size(mapped) > 0 && file_size(ok) > 0;
}
/* delete; where the card refuses, empty it (an empty output or marker counts as absent) */
static int drop_file(const char *path)
{
    if (file_size(path) < 0) return 0;
    if (fxh_remove(path) == 0) return 0;
    int fd = fxh_open(path, HOST_WRITE);
    if (fd < 0) return 1;
    fxh_close(fd);
    return 0;
}

static void show(const char *s) { fxh_row(2, s); }

static void *pl_alloc(void *c, uint32_t n) { (void)c; return mem_get(n, 0u); }
static void pl_free(void *c, void *p) { (void)c; if (p) mem_put(p); }
static int pl_open(void *c, const char *path, uint32_t *size)
{
    char m[PATH_MAX_ + 8]; (void)c;
    int kind = map_path(path, m);
    if (kind != P_DCIM && kind != P_OUTPUT && kind != P_LOG) return -1;
    int fd = fxh_open(m, HOST_READ);
    if (fd < 0) return -1;
    int64_t end = fxh_size(fd);
    if (end < 0 || end > 0xffffffffll) { fxh_close(fd); return -1; }
    *size = (uint32_t)end;
    return fd;
}
/* ---- reads ----
 * Real Z6III, 2026-12-11 (Z63 Extras, memory dump against the file): a read that covers whole 512-byte
 * sectors has them transferred straight into the caller's memory, and where the CPU still had those cache
 * lines it kept seeing (and later wrote back) the old contents. So: read whole, sector-aligned blocks into a
 * line-aligned buffer whose cache lines are dropped first, and copy out of it. That path is trusted only after
 * it has agreed with small-piece reads on RD_CHECK bytes; one difference and every read is done in small pieces. */
#define RD_BOUNCE 65536u
#define RD_CHECK  262144u
static uint8_t *g_rb_raw, *g_rb;
static int g_rd_mode;                 /* 0 on trial, 1 block reads verified, 2 small pieces only */
static uint32_t g_rd_checked, g_rd_diff;
static void cache_drop(void *p, uint32_t n)
{
    uintptr_t a = (uintptr_t)p & ~(uintptr_t)63, e = (uintptr_t)p + n;
    for (; a < e; a += 64) __asm__ volatile("dc civac, %0" : : "r"(a) : "memory");
    __asm__ volatile("dsb sy" : : : "memory");
}
static int rd_small(int fd, uint32_t off, uint8_t *b, uint32_t n)
{
    if (fxh_seek(fd, off) != (int64_t)off) return 1;
    while (n) {
        int got = fxh_read(fd, b, n < 256u ? n : 256u);
        if (got <= 0) return 1;
        b += got; n -= (uint32_t)got;
    }
    return 0;
}
static int rd_block(int fd, uint32_t off, uint8_t *b, uint32_t n, int dirty)
{
    while (n) {
        uint32_t s = off & ~511u, skip = off - s, want = skip + n;
        if (want > RD_BOUNCE) want = RD_BOUNCE;
        want = (want + 511u) & ~511u;
        if (dirty) memset(g_rb, 0x5a, want);
        cache_drop(g_rb, want);
        if (fxh_seek(fd, s) != (int64_t)s) return 1;
        int got = fxh_read(fd, g_rb, want);
        if (got <= 0) return 1;
        if ((uint32_t)got <= skip) {
            uint32_t k = 512u - skip < n ? 512u - skip : n;
            if (rd_small(fd, off, b, k)) return 1;
            b += k; off += k; n -= k;
            continue;
        }
        uint32_t take = (uint32_t)got - skip;
        if (take > n) take = n;
        memcpy(b, g_rb + skip, take);
        b += take; off += take; n -= take;
    }
    return 0;
}
static int pl_read(void *c, int fd, uint32_t off, void *buf, uint32_t n)
{
    uint8_t *b = buf; (void)c;
    if (g_rd_mode == 0 && !g_rb_raw) {
        g_rb_raw = mem_get(RD_BOUNCE + 64u, 0u);
        if (!g_rb_raw) g_rd_mode = 2;
        else g_rb = (uint8_t *)(((uintptr_t)g_rb_raw + 63u) & ~(uintptr_t)63u);
    }
    if (g_rd_mode == 2) return rd_small(fd, off, b, n);
    if (rd_block(fd, off, b, n, g_rd_mode == 0)) return 1;
    if (g_rd_mode == 0) {
        uint8_t t[256];
        uint32_t lim = n < RD_BOUNCE ? n : RD_BOUNCE;
        for (uint32_t i = 0; i < lim; i += 256u) {
            uint32_t k = lim - i < 256u ? lim - i : 256u;
            if (rd_small(fd, off + i, t, k)) return 1;
            if (memcmp(b + i, t, k)) { g_rd_mode = 2; g_rd_diff = i; return rd_small(fd, off, b, n); }
        }
        g_rd_checked += lim;
        if (g_rd_checked >= RD_CHECK) g_rd_mode = 1;
    }
    return 0;
}
static void rd_report(int st, const psm_summary *s, uint32_t took)
{
    char t[256], *o = t;
    o = fxh_put(o, "status "); o = fxh_num(o, (uint32_t)st);
    o = fxh_put(o, ", merged "); o = fxh_num(o, s->merged); o = fxh_put(o, "/"); o = fxh_num(o, s->attempted);
    o = fxh_put(o, ", groups "); o = fxh_num(o, s->groups);
    o = fxh_put(o, ", "); o = fxh_num(o, took); o = fxh_put(o, " ms\r\n");
    if (g_rd_mode == 2 && !g_rb_raw) o = fxh_put(o, "reads: small pieces (no block buffer)\r\n");
    else if (g_rd_mode == 2) { o = fxh_put(o, "reads: small pieces, block read differed at byte "); o = fxh_num(o, g_rd_diff);
        o = fxh_put(o, " after agreeing on "); o = fxh_num(o, g_rd_checked); o = fxh_put(o, "\r\n"); }
    else { o = fxh_put(o, g_rd_mode == 1 ? "reads: block path, verified on " : "reads: block path on trial, agreed on ");
        o = fxh_num(o, g_rd_checked); o = fxh_put(o, " bytes\r\n"); }
    (void)fxh_save("PSMREAD.LOG", t, (uint32_t)(o - t));
    if (g_rb_raw) { mem_put(g_rb_raw); g_rb_raw = 0; }
    g_rd_mode = 0; g_rd_checked = 0;
}
static int pl_create(void *c, const char *path)
{
    char m[PATH_MAX_ + 8]; (void)c;
    int kind = map_path(path, m);
    if (kind != P_OUTPUT && kind != P_LOG) return -1;
    int fd = fxh_open(m, HOST_WRITE);
    return fd < 0 ? -1 : fd;
}
static int pl_write(void *c, int fd, uint32_t off, const void *buf, uint32_t n)
{
    const uint8_t *b = buf; (void)c;
    if (fxh_seek(fd, off) != (int64_t)off) return 1;
    while (n) {
        int put = fxh_write(fd, b, n);
        if (put <= 0) return 1;
        b += put; n -= (uint32_t)put;
    }
    return 0;
}
static int pl_close(void *c, int fd) { (void)c; return fxh_close(fd) != 0; }
static int pl_exists(void *c, const char *path)
{
    char m[PATH_MAX_ + 8]; (void)c;
    int kind = map_path(path, m);
    if (kind == P_OUTPUT) return output_complete(m);
    if (kind == P_DCIM || kind == P_LOG) return file_size(m) > 0;
    return 0;
}
/* rename(temporary, final): the output under `final` is complete -> write its .OK marker */
static int pl_rename(void *c, const char *from, const char *to)
{
    char m[PATH_MAX_ + 8]; (void)c; (void)from;
    if (map_path(to, m) != P_OUTPUT) return 1;
    scopy(m + slen(m), ".OK");
    return fxh_save(m, "ok\n", 3) != 0;
}
static int pl_remove(void *c, const char *path)
{
    char m[PATH_MAX_ + 8]; (void)c;
    int kind = map_path(path, m);
    if (kind == P_LOG) return drop_file(m);
    if (kind != P_OUTPUT) return 1;
    int r = drop_file(m);
    scopy(m + slen(m), ".OK");
    return r | drop_file(m);
}
static int pl_cancelled(void *c)
{
    (void)c;
    if (fxh_stopping()) g.cancelled = 1;
    uint32_t p0 = fxh_presses(0), p1 = fxh_presses(1);
    if (p0 != g.seen0 || p1 != g.seen1) { g.seen0 = p0; g.seen1 = p1; g.cancelled = 1; }
    return (int)g.cancelled;
}

#define NAMES_CAP 1024u
static char (*g_names)[FXD_NAME_MAX];
static uint64_t *g_sizes;

static int is_nef_name(const char *name) { return send(name, ".NEF") && slen(name) <= 12; }
static char up(char x) { return x >= 'a' && x <= 'z' ? (char)(x - 32) : x; }

/* mask 16: the folders of `path`; otherwise its .NEF files with sizes, plus, for a DCIM folder,
   its completed outputs from FENESTRA\MERGED (named <dir>_<name> there). */
static int pl_list(void *c, const char *path, uint32_t mask, psm_list_fn fn, void *op)
{
    char m[PATH_MAX_ + 8], full[PATH_MAX_ + 8];
    (void)c;
    int kind = map_path(path, m);
    if (kind == P_ROOT) {
        if (mask & 16) {
            int32_t k = fxd_list("A:\\", FXD_FOLDERS, g_names, g_sizes, NAMES_CAP);
            for (int32_t i = 0; i < k; ++i)
                if (ieq_n(g_names[i], "DCIM", 4) && !g_names[i][4]) { fn(op, "DCIM", 0, 16); break; }
        }
        return 0;
    }
    if (kind != P_DCIM) return 1;
    int32_t n = fxd_list(m, (mask & 16) ? FXD_FOLDERS : FXD_FILES, g_names, g_sizes, NAMES_CAP);
    if (n < 0) { show("状态: 读取文件夹失败"); return 1; }
    if ((uint32_t)n >= NAMES_CAP) { show("状态: 文件夹中文件太多"); return 1; }
    if (mask & 16) {
        for (int32_t i = 0; i < n; ++i) if (fn(op, g_names[i], 0, 16)) break;
        return 0;
    }
    for (int32_t i = 0; i < n; ++i) {
        if (!is_nef_name(g_names[i]) || !g_sizes[i] || g_sizes[i] > 0xffffffffu) continue;
        if (fn(op, g_names[i], g_sizes[i], 32u)) return 0;
        if ((i & 15) == 15) fxh_sleep(0);
    }
    /* a DCIM folder: add its completed outputs, which live under FENESTRA\MERGED as <dir>_<name> */
    const char *dir = path + 8; /* after "A:\DCIM\" */
    uint32_t dl = slen(dir);
    if (path[7] != '\\' || !dl) return 0;
    n = fxd_list("A:\\FENESTRA\\" OUT_DIR, FXD_FILES, g_names, g_sizes, NAMES_CAP);
    for (int32_t i = 0; i < n && (uint32_t)i < NAMES_CAP; ++i) {
        const char *name = g_names[i];
        uint32_t k = 0;
        while (k < dl && up(name[k]) == up(dir[k])) ++k;
        if (k != dl || name[k] != '_' || !is_output_name(name + k + 1)) continue;
        if (slen(OUT_DIR) + 1 + slen(name) > PATH_MAX_) continue;
        scopy(full, OUT_DIR "\\"); scopy(full + slen(full), name);
        if (!output_complete(full)) continue;
        if (fn(op, name + k + 1, g_sizes[i], 32u)) return 0;
    }
    return 0;
}

static void pl_progress(void *c, uint32_t row, uint32_t rows)
{
    (void)c;
    uint32_t now = ms();
    if (row != rows && now - g.last_text < 500) { if ((row & 7) == 0) fxh_sleep(0); return; }
    g.last_text = now;
    char t[80], *o = t;
    o = fxh_put(o, "合成中 "); o = fxh_num(o, g.group_index); o = fxh_put(o, "/"); o = fxh_num(o, g.group_count);
    o = fxh_put(o, " "); o = fxh_put(o, g.where); o = fxh_put(o, " ");
    o = fxh_num(o, rows ? (uint64_t)row * 100u / rows : 0); o = fxh_put(o, "%");
    *o = 0;
    show(t);
}
static void pl_phase(void *c, uint32_t phase, uint32_t a1, uint32_t a2)
{
    (void)c; (void)a1; (void)a2;
    uint32_t now = ms();
    if (now - g.last_text < 500) { fxh_sleep(0); return; }
    g.last_text = now;
    show(phase == PSM_PHASE_SCAN ? "状态: 正在查找" :
         phase == PSM_PHASE_READ ? "状态: 正在读取" : "状态: 正在准备");
}
static uint64_t pl_ticks(void *c) { (void)c; return ms(); }
static uint64_t pl_tps(void *c) { (void)c; return 1000; }
static void pl_group(void *c, uint32_t index, uint32_t count, const char *where, const char *frame)
{
    (void)c;
    g.group_index = index; g.group_count = count;
    char *o = g.where; uint32_t n = 0;
    for (const char *s = where; *s && n < 12; ++s, ++n) *o++ = *s;
    *o++ = ' ';
    for (const char *s = frame; *s && n < 18; ++s, ++n) *o++ = *s;
    *o = 0;
    g.last_text = 0;
}

/* 1 when FENESTRA\MERGED takes a file */
static int out_dir_ready(void)
{
    static const char probe[] = OUT_DIR "\\PSMPROBE.TMP";
    if (fxh_save(probe, "", 0) != 0) return 0;
    (void)fxh_remove(probe);
    return 1;
}

static int run(uint32_t mode)
{
    if (!out_dir_ready()) { show("状态: 请先建 FENESTRA\\MERGED"); return PSM_WRITE_ERROR; }
    psm_platform p;
    memset(&p, 0, sizeof p);
    p.allocate = pl_alloc; p.release = pl_free; p.open = pl_open; p.read_at = pl_read; p.create = pl_create;
    p.write_at = pl_write; p.close = pl_close; p.exists = pl_exists; p.rename = pl_rename; p.remove = pl_remove;
    p.cancelled = pl_cancelled; p.list = pl_list; p.progress = pl_progress; p.phase = pl_phase;
    p.ticks = pl_ticks; p.ticks_per_second = pl_tps; p.group = pl_group;
    psm_summary s;
    memset(&s, 0, sizeof s);
    g.cancelled = 0; g.last_text = 0;
    show("状态: 开始");
    uint32_t t0 = ms();
    int st = psm_camera_job(&p, mode, &s);
    uint32_t took = ms() - t0;
    char t[96], *o = t;
    if (st == PSM_OK) { o = fxh_put(o, "完成: 合成 "); o = fxh_num(o, s.merged); o = fxh_put(o, "/"); o = fxh_num(o, s.attempted);
        o = fxh_put(o, " 组, "); o = fxh_num(o, took / 1000u); o = fxh_put(o, " 秒"); }
    else if (st == PSM_NO_NEW) o = fxh_put(o, "没有新的像素位移组");
    else if (st == PSM_CANCELLED) o = fxh_put(o, "已取消");
    else { o = fxh_put(o, "出错 "); o = fxh_num(o, (uint32_t)st); o = fxh_put(o, ", 见 PSMERGE.LOG"); }
    *o = 0;
    rd_report(st, &s, took);
    show(t);
    return st;
}

/* ---- Port entry (replaces the module's body() and fenestra_native_entry) ---- */
int psm_core_supported(void) { return fxd_supported(); }
int psm_core_init(void)
{
    mem_get = psm_host_alloc;
    mem_put = psm_host_release;
    if (!g_names) g_names = mem_get(NAMES_CAP * FXD_NAME_MAX, 0u);
    if (!g_sizes) g_sizes = mem_get(NAMES_CAP * 8u, 0u);
    return g_names && g_sizes;
}
static void job_platform(psm_platform *p)
{
    memset(p, 0, sizeof *p);
    p->allocate = pl_alloc; p->release = pl_free; p->open = pl_open; p->read_at = pl_read; p->create = pl_create;
    p->write_at = pl_write; p->close = pl_close; p->exists = pl_exists; p->rename = pl_rename; p->remove = pl_remove;
    p->cancelled = pl_cancelled; p->list = pl_list; p->progress = pl_progress; p->phase = pl_phase;
    p->ticks = pl_ticks; p->ticks_per_second = pl_tps; p->group = pl_group;
}
int psm_core_run(uint32_t mode)
{
    g.seen0 = fxh_presses(0); g.seen1 = fxh_presses(1);
    return run(mode);
}
static int frame_path_eq(const char *a, const char *b)
{
    for (; *a && *b; ++a, ++b) if (up(*a) != up(*b)) return 0;
    return !*a && !*b;
}
int psm_core_run_frames(const char *const *paths, uint32_t count)
{
    g.seen0 = fxh_presses(0); g.seen1 = fxh_presses(1);
    if (!out_dir_ready()) { show("状态: 请先建 FENESTRA\\MERGED"); return PSM_WRITE_ERROR; }
    if (!count || count > 32u) { show("所选照片不是一组像素位移"); return PSM_BAD_GROUP; }
    psm_platform p;
    job_platform(&p);
    void *scan_raw = mem_get((uint32_t)sizeof(psm_scan) + 64u, 0u);
    if (!scan_raw) { show("状态: 内存不足"); return PSM_NO_MEMORY; }
    psm_scan *scan = (psm_scan *)(((uintptr_t)scan_raw + 63u) & ~(uintptr_t)63u);
    memset(scan, 0, sizeof *scan);
    g.cancelled = 0; g.last_text = 0;
    show("状态: 正在查找");
    int st = psm_scan_cards(&p, scan);
    uint16_t target = PSM_NO_FRAME;
    char path[128];
    for (uint32_t k = 0; st == PSM_OK && k < scan->ngroups && target == PSM_NO_FRAME; ++k) {
        const psm_group *grp = &scan->groups[k];
        if (grp->count != count || !psm_group_mergeable(grp)) continue;
        uint32_t found = 0;
        for (uint32_t f = 0; f < grp->count; ++f) {
            if (psm_frame_path(scan, grp, f, path) != PSM_OK) break;
            uint32_t i = 0;
            while (i < count && !frame_path_eq(paths[i], path)) ++i;
            if (i == count) break;
            ++found;
        }
        if (found == count) target = (uint16_t)k;
    }
    psm_summary s;
    memset(&s, 0, sizeof s);
    uint32_t t0 = ms(), took = 0;
    if (st == PSM_OK && target == PSM_NO_FRAME) {
        show("所选照片不是一组未合成的像素位移");
        mem_put(scan_raw);
        return PSM_BAD_GROUP;
    }
    if (st == PSM_OK) st = ps8_selected_job(&p, scan, &target, 1u, &s);
    took = ms() - t0;
    mem_put(scan_raw);
    char t[96], *o = t;
    if (st == PSM_OK) { o = fxh_put(o, "完成: 合成 "); o = fxh_num(o, s.merged); o = fxh_put(o, "/"); o = fxh_num(o, s.attempted);
        o = fxh_put(o, " 组, "); o = fxh_num(o, took / 1000u); o = fxh_put(o, " 秒"); }
    else if (st == PSM_CANCELLED) o = fxh_put(o, "已取消");
    else { o = fxh_put(o, "出错 "); o = fxh_num(o, (uint32_t)st); o = fxh_put(o, ", 见 PSMERGE.LOG"); }
    *o = 0;
    rd_report(st, &s, took);
    show(t);
    return st;
}
