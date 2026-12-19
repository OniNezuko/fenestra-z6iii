"""Generate tcave_blob.h (from out/tcave.elf + out/tcave.bin) and fw_theme.h (from the C2.01 EG image).
usage: gen.py out/tcave.elf out/tcave.bin EG_IMAGE theme/ out/tpal.elf out/tpal.bin out/tbg.elf out/tbg.bin
SPDX-License-Identifier: MPL-2.0"""
import sys, struct, zlib
elf = open(sys.argv[1], 'rb').read(); blob = open(sys.argv[2], 'rb').read(); img = open(sys.argv[3], 'rb').read(); out = sys.argv[4]
def symbols(elf):
    shoff, = struct.unpack_from('<Q', elf, 0x28); shentsize, shnum, shstrndx = struct.unpack_from('<HHH', elf, 0x3A)
    secs = [struct.unpack_from('<IIQQQQIIQQ', elf, shoff + i * shentsize) for i in range(shnum)]
    sym = next(s for s in secs if s[1] == 2); ss = secs[sym[6]]; syms = {}
    for k in range(sym[5] // 24):
        n, info, oth, shn, val, size = struct.unpack_from('<IBBHQQ', elf, sym[4] + k * 24)
        s = elf[ss[4] + n:]; syms[s[:s.index(b'\0')].decode()] = val
    return syms
pelf = open(sys.argv[5], 'rb').read(); pblob = open(sys.argv[6], 'rb').read(); psyms = symbols(pelf)
assert len(pblob) % 4 == 0 and psyms['tpal_end'] - 0x416fe200 == len(pblob) and psyms['t_pal1'] == 0x416fe200
shoff, = struct.unpack_from('<Q', elf, 0x28); shentsize, shnum, shstrndx = struct.unpack_from('<HHH', elf, 0x3A)
secs = [struct.unpack_from('<IIQQQQIIQQ', elf, shoff + i * shentsize) for i in range(shnum)]
sym = next(s for s in secs if s[1] == 2); ss = secs[sym[6]]; syms = {}
for k in range(sym[5] // 24):
    n, info, oth, shn, val, size = struct.unpack_from('<IBBHQQ', elf, sym[4] + k * 24)
    s = elf[ss[4] + n:]; syms[s[:s.index(b'\0')].decode()] = val
assert len(blob) % 4 == 0 and syms['tcave_end'] - 0x416fe040 == len(blob) and syms['t_draw'] == 0x416fe040
L = ['/* generated from tcave.S by the build (tcave.bin, linked at 0x416fe040); do not edit */',
     '#define TCAVE_BLOB_AT   0x416fe040UL', '#define TCAVE_BLOB_LEN  %du' % len(blob), '#define TCAVE_DRAW      %#xUL' % syms['t_draw'],
     'static const uint8_t tcave_blob[TCAVE_BLOB_LEN] __attribute__((aligned(8))) = {']
for i in range(0, len(blob), 16): L.append('    ' + ' '.join('0x%02x,' % b for b in blob[i:i + 16]))
L.append('};')
L += ['#define TPAL_BLOB_AT    0x416fe200UL', '#define TPAL_BLOB_LEN   %du' % len(pblob), '#define TPAL_1 %#xUL' % psyms['t_pal1'], '#define TPAL_2 %#xUL' % psyms['t_pal2'],
      'static const uint8_t tpal_blob[TPAL_BLOB_LEN] __attribute__((aligned(8))) = {']
for i in range(0, len(pblob), 16): L.append('    ' + ' '.join('0x%02x,' % b for b in pblob[i:i + 16]))
L.append('};')
# the menu background handlers (tbg.S + tbg.c), linked at 0x416fd040
belf = open(sys.argv[7], 'rb').read(); bblob = open(sys.argv[8], 'rb').read(); bsyms = symbols(belf)
assert len(bblob) % 4 == 0 and bsyms['tbg_end'] - 0x416fd040 == len(bblob) and bsyms['tb_box'] == 0x416fd040
assert 0x416fd040 + len(bblob) <= 0x416fde00   # below the state words
L += ['#define TBG_BLOB_AT     0x416fd040UL', '#define TBG_BLOB_LEN    %du' % len(bblob)]
L += ['#define %s %#xUL' % (n.upper(), bsyms[n]) for n in ('tb_box', 'tb_erase', 'tb_tile1', 'tb_tile2')]
L.append('static const uint8_t tbg_blob[TBG_BLOB_LEN] __attribute__((aligned(8))) = {')
for i in range(0, len(bblob), 16): L.append('    ' + ' '.join('0x%02x,' % b for b in bblob[i:i + 16]))
L.append('};')
open(out + '/tcave_blob.h', 'w', newline='\n').write('\n'.join(L) + '\n')
B = 0x40160000
def words(va, n): return struct.unpack_from('<%dI' % n, img, va - B)
# the code this program relies on, word for word; the first word of DRAW is the hooked one
SITES = (('DRAW', 0x402f9350, 40), ('FLUSH', 0x402fa8b8, 48), ('LOCK', 0x40d328b8, 16), ('UNLOCK', 0x40d32864, 21),
         ('LOOKUP', 0x40339a30, 85), ('ALLOC', 0x40200bcc, 6), ('FREE', 0x40200c1c, 6),
         # colours: the palette readers (the first words of PAL1 and PAL2 are the ones branched to the stubs)
         ('PAL1', 0x406c89ac, 6), ('PAL2', 0x406c89c4, 17), ('PALRES', 0x40339c10, 40), ('PALSET', 0x40339b84, 7),
         # fonts: the table readers and the font cache
         ('FONTGET', 0x40339dbc, 8), ('FSZGET', 0x40339df4, 8), ('FCACHE', 0x402f6b54, 83),
         # the menu background: the filled-box draw, the engine's surface clear, the erase-to-transparent
         # (hooked at its epilogue, word 37) and the tab tiles' draw (its two palette lookups, words 19 and 39)
         ('BOX', 0x403310ec, 8), ('ERASE', 0x403364fc, 41), ('TILES', 0x4032c754, 41),
         # what the background handlers call: the icon draw (DRAW above) and the palette lookup (PALRES above)
         )
# the words that may be a branch to one of our handlers instead of the firmware's own
HOOKS = (('DRAW', 0), ('PAL1', 0), ('PAL2', 0), ('BOX', 0), ('ERASE', 37), ('TILES', 19), ('TILES', 39))
F = ['/* generated from the C2.01 EG image: the code the icon-theme program expects. do not edit */', '#ifndef FW_THEME_H', '#define FW_THEME_H']
ALL = []
for n, va, k in SITES:
    F.append('#define FT_%s_AT 0x%xUL' % (n, va)); F.append('#define FT_%s_WORDS %du' % (n, k)); F.append('#define FT_%s_FIRST %du' % (n, len(ALL)))
    ALL += list(words(va, k))
F.append('#define FT_NSITES %d' % len(SITES))
BG_FIRST = [n for n, _, _ in SITES].index('BOX')
assert all(n in ('BOX', 'ERASE', 'TILES') for n, _, _ in SITES[BG_FIRST:])
F.append('#define FT_NSITES_CORE %d   /* the sites from here on are the menu background\'s: checked by tbg_install only */' % BG_FIRST)
F.append('static const uint32_t ft_site[FT_NSITES * 3] = {%s};   /* address, words, first */' % ', '.join(
    '0x%08xu, %du, %du' % (va, k, sum(kk for _, _, kk in SITES[:i])) for i, (n, va, k) in enumerate(SITES)))
at = {n: va for n, va, k in SITES}
F.append('#define FT_NHOOKS %d' % len(HOOKS))
F.append('static const uint32_t ft_hook[FT_NHOOKS] = {%s};   /* the words a handler branch may replace */' % ', '.join('0x%08xu' % (at[n] + 4 * w) for n, w in HOOKS))
for n, w in HOOKS[3:]:
    F.append('#define FT_HOOK_%s%s 0x%08xUL' % (n, '' if n != 'TILES' else ('1' if w == 19 else '2'), at[n] + 4 * w))
F.append('static const uint32_t ft_all_words[%d] = {%s};' % (len(ALL), ', '.join('0x%08xu' % w for w in ALL)))
# the directory enumerator the theme list uses (theme_core.c checks it before every call)
F.append('#define FT_ENUM_WORDS 25u')
F.append('#define FT_ENUM_INIT {%s}' % ', '.join('0x%08xU' % w for w in words(0x402e3cc4, 25)))
T = 0x43315698; tb = img[T - B:T - B + 6626 * 24]
F.append('#define FT_TABLE_CRC 0x%08xu' % (zlib.crc32(tb) & 0xffffffff))
def crc_at(va, n): return zlib.crc32(img[va - B:va - B + n]) & 0xffffffff
F.append('#define FT_PAL_CRC 0x%08xu   /* 561 colours at 0x43aa8950 */' % crc_at(0x43aa8950, 561 * 4))
F.append('#define FT_GRAD_CRC 0x%08xu  /* 12 gradients at 0x43aa9214 */' % crc_at(0x43aa9214, 12 * 16))
F.append('#define FT_FONT_CRC 0x%08xu  /* 24 font addresses at 0x42e99c88 and 24 sizes at 0x42e99d48 */' % (zlib.crc32(img[0x42e99d48 - B:0x42e99d48 - B + 96], zlib.crc32(img[0x42e99c88 - B:0x42e99c88 - B + 192])) & 0xffffffff))
# layout: every (descriptor records slot, array, records) of the screens, sorted by slot: the only slots the
# program may point at a copy (same rule as z6theme.load_layouts)
REC = 0x44
def rec_ok(o):
    w = struct.unpack_from('<17I', img, o); r = struct.unpack_from('<8h', img, o + 0x18)
    return w[1] < 64 and w[14] < 0x10000 and all(-400 <= v <= 2000 for v in r) and all(c < 600 for c in w[10:14])
def walk(p):
    o = p - B; n = 0
    while n <= 6000:
        if o < 0 or o + REC > len(img) or not rec_ok(o): return None
        if struct.unpack_from('<I', img, o + 4)[0] == 0: return n
        o += REC; n += 1
    return None
LAY = []
for o in range(0x452a0000 - B, 0x452d0000 - B, 8):
    p, q = struct.unpack_from('<QQ', img, o)
    if not (0x43000000 <= p < 0x45600000 and p % 4 == 0): continue
    pre, = struct.unpack_from('<Q', img, o - 8)
    n = walk(p)
    if not n: continue
    if (pre & 0x80000000 and not pre >> 32) or (0x43000000 <= q < 0x45600000 and q >= p + REC * n):
        LAY.append((o + B, p, n))
LAY.sort()
assert len(LAY) == 1758, len(LAY)
F.append('#define FT_LAY_N %du   /* layout descriptors: {slot (file address), array, records} sorted by slot */' % len(LAY))
F.append('static const uint32_t ft_lay[FT_LAY_N * 3u] = {')
for i in range(0, len(LAY), 4):
    F.append('    ' + ' '.join('0x%08xu, 0x%08xu, %du,' % t for t in LAY[i:i + 4]))
F.append('};')
F.append('#endif')
open(out + '/fw_theme.h', 'w', newline='\n').write('\n'.join(F) + '\n')
print('blob', len(blob), 'bytes; table crc %08x' % (zlib.crc32(tb) & 0xffffffff))
