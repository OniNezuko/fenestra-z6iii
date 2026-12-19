/* File access: sector-aligned block reads through a bounce buffer with a trial check (SPEC 8.3),
 * and a batched, 16-byte aligned writer. */
#include "psm_int.h"

#define VERIFY_BYTES 262144u

static void cache_clean_invalidate(void *p, uint32_t n)
{
#if defined(__aarch64__)
    uintptr_t a = (uintptr_t)p & ~(uintptr_t)63u, e = (uintptr_t)p + n;
    for (; a < e; a += 64u) __asm__ volatile("dc civac, %0" : : "r"(a) : "memory");
    __asm__ volatile("dsb sy" : : : "memory");
#else
    (void)p; (void)n;
#endif
}

void rd_reset(void)
{
    psm_g.rmode = RM_TRIAL;
    psm_g.rcompared = psm_g.ragreed = psm_g.rdiffer = 0;
    psm_g.nreads = 0;
    psm_g.read_bytes = 0;
    psm_g.read_ticks = 0;
}

void rd_release(void)
{
    psm_free(psm_g.bounce);
    psm_g.bounce = 0;
    psm_g.rmode = RM_TRIAL;
}

static int small_read(int fd, uint64_t off, uint8_t *d, uint32_t n)
{
    if (fxh_seek(fd, (int64_t)off) != (int64_t)off) return ST_READ;
    while (n) {
        uint32_t k = n < 256u ? n : 256u;
        int r = fxh_read(fd, d, k);
        if (r <= 0 || (uint32_t)r > k) return ST_READ;
        d += r;
        n -= (uint32_t)r;
    }
    return 0;
}

static int block_read(int fd, uint64_t off, uint8_t *d, uint32_t n)
{
    uint8_t *b = psm_g.bounce;
    while (n) {
        uint64_t sec = off & ~(uint64_t)511u;
        uint32_t head = (uint32_t)(off - sec);
        uint64_t want = ((uint64_t)head + n + 511u) & ~(uint64_t)511u;
        uint32_t len = want > BOUNCE_BYTES ? BOUNCE_BYTES : (uint32_t)want;
        if (psm_g.rmode == RM_TRIAL) memset(b, 0x5A, len);
        cache_clean_invalidate(b, len);
        if (fxh_seek(fd, (int64_t)sec) != (int64_t)sec) return ST_READ;
        int r = fxh_read(fd, b, len);
        if (r < 0 || (uint32_t)r > len) return ST_READ;
        uint32_t got;
        if ((uint32_t)r <= head) {
            got = 512u - head;
            if (got > n) got = n;
            int st = small_read(fd, off, d, got);
            if (st) return st;
        } else {
            got = (uint32_t)r - head;
            if (got > n) got = n;
            memcpy(d, b + head, got);
        }
        d += got;
        off += got;
        n -= got;
    }
    return 0;
}

int rd_at(int fd, uint64_t off, void *dst, uint32_t n)
{
    uint64_t t0 = psm_ticks();
    int st = 0;
    uint8_t *d = (uint8_t *)dst;
    psm_g.nreads++;
    psm_g.read_bytes += n;
    if (!n) return 0;
    if (!psm_g.bounce && (psm_g.rmode == RM_TRIAL || psm_g.rmode == RM_VERIFIED)) {
        psm_g.bounce = (uint8_t *)psm_alloc(BOUNCE_BYTES);
        if (!psm_g.bounce) psm_g.rmode = RM_NOBUF;
    }
    if (psm_g.rmode == RM_SMALL || psm_g.rmode == RM_NOBUF) {
        st = small_read(fd, off, d, n);
    } else {
        st = block_read(fd, off, d, n);
        if (!st && psm_g.rmode == RM_TRIAL) {
            uint32_t m = n < BOUNCE_BYTES ? n : BOUNCE_BYTES;
            uint8_t piece[256];
            if (fxh_seek(fd, (int64_t)off) != (int64_t)off) st = ST_READ;
            for (uint32_t i = 0; !st && i < m; i += 256u) {
                uint32_t k = m - i < 256u ? m - i : 256u, got = 0;
                while (got < k) {
                    int r = fxh_read(fd, piece + got, k - got);
                    if (r <= 0 || (uint32_t)r > k - got) { st = ST_READ; break; }
                    got += (uint32_t)r;
                }
                if (st) break;
                if (memcmp(piece, d + i, k)) {
                    psm_g.rmode = RM_SMALL;
                    psm_g.rdiffer = i;
                    psm_g.ragreed = psm_g.rcompared;
                    st = small_read(fd, off, d, n);
                    break;
                }
                psm_g.rcompared += k;
            }
            if (!st && psm_g.rmode == RM_TRIAL && psm_g.rcompared >= VERIFY_BYTES) psm_g.rmode = RM_VERIFIED;
        }
    }
    psm_g.read_ticks += psm_ticks() - t0;
    return st;
}

