/* Card Cleanup for the Nikon Z6III, firmware C2.01 (Fenestra native module). GPL-3.0-or-later.
 *
 * Deletes every file and folder on one card (A: CFexpress, B: SD), except these entries at its root:
 *   FENESTRA, NLOADER        plugin folders (Fenestra; the older NLoader), with everything in them
 *   SAPPLED*.BIN             the ZFlashKit core that starts SAPP mode
 *   *.ZPLUGIN                plugin packages for ZFlashKit
 *   NIKON, NIKON001.DSC      what the camera itself puts on a card it formats
 * and keeps the DCIM folder itself (its content goes). Plugins may sit on either card, so the same list
 * is kept on both.
 * Left alone as well, and counted on the result page: read-only entries (the camera's "protect"), which
 * the firmware refuses to remove (0x80005000), and names that are not plain ASCII, which its 8-bit
 * path cannot address (not found, 0x80000010). Entries with no attribute bit at all are not listed
 * by the enumerator with this mask (seen in QEMU); the camera and Windows always set the archive bit.
 *
 * Files are removed through the firmware function the Fenestra Port binds as "camera.card.remove"; this
 * program never hands it a path inside a kept entry (deletable()). Listing and removing folders use two of
 * the firmware's file-service wrappers directly:
 *   enum(dir, attribute mask, each)   command 0x17: find-first/find-next, `each` on the service task
 *   remove(path)                      command 0x0e (only checked; the Port's wrapper is used)
 *   rmdir(path)                       command 0x13
 * They are called only after their code in memory matches fw_sig.h word for word.
 */
#include <stdint.h>
#include "fw_sig.h"

#define MASK_ALL   0x77u                 /* every attribute but volume label; 0x40 = entries with none */
#define ATTR_DIR   0x10u
#define INFO_SHORT 0x000u                /* 8-bit short name */
#define INFO_LONG  0x00eu                /* UTF-16LE long name */
#define INFO_ATTR  0x20eu
#define INFO_SIZE  0x218u
#define NAME_MAX   48u
#define BATCH      48u
#define FAILS      24u
#define DEPTH_MAX  6u
#define PATH_MAX   200u

typedef uint32_t (*each_fn)(const uint8_t *info);
static uint32_t fw_enum(const char *dir, each_fn each) { return ((uint32_t (*)(const char *, uint32_t, each_fn))FW_ENUM)(dir, MASK_ALL, each); }
static int32_t fw_rmdir(const char *path) { return ((int32_t (*)(const char *))FW_RMDIR)(path); }

struct ent { char name[NAME_MAX]; uint8_t dir; };
static struct {
    int deleting;                         /* 0 = counting only */
    uint32_t depth;
    struct ent e[BATCH]; uint32_t n;      /* this pass: counting = the folders, deleting = what to remove */
    char fail[DEPTH_MAX + 1][FAILS][NAME_MAX]; uint32_t nfail[DEPTH_MAX + 1];
    uint32_t more;                        /* counting: extra listings of folders with over BATCH subfolders */
    uint32_t skip, again, over;           /* counting: folders already walked in this one; 1 = a later
                                             listing (count nothing, only collect); 1 = e[] filled up */
    uint32_t files, dirs, kept, unnamed, too_deep;
    uint64_t bytes;
    uint32_t del_files, del_dirs, failed; int32_t fcode[8]; char fname[8][NAME_MAX];   /* the first failures, for the log */
    char path[PATH_MAX + NAME_MAX + 4]; uint32_t plen;
    uint32_t root_rc;                     /* what listing the root returned (for the log) */
} g;
static struct ent sub[DEPTH_MAX + 1][BATCH];   /* counting: the folders of each level */

/* ---- small helpers ---- */
static char *put(char *o, const char *s) { while (*s) *o++ = *s++; return o; }
static char *num(char *o, uint64_t u)
{
    char t[24]; int k = 0;
    do { t[k++] = (char)('0' + u % 10); u /= 10; } while (u);
    while (k) *o++ = t[--k];
    return o;
}
static char up(char c) { return c >= 'a' && c <= 'z' ? (char)(c - 32) : c; }
static int same_name(const char *a, const char *b)
{
    for (;; ++a, ++b) { if (up(*a) != up(*b)) return 0; if (!*a) return 1; }
}
/* ---- names ---- */
/* The entry's name as usable in a path: the long name when it is plain ASCII and fits, else the
 * short name. 0 when neither gives a usable name. */
