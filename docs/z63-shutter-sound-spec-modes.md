# Addendum to z63-shutter-sound-spec.md (SPEC.md): play modes 1 and 3, and a configurable cave address

SPEC.md describes mode 0 (off) and mode 4. The standalone module `shutter.wlm` also offers two more
play modes and puts the handlers at a different address. Everything in SPEC.md stays valid except
where this addendum changes it. The same handler source must serve both the Port and the module.

## A. Cave address

The cave base is 0x417fc000 in the Port and 0x41780000 in the module. Make it a compile-time setting
(for example `-DSHS_CAVE_BASE=0x41780000`), defaulting to 0x417fc000. The header layout at the base
(+0x00 block address, +0x08 valid word) is the same in both; the word at +0x10 differs between them and
is not read by the handlers. The continuation addresses API_NEXT / PCM_NEXT are the same in both.

## B. Modes

The `mode` field (state +4) can now be:

| mode | name in the menu | meaning |
| --- | --- | --- |
| 0 | off | pass everything through (as before) |
| 1 | stock length only (仅原厂长度) | the custom clip replaces the stock sound piece by piece, at the stock length |
| 3 | full, immediately (立即完整播放) | the whole clip plays from the first piece |
| 4 | full, after the gap (间隔后完整播放) | as in SPEC.md |
| other | | treat as off |

"stock" below is w1 * w2 of the PCM submission (64-bit), as in SPEC.md 5.4. "Silence tail" means the
SPEC.md 5.4 phase-1 rule: if `bytes + stock > cap`, skips += 1 and pass through; otherwise x0 =
`pcm + cap - stock`, swaps += 1 (w1, w2 unchanged).
"Whole clip" means the SPEC.md 5.4 phase-2 rule (t1 = now; bytes 0 -> skips += 1, pass through;
otherwise chunks, w1, w2, x0 = pcm, swaps += 1).

### B.1 Audio API handler

- Arming happens when mode is 1, 3 or 4 (instead of only 4), with the same caller table as SPEC.md 5.2.
- The stop check of SPEC.md 5.3 (W1 caller, armed set to 3) applies in modes 3 and 4, not in mode 1.

### B.2 PCM submit handler

Steps 1 (pointer window) and the recording, clearing of armed and last_w1/last_w2 stay as in SPEC.md.
Step 2 becomes: if mode is not 1, 3 or 4, pass through. The phase is taken from armed:

- armed 1 -> phase 1; armed 2 -> phase 2;
- armed 3 (a shot that makes one call) -> phase 2 in mode 4, phase 1 in modes 1 and 3.

Then by mode:

**Mode 1, phase p (1 or 2):** offset = (p - 1) * stock. If `offset + stock > cap`, skips += 1 and pass
through. Otherwise x0 = pcm + offset, swaps += 1; w1 and w2 are not changed. (t1 is not set.)
So a clip two stock lengths long replaces the two pieces of a two-piece shot one for one; past the end
of the clip the buffer holds zeros, which plays as silence.

**Mode 3, phase 1:** the whole clip (this sets t1).

**Mode 3, phase 2:** play the rest of the clip from where it is by now (for a player that replaces what
is playing):
1. If cntfrq_el0 is 0: silence tail.
2. played = floor((now - t1) * bps / freq), then rounded down to a multiple of 4. Compute without
   overflow for now - t1 up to at least 2^40 ticks (now = cntvct_el0).
3. If played >= bytes: silence tail.
4. rest = (bytes - played) rounded down to a multiple of 8. If rest is 0: silence tail.
5. chunks = 2 if rest / 4 > 0xffff else 1; w2 = chunks, w1 = rest / chunks (integer division),
   x0 = pcm + played; swaps += 1. t1 is not changed.

**Mode 4:** as SPEC.md (phase 1 silence tail, phase 2 whole clip).

## C. Tests to add

Keep all existing tests. Add at least:

1. Mode 1, W1 sound 1 then PCM 4800 x 1: x0 = pcm, w1/w2 unchanged, swaps 1, armed 0.
2. Mode 1, W1 sound 2 then PCM 4800 x 1: x0 = pcm + 4800.
3. Mode 1, phase 2 with cap 9600 and stock 4800 x 2 (offset 9600 + 9600 > cap): pass through, skips 1.
4. Mode 1, W1 sound 0 (armed 3) then PCM 9600 x 1: x0 = pcm (phase 1), no stop call even if a clip is
   "playing" (t1 recent).
5. Mode 1, W3 caller: armed 3; PCM 9600 x 1 -> x0 = pcm, w1 9600, w2 1.
6. Mode 3, W1 sound 1 then PCM: whole clip (w1 = bytes, w2 = 1 for bytes 115200), t1 set.
7. Mode 3, phase 2 at +50.5 ms of a 192000 B/s clip of 115200 bytes: played = 9696, rest = 105504,
   x0 = pcm + 9696, w1 105504, w2 1, t1 unchanged.
8. Mode 3, phase 2, clip of 288000 bytes at a small offset so rest/4 > 0xffff: two chunks, w1 = rest / 2.
9. Mode 3, phase 2 after the clip ended: silence tail; with no room for the tail: pass through, skips +1.
10. Mode 3, phase 2 with cntfrq 0: silence tail.
11. Mode 3, phase 2 where bytes - played < 8 (e.g. 4 bytes left): silence tail.
12. Mode 3, W1 sound 0 while the clip still plays: stop function called once, entry marked bit 24.
13. Mode 2 and mode 5: treated as off (API not armed, PCM passed through).
14. Build with `-DSHS_CAVE_BASE=0x41780000`: the handlers read the header at that address (host test:
    the test double for the header must follow the setting, or test the setting at compile time).