void rd_report(Sb *b)
{
    switch (psm_g.rmode) {
    case RM_VERIFIED:
        sb_s(b, "reads: block path, verified on "); sb_u(b, psm_g.rcompared); sb_s(b, " bytes"); break;
    case RM_TRIAL:
        sb_s(b, "reads: block path on trial, agreed on "); sb_u(b, psm_g.rcompared); sb_s(b, " bytes"); break;
    case RM_SMALL:
        sb_s(b, "reads: small pieces, block read differed at byte "); sb_u(b, psm_g.rdiffer);
        sb_s(b, " after agreeing on "); sb_u(b, psm_g.ragreed); break;
    default:
        sb_s(b, "reads: small pieces (no block buffer)"); break;
    }
}

int file_nonempty(const char *path)
{
    int fd = fxh_open(path, HOST_READ);
    if (fd < 0) return 0;
    int64_t s = fxh_size(fd);
    (void)fxh_close(fd);
    return s > 0;
}

/* ---- writer ---- */
void wr_init(Wr *w, int fd, uint8_t *buf, uint32_t cap)
{
    memset(w, 0, sizeof *w);
    w->fd = fd; w->buf = buf; w->cap = cap;
}

static int wr_raw(Wr *w, uint64_t pos, const uint8_t *p, uint32_t n)
{
    uint64_t t0 = psm_ticks();
    if (!n) return 0;
    if (fxh_seek(w->fd, (int64_t)pos) != (int64_t)pos) return ST_WRITE;
    w->writes++;
    w->bytes += n;
    while (n) {
        int r = fxh_write(w->fd, p, n);
        if (r <= 0 || (uint32_t)r > n) return ST_WRITE;
        p += r;
        n -= (uint32_t)r;
    }
    w->ticks_ms += psm_ticks_ms(psm_ticks() - t0);
    return 0;
}

uint8_t *wr_reserve(Wr *w, uint32_t n)
{
    if (w->err) return 0;
    if (w->len + n > w->cap) {
        uint32_t k = w->len & ~15u;              /* keep every write 16-byte aligned */
        if (k) {
            if (wr_raw(w, w->start, w->buf, k)) { w->err = ST_WRITE; return 0; }
            for (uint32_t i = 0; i < w->len - k; ++i) w->buf[i] = w->buf[k + i];
            w->start += k;
            w->len -= k;
        }
        if (w->len + n > w->cap) { w->err = ST_PARAM; return 0; }
    }
    uint8_t *p = w->buf + w->len;
    w->len += n;
    return p;
}

int wr_flush(Wr *w)
{
    if (w->err) return w->err;
    if (w->len && wr_raw(w, w->start, w->buf, w->len)) return w->err = ST_WRITE;
    w->start += w->len;
    w->len = 0;
    return 0;
}

int wr_patch(Wr *w, uint64_t pos, const void *p, uint32_t n)
{
    int st = wr_flush(w);
    if (st) return st;
    if (wr_raw(w, pos, (const uint8_t *)p, n)) return w->err = ST_WRITE;
    return 0;
}
