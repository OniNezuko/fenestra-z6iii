/* Folder listing for the Z6III C2.01 plugins, through the firmware's file-service enumerator
 * (command 0x17, find-first/find-next, the same one Card Cleanup uses). It is called only while its
 * code still matches the stock C2.01 words. GPL-3.0-or-later. */
#include "fxdir.h"

#define FW_ENUM 0x402e3cc4UL
static const uint32_t sig_enum[25] = {0xd10543ffU, 0xf90093fdU, 0xa91357feU, 0xa9144ff4U, 0xaa0203f3U, 0x2a0103f4U, 0xaa0003f5U, 0x52802302U, 0x910023e0U, 0x2a1f03e1U, 0x944d5f15U, 0x52800028U, 0x528002e9U, 0x910023e0U, 0xf9006bf5U, 0x390363f4U, 0xb9000be8U, 0xb90117e9U, 0xf90073f3U, 0x97fffdecU, 0xa9544ff4U, 0xa95357feU, 0xf94093fdU, 0x910543ffU, 0xd65f03c0U};
#define MASK_ALL   0x77u
#define INFO_SHORT 0x000u
#define INFO_LONG  0x00eu
#define INFO_ATTR  0x20eu
#define INFO_SIZE  0x218u

static struct { char (*names)[FXD_NAME_MAX]; uint64_t *sizes; uint32_t cap, n, want, zero_only; } g;

/* Runs on the firmware's file-service task while fxd_list waits: no other calls here. */
static uint32_t each(const uint8_t *info)
{
    uint32_t dir = info[INFO_ATTR] & 0x10u ? 1u : 0u;
    if (g.zero_only && info[INFO_ATTR]) return 0;
    if ((g.want == FXD_FILES && dir) || (g.want == FXD_FOLDERS && !dir) || g.n >= g.cap) return 0;
    char *out = g.names[g.n];
    uint32_t k = 0;
    for (;; ++k) {
        uint32_t c = info[INFO_LONG + 2 * k] | (uint32_t)info[INFO_LONG + 2 * k + 1] << 8;
        if (!c) break;
        if (c < 0x20 || c > 0x7e || k + 1 >= FXD_NAME_MAX) { k = 0; break; }
        out[k] = (char)c;
    }
    if (!k)
        for (; k < 13 && info[INFO_SHORT + k]; ++k) {
            uint8_t c = info[INFO_SHORT + k];
            if (c < 0x20 || c > 0x7e) { k = 0; break; }
            out[k] = (char)c;
        }
    out[k] = 0;
    if (!k || (out[0] == '.' && (!out[1] || (out[1] == '.' && !out[2])))) return 0;
    if (g.sizes) {
        uint64_t size = 0;
        for (uint32_t b = 0; b < 8; b++) size |= (uint64_t)info[INFO_SIZE + b] << (8 * b);
        g.sizes[g.n] = size;
    }
    g.n++;
    return 0;
}

int fxd_supported(void)
{
    const volatile uint32_t *p = (const volatile uint32_t *)FW_ENUM;
    for (uint32_t i = 0; i < 25u; ++i) if (p[i] != sig_enum[i]) return 0;
    return 1;
}

/* Mask 0x77 gives folders and files with an attribute bit set (archive: everything a PC or the camera's own
   shooting writes), but no file whose attribute byte is 0, which is what a module's own writes through the
   Port get (emulator, 2026-12-18: FENESTRA\MERGED listed 0 entries with masks 0x77/0x7f/0xff/0x37/0x3f and all
   4 with 0x00/0x20/0x08). A second pass with mask 0 adds the attribute-0 files only. */
int32_t fxd_list(const char *dir, uint32_t want, char (*names)[FXD_NAME_MAX], uint64_t *sizes, uint32_t cap)
{
    if (!fxd_supported()) return -1;
    uint32_t (*list)(const char *, uint32_t, uint32_t (*)(const uint8_t *)) =
        (uint32_t (*)(const char *, uint32_t, uint32_t (*)(const uint8_t *)))FW_ENUM;
    g.names = names; g.sizes = sizes; g.cap = cap; g.n = 0; g.want = want; g.zero_only = 0;
    (void)list(dir, MASK_ALL, each);
    if (want != FXD_FOLDERS) { g.zero_only = 1; (void)list(dir, 0u, each); g.zero_only = 0; }
    return (int32_t)g.n;
}
