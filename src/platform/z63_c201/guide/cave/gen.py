"""Generate gcave_blob.h (from out/gcave.elf + out/gcave.bin) and fw_guide.h (from the C2.01 EG image).
usage: gen.py out/gcave.elf out/gcave.bin EG_IMAGE guide/"""
import sys, struct
elf = open(sys.argv[1], 'rb').read(); blob = open(sys.argv[2], 'rb').read(); img = open(sys.argv[3], 'rb').read(); out = sys.argv[4]
shoff, = struct.unpack_from('<Q', elf, 0x28); shentsize, shnum, shstrndx = struct.unpack_from('<HHH', elf, 0x3A)
secs = [struct.unpack_from('<IIQQQQIIQQ', elf, shoff + i * shentsize) for i in range(shnum)]
sym = next(s for s in secs if s[1] == 2); ss = secs[sym[6]]; syms = {}
for k in range(sym[5] // 24):
    n, info, oth, shn, val, size = struct.unpack_from('<IBBHQQ', elf, sym[4] + k * 24)
    s = elf[ss[4] + n:]; syms[s[:s.index(b'\0')].decode()] = val
assert len(blob) % 4 == 0 and syms['gcave_end'] - 0x417e0040 == len(blob)
L = ['/* generated from gcave_entry.S and gcave.c by the build (gcave.bin, linked at 0x417e0040); do not edit */',
     '#define GCAVE_BLOB_AT   0x417e0040UL', '#define GCAVE_BLOB_LEN  %du' % len(blob)]
for n, s in (('SMP', 'h_smp'), ('ENQ', 'h_enq'), ('FLIP', 'h_flip'), ('TSHOT', 't_shot'), ('FOFF', 'h_foff'), ('FON', 'h_fon'), ('SETA', 'h_seta'), ('STRT', 'h_strt'), ('MUTE', 'h_mute'), ('BLK', 'h_blk'), ('STOP', 'h_stop'), ('BEGIN', 'h_begin'), ('VRDONE', 'c_vrdone')): L.append('#define GCAVE_%s       %#xUL' % (n, syms[s]))
L.append('static const uint8_t gcave_blob[GCAVE_BLOB_LEN] __attribute__((aligned(8))) = {')
for i in range(0, len(blob), 16): L.append('    ' + ' '.join('0x%02x,' % b for b in blob[i:i + 16]))
L.append('};')
open(out + '/gcave_blob.h', 'w', newline='\n').write('\n'.join(L) + '\n')
B = 0x40160000
def words(va, n): return struct.unpack_from('<%dI' % n, img, va - B)
F = ['/* generated from the C2.01 EG image; the code the handheld guide expects. do not edit */', '#ifndef FW_GUIDE_H', '#define FW_GUIDE_H']
for n, va, k in (('SMP', 0x40e9dc04, 8), ('ENQ', 0x40e9eef0, 8), ('FLIP', 0x402b39c4, 18), ('FOFF', 0x402dd768, 16), ('FON', 0x402de9d8, 16), ('SETA', 0x402da66c, 16), ('STRT', 0x402da020, 16), ('MUTE', 0x402dd65c, 16), ('BLK', 0x402dc1f4, 16), ('STOP', 0x402b0928, 16), ('BEGIN', 0x402b0814, 16)):
    F.append('#define GDE_%s_AT 0x%xUL' % (n, va)); F.append('#define GDE_%s_WORDS %du' % (n, k))
    F.append('static const uint32_t gde_%s_words[%d] = {%s};' % (n.lower(), k, ', '.join('0x%08xu' % w for w in words(va, k))))
# one array for all sites, reached by number: a table of pointers to the arrays above would need a
# relocation the NLB format does not have
ALL = []; OFFS = []
for n, va, k in (('SMP', 0x40e9dc04, 8), ('ENQ', 0x40e9eef0, 8), ('FLIP', 0x402b39c4, 18), ('FOFF', 0x402dd768, 16), ('FON', 0x402de9d8, 16), ('SETA', 0x402da66c, 16), ('STRT', 0x402da020, 16), ('MUTE', 0x402dd65c, 16), ('BLK', 0x402dc1f4, 16), ('STOP', 0x402b0928, 16), ('BEGIN', 0x402b0814, 16)):
    F.append('#define GDE_%s_FIRST %du' % (n, len(ALL))); ALL += list(words(va, k))
F.append('static const uint32_t gde_all_words[%d] = {%s};' % (len(ALL), ', '.join('0x%08xu' % w for w in ALL)))
# not a hook: the instruction that makes the flag byte of the sensor-shift packet (0xd7)
F.append('/* the exposure packet: b.ne past the zeroing of the correction steps; the words start one before it */')
F.append('#define GDE_PSL_AT 0x40ea1954UL')
F.append('static const uint32_t gde_psl_words[8] = {%s};' % ', '.join('0x%08xu' % w for w in words(0x40ea1950, 8)))
F.append('#define GDE_PSF_AT 0x40ea3558UL')
F.append('static const uint32_t gde_psf_words[8] = {%s};' % ', '.join('0x%08xu' % w for w in words(0x40ea3558, 8)))
# not a hook: the firmware's service request, which the menu program calls
F.append('#define GDE_VRREQ_AT 0x40e9b990UL')
F.append('static const uint32_t gde_vrreq_words[16] = {%s};' % ', '.join('0x%08xu' % w for w in words(0x40e9b990, 16)))
# not a hook: the firmware's queue entry for stabiliser commands (0x40e9f0e0); words 1 and 25 are the two
# compares that send task state 4 (a service command in flight) to the refusing table
F.append('#define GDE_ACC_AT 0x40e9f130UL')
F.append('static const uint32_t gde_acc_words[26] = {%s};' % ', '.join('0x%08xu' % w for w in words(0x40e9f130, 26)))
F.append('#endif')
open(out + '/fw_guide.h', 'w', newline='\n').write('\n'.join(F) + '\n')
print('blob', len(blob), 'bytes', {k: hex(v) for k, v in syms.items() if k[:2] in ('h_', 't_', 'c_', 'gc')})
