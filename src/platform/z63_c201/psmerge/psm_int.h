/* Internal declarations of the pixel-shift merge core (clean-room implementation). */
#ifndef PSM_INT_H
#define PSM_INT_H

#include <stddef.h>
#include <stdint.h>
#include "psm_host.h"
#include "fxdir.h"

/* The only library functions available on the Port. */
void *memcpy(void *dst, const void *src, size_t n);
void *memset(void *dst, int c, size_t n);
int memcmp(const void *a, const void *b, size_t n);

/* Job / group status codes (SPEC 1.3). */
enum {
    ST_OK = 0, ST_PARAM = 1, ST_GROUP = 2, ST_LATTICE = 3, ST_CROP = 4, ST_NOMEM = 5,
    ST_READ = 6, ST_CANCEL = 7, ST_MALFORMED = 8, ST_UNSUPPORTED = 9, ST_WRITE = 10,
    ST_EXISTS = 11, ST_CONFIG = 12, ST_COUNT = 13, ST_LIMIT = 15, ST_NOCARD = 16, ST_NOTHING = 18
};

#define PSM_LIST_CAP 1024u
#define PSM_MAX_FOLDERS 1000u
#define PSM_MAX_FRAMES 4096u
#define PSM_MAX_GROUPS 512u
#define PSM_MAX_MREC 1024u
#define PSM_MAX_N 32u
#define PSM_PATH 128u
#define PSM_IFDBUF (2u + 512u * 12u)
#define SENSOR_W 6064u
#define SENSOR_H 4040u
#define MAP_W 640u
#define MAP_H 424u
#define MAP_BYTES (MAP_W * MAP_H * 6u)
#define BATCH_BYTES (512u * 1024u)
#define BOUNCE_BYTES 65536u
#define HUFF_BITS 12u
#define NO_SLOT 0xFFFFu

/* ---- probed record of a frame (SPEC 2.2); no padding, compared with memcmp ---- */
typedef struct {
    uint32_t id, start;
    int32_t num[2];
    uint32_t den[2];
    uint32_t wb[8];
    uint16_t black[4];
    uint16_t crop[4];
    uint16_t sizes[7];
    uint16_t iso;
    uint8_t n, k;
    uint8_t serial[8];
    uint8_t time[20];
    uint8_t expo[8], fnum[8], focal[8];
    uint8_t pad[2];
} Rec;

typedef struct {                 /* a scanned frame */
    Rec r;
    uint32_t lsize;              /* listed size */
    uint16_t folder;
    uint8_t status;
    char name[13];
} Frm;

typedef struct {                 /* a group of frames (SPEC 2.4) */
    uint32_t start, id;
    uint8_t serial[8];
    uint8_t time[20];
    uint16_t slot[PSM_MAX_N];
    uint16_t present;
    uint8_t n, card, dup, status, merged, pad;
} Grp;

typedef struct { uint16_t folder; char stem[10]; } MRec;

typedef struct {
    char dcim[16];
    char folders[PSM_MAX_FOLDERS][13];
    uint32_t nfolders;
    Frm frames[PSM_MAX_FRAMES];
    uint32_t nframes;
    Grp groups[PSM_MAX_GROUPS];
    uint32_t ngroups;
    uint16_t order[PSM_MAX_GROUPS];      /* newest first */
    MRec mrec[PSM_MAX_MREC];
    uint32_t nmrec;
    uint8_t ifdbuf[3][PSM_IFDBUF];
    uint32_t c_folders, c_nef, c_ordinary, c_frames, c_other, c_refused;
    uint32_t refused_status;
    char refused_path[48];
    uint32_t scan_ms;
} Scan;

/* ---- one frame of the group being merged ---- */
typedef struct {
    char path[PSM_PATH];
    int fd;                       /* -1 when not open */
    int keep;                     /* held open for the whole group */
    uint64_t size;
    Rec rec;
    uint32_t raw_w, raw_h;
    uint8_t cfa[4];
    uint32_t strip_off, strip_bytes;
    uint16_t seed[4];
    int32_t Dx, Dy, dx, dy;
    /* decoder state */
    uint8_t *win;
    uint32_t wcap, wlen;
    uint64_t wstart;
    const uint8_t *p, *pend;
    uint64_t acc;
    int nb, err;
    uint32_t next_row;
    int32_t v[2][2];
} Frame;

typedef struct {
    uint32_t N, P, s, W, H, x0, y0, row_bytes, nplace;
    uint64_t strip_bytes;
} Geo;

/* ---- output layout (SPEC 6) ---- */
enum { K_INLINE, K_FILE, K_MEM, K_MAKERNOTE, K_MAP, K_NEFINFO };
enum { E_NONE, E_MN51, E_MN54, E_MNB7, E_NI08, E_NI0D };