static int entry_name(const uint8_t *info, char *out)
{
    uint32_t n = 0;
    for (;; n++) {
        uint32_t c = info[INFO_LONG + 2 * n] | (uint32_t)info[INFO_LONG + 2 * n + 1] << 8;
        if (!c) break;
        if (c < 0x20 || c > 0x7e || c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' || n + 1 >= NAME_MAX) { n = 0; break; }
        out[n] = (char)c;
    }
    if (!n)
        for (; n < 13; n++) {
            uint8_t c = info[INFO_SHORT + n];
            if (!c) break;
            if (c < 0x20 || c > 0x7e || c == '\\' || c == '/' || c == ':' || c == '*' || c == '?') { n = 0; break; }
            out[n] = (char)c;
        }
    out[n] = 0;
    return n != 0;
}
static int ends_with(const char *s, const char *tail)
{
    uint32_t n = 0, t = 0; while (s[n]) n++; while (tail[t]) t++;
    return n >= t && same_name(s + n - t, tail);
}
static int starts_with(const char *s, const char *head)
{
    for (; *head; ++s, ++head) if (up(*s) != up(*head)) return 0;
    return 1;
}
/* A root name that stays (either name of an entry may be the one that matches). */
static int kept_name(const char *s)
{
    return same_name(s, "FENESTRA") || same_name(s, "NLOADER") || same_name(s, "NIKON") || same_name(s, "NIKON001.DSC")
        || (starts_with(s, "SAPPLED") && ends_with(s, ".BIN")) || ends_with(s, ".ZPLUGIN");
}
/* A root entry that stays: its short name or its whole long name is on the list. */
static int kept_entry(const uint8_t *info)
{
    char s[16]; uint32_t n = 0;
    for (; n < 13 && info[INFO_SHORT + n]; n++) s[n] = (char)info[INFO_SHORT + n];
    s[n] = 0;
    if (kept_name(s)) return 1;
    char l[NAME_MAX];
    for (n = 0; n + 1 < NAME_MAX; n++) {
        uint32_t c = info[INFO_LONG + 2 * n] | (uint32_t)info[INFO_LONG + 2 * n + 1] << 8;
        if (!c) break;
        l[n] = c < 0x80 ? (char)c : '?';
    }
    l[n] = 0;
    return n + 1 < NAME_MAX && kept_name(l);
}

/* Runs on the firmware's file-service task while this program waits in fw_enum: no API calls here. */
static uint32_t each(const uint8_t *info)
{
    char name[NAME_MAX];
    int named = entry_name(info, name);
    if (named && name[0] == '.' && (!name[1] || (name[1] == '.' && !name[2]))) return 0;
    uint32_t dir = !!(info[INFO_ATTR] & ATTR_DIR);
    if (g.depth == 0 && kept_entry(info)) { if (!g.deleting && !g.again) g.kept++; return 0; }
    if (!named) { if (!g.deleting && !g.again) g.unnamed++; return 0; }
    if (!g.deleting && g.again) {                          /* a later listing of a big folder: the folders */
        if (!dir) return 0;                                /* after the ones already walked, nothing counted */
        if (g.skip) { g.skip--; return 0; }
    } else if (!g.deleting) {
        if (!dir) {
            uint64_t size = 0;
            for (uint32_t b = 0; b < 8; b++) size |= (uint64_t)info[INFO_SIZE + b] << (8 * b);
            g.files++; g.bytes += size;
            return 0;
        }
        if (!(g.depth == 0 && same_name(name, "DCIM"))) g.dirs++;      /* DCIM is emptied, not removed */
    } else {
        for (uint32_t i = 0; i < g.nfail[g.depth]; i++)
            if (same_name(g.fail[g.depth][i], name)) return 0;
    }
    if (g.n >= BATCH) { g.over = 1; return g.deleting ? 1u : 0u; }
    for (uint32_t i = 0; i < NAME_MAX; i++) g.e[g.n].name[i] = name[i];
    g.e[g.n].dir = (uint8_t)dir;
    g.n++;
    return g.deleting && g.n >= BATCH;
}

/* ---- the path being worked on ---- */
static int push(const char *name)
{
    uint32_t n = 0; while (name[n]) n++;
    if (g.plen + 1 + n > PATH_MAX) return 0;
    uint32_t at = g.plen;
    if (g.path[at - 1] != '\\') g.path[at++] = '\\';
    for (uint32_t i = 0; i <= n; i++) g.path[at + i] = name[i];
    g.plen = at + n;
    return 1;
}
static void pop(uint32_t len) { g.plen = len; g.path[len] = 0; }

/* Nothing in or under a kept root entry and nothing as short as the root is ever handed to remove or
   rmdir: the path's first part is checked against the kept list again here. */
static int deletable(void)
{
    const char *p = g.path;
    if (g.plen < 4 || p[1] != ':' || p[2] != '\\') return 0;
    char first[NAME_MAX]; uint32_t i = 0;
    for (; p[3 + i] && p[3 + i] != '\\'; i++) { if (i + 1 >= NAME_MAX) return 0; first[i] = p[3 + i]; }
    first[i] = 0;
    return i && !kept_name(first);
}
static void failed(const char *name, int32_t code)
{
    if (g.failed < 8) { g.fcode[g.failed] = code; for (uint32_t i = 0; i < NAME_MAX; i++) g.fname[g.failed][i] = name[i]; }
    g.failed++;
    uint32_t d = g.depth;
    if (g.nfail[d] < FAILS) { for (uint32_t i = 0; i < NAME_MAX; i++) g.fail[d][g.nfail[d]][i] = name[i]; g.nfail[d]++; }
}

/* Counts this folder and everything under it. A folder with more than BATCH subfolders (DCIM after many
   shots) is listed again for the next BATCH; files are counted on the first listing only. The firmware lists
   in the same order each time while nothing changes. */
static void count_dir(void)
{
    struct ent *mine = sub[g.depth];
    for (uint32_t done = 0;; ) {
        g.n = 0; g.skip = done; g.again = done != 0; g.over = 0;
        uint32_t rc = fw_enum(g.path, each);
        if (!g.depth && !done) g.root_rc = rc;
        uint32_t n = g.n, over = g.over;
        g.again = 0;
        if (g.depth >= DEPTH_MAX) { g.too_deep += n; return; }
        for (uint32_t i = 0; i < n; i++)
            for (uint32_t k = 0; k < sizeof mine[i]; k++) ((char *)&mine[i])[k] = ((const char *)&g.e[i])[k];
        for (uint32_t i = 0; i < n; i++) {
            uint32_t len = g.plen;
            if (!push(mine[i].name)) { g.too_deep++; continue; }
            g.depth++; count_dir(); g.depth--;
            pop(len);
        }
        if (!over || !n) return;
        done += n; g.more++;
    }
}

struct cleanup_io { int (*remove)(const char *path); void (*sleep_ms)(uint32_t ms); };
static void delete_dir(const struct cleanup_io *a)
{
    g.nfail[g.depth] = 0;
    for (uint32_t pass = 0; pass < 4096; pass++) {
        g.n = 0;
        (void)fw_enum(g.path, each);
        if (!g.n) return;
        uint32_t n = g.n, len = g.plen, did = 0, folder = BATCH;
        for (uint32_t i = 0; i < n; i++) {                    /* the files of this pass */
            if (g.e[i].dir) { if (folder == BATCH) folder = i; continue; }
            int32_t r = -1;
            if (push(g.e[i].name) && deletable()) r = a->remove(g.path);
            pop(len);
            if (r) failed(g.e[i].name, r); else { g.del_files++; did++; }
        }
        if (folder != BATCH) {                                /* then one folder; the pass after sees the rest */
            char name[NAME_MAX];
            for (uint32_t i = 0; i < NAME_MAX; i++) name[i] = g.e[folder].name[i];
            int32_t r = -1;
            if (g.depth < DEPTH_MAX && push(name)) {
                g.depth++; delete_dir(a); g.depth--;
                if (g.depth == 0 && same_name(name, "DCIM")) r = 1;          /* emptied, and left in place */
                else if (deletable()) r = fw_rmdir(g.path);
            }
            pop(len);
            if (r == 1) { if (g.nfail[0] < FAILS) { for (uint32_t i = 0; i < NAME_MAX; i++) g.fail[0][g.nfail[0]][i] = name[i]; g.nfail[0]++; } did++; }
            else if (r) failed(name, r); else { g.del_dirs++; did++; }
        }
        if (!did && g.nfail[g.depth] >= FAILS) return;         /* nothing more can be told apart */
        a->sleep_ms(0);
    }
}

static int same_words(uint64_t at, const uint32_t *sig, uint32_t n)
{
    const volatile uint32_t *p = (const volatile uint32_t *)at;
    for (uint32_t i = 0; i < n; i++) if (p[i] != sig[i]) return 0;
    return 1;
}

/* The three firmware wrappers still hold their stock code. */
int cleanup_supported(void)
{
    return same_words(FW_ENUM, sig_enum, 25) && same_words(FW_REMOVE, sig_remove, 19) && same_words(FW_RMDIR, sig_rmdir, 19);
}

static void start(char drive)
{
    for (uint32_t i = 0; i < sizeof g; i++) ((volatile uint8_t *)&g)[i] = 0;
    g.path[0] = drive; g.path[1] = ':'; g.path[2] = '\\'; g.path[3] = 0; g.plen = 3;
}

#define ENUM_END 0x80000030u              /* the listing ran to its end (QEMU 2026-12-19: a card with 25 entries) */

/* Count what a delete of card `drive` would remove. Writes one log line into `log`; returns its end.
   *present: the card's root could be listed: the listing ended normally (0 or ENUM_END) or gave entries.
   QEMU 2026-12-19, no SD card in slot 2: B: gave 0x80001003 and no entries. */
char *cleanup_scan(char drive, char *log, uint32_t *files, uint32_t *dirs, uint64_t *bytes, uint32_t *present)
{
    start(drive);
    count_dir();
    char *o = log;
    *o++ = drive; o = put(o, ": scan rc 0x");
    for (int s = 28; s >= 0; s -= 4) *o++ = "0123456789abcdef"[(g.root_rc >> s) & 15];
    o = put(o, " files "); o = num(o, g.files); o = put(o, " folders "); o = num(o, g.dirs); o = put(o, " bytes "); o = num(o, g.bytes);
    o = put(o, " kept "); o = num(o, g.kept); o = put(o, " unnamed "); o = num(o, g.unnamed); o = put(o, " too_deep "); o = num(o, g.too_deep); o = put(o, " more "); o = num(o, g.more); o = put(o, "\r\n");
    *o = 0;
    *files = g.files; *dirs = g.dirs; *bytes = g.bytes;
    *present = g.root_rc == 0 || g.root_rc == ENUM_END || g.files || g.dirs || g.kept || g.unnamed;
    return o;
}

/* Delete everything but the kept entries. Writes the result lines into `log`; returns its end. */
char *cleanup_delete(char drive, int (*remove)(const char *), void (*sleep_ms)(uint32_t),
                     char *log, uint32_t *files, uint32_t *dirs, uint32_t *failures)
{
    struct cleanup_io io = {remove, sleep_ms};
    start(drive);
    g.deleting = 1;
    delete_dir(&io);
    char *o = log;
    *o++ = drive; o = put(o, ": deleted: files "); o = num(o, g.del_files); o = put(o, " folders "); o = num(o, g.del_dirs); o = put(o, " failed "); o = num(o, g.failed);
    o = put(o, "\r\n");
    for (uint32_t f = 0; f < g.failed && f < 8; f++) {
        o = put(o, "not deleted: "); o = put(o, g.fname[f]); o = put(o, " code 0x");
        for (int s = 28; s >= 0; s -= 4) *o++ = "0123456789abcdef"[((uint32_t)g.fcode[f] >> s) & 15];
        o = put(o, "\r\n");
    }
    *o = 0;
    *files = g.del_files; *dirs = g.del_dirs; *failures = g.failed;
    return o;
}