typedef struct {
    uint16_t tag, type;
    uint32_t count;
    uint8_t inl[4];
    uint8_t kind, edit, pad[2];
    uint32_t src;                 /* absolute offset of the value in frame 1 */
    uint32_t size;                /* value bytes */
    const uint8_t *mem;
    uint32_t out;                 /* output position (layout pass) */
} Ent;

typedef struct { Ent *e; uint32_t n, cap; uint32_t out; } Ifd;

typedef struct { uint32_t src, len, sub, out, tag; int raw; } Blk;

#define LAY_STORE 900u
typedef struct {
    Ifd ifd0, exif, gps, mn, prev, sub[8], ni;
    uint32_t nsub, raw_sub;
    int has_gps;
    uint32_t prev_src, prev_len, thumb_src, thumb_len;
    Blk blk[8];
    uint32_t nblk;
    uint32_t s;
    uint32_t mnbase, nibase, prev_out, thumb_out, strip_out, map_out, total;
    uint8_t arena[256];
    uint32_t arena_used;
    Ent store[LAY_STORE];
    uint32_t store_used;
} Lay;

/* ---- writer with a batch buffer (SPEC 8.3) ---- */
typedef struct {
    int fd;
    uint8_t *buf;
    uint32_t cap, len;
    uint64_t start;
    uint32_t writes;
    uint64_t bytes;
    uint32_t ticks_ms;
    int err;
} Wr;

/* ---- process-wide state (small) ---- */
typedef struct {
    char (*names)[FXD_NAME_MAX];
    uint64_t *sizes;
    uint32_t press[2];
    int cancel;
    uint32_t last_text;
    uint8_t *bounce;
    int rmode;
    uint32_t rcompared, ragreed, rdiffer;
    uint32_t nreads;
    uint64_t read_bytes;
    uint64_t read_ticks;
} PsmG;
extern PsmG psm_g;

/* ---- util ---- */
uint32_t psm_ms(void);
uint64_t psm_ticks(void);
uint32_t psm_ticks_ms(uint64_t t);
void *psm_alloc(uint32_t bytes);
void psm_free(void *p);
int psm_cancelled(void);
void ui_text(const char *s);
void ui_step(const char *s);
uint16_t psm_crc16(const uint8_t *p, uint32_t n);
uint32_t slen(const char *s);
char lc(char c);
int ieqn(const char *a, const char *b, uint32_t n);
int ieq(const char *a, const char *b);
static inline uint32_t rd16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static inline uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static inline void wr16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static inline void wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

typedef struct { char *p; uint32_t len, cap; } Sb;   /* bounded text builder, always NUL-terminated */
void sb_init(Sb *b, char *mem, uint32_t cap);
void sb_s(Sb *b, const char *s);
void sb_n(Sb *b, const char *s, uint32_t n);
void sb_u(Sb *b, uint64_t v);
void sb_c(Sb *b, char c);

/* ---- io ---- */
enum { RM_TRIAL, RM_VERIFIED, RM_SMALL, RM_NOBUF };
void rd_reset(void);
void rd_release(void);
int rd_at(int fd, uint64_t off, void *dst, uint32_t n);
void rd_report(Sb *b);
void wr_init(Wr *w, int fd, uint8_t *buf, uint32_t cap);
uint8_t *wr_reserve(Wr *w, uint32_t n);
int wr_flush(Wr *w);
int wr_patch(Wr *w, uint64_t pos, const void *p, uint32_t n);
int file_nonempty(const char *path);

/* ---- scan ---- */
enum { PK_OTHER, PK_REFUSED, PK_ORDINARY, PK_FRAME };
int psm_probe(uint8_t (*bufs)[PSM_IFDBUF], int fd, uint64_t fsize, Rec *r, int *klass);
int psm_scan(Scan *sc);
void frm_path(const Scan *sc, const Frm *f, char *out);
int grp_mergeable(const Grp *g);

/* ---- raw decoder ---- */
int raw_setup(Frame *f, uint8_t (*bufs)[PSM_IFDBUF]);
void huff_build(int32_t *lut);
int raw_row(Frame *f, uint32_t row, uint16_t *out, const int32_t *lut);
int frame_read(Frame *f, uint64_t off, void *dst, uint32_t n);

/* ---- merge ---- */
int geo_build(Frame *fr, uint32_t N, Geo *g);
int geo_frame_order(const Frame *fr, const Geo *g);

typedef struct {
    Frame *fr;
    const Geo *g;
    Wr *wr;
    uint16_t *acc, *rowa, *rowb;
    const int32_t *lut;
    uint32_t *xe, *ye, *csum;
    uint16_t *mapbuf;
    uint32_t map_pos;
    uint32_t target, ntargets;
    char where[32];
    uint32_t rows_done;
    uint64_t t_decode, t_merge, t_pack;
} RowJob;
int rows_run(RowJob *rj);
void progress_text(const RowJob *rj);

/* ---- nefx layout ---- */
int lay_prepare(Lay *L, Frame *f1, const Geo *g);
int lay_emit(Lay *L, Wr *w, int fd);

#endif
