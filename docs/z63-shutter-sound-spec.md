# Shutter-sound handlers for the Fenestra C2.01 Port: behaviour specification

This file is the only source for the implementation. It describes what the code must do, not how an
earlier version did it. Write new code from it. Licence of the result: the Fenestra project licence
(CC BY-NC-SA 4.0 with the photography exception); no licence line is needed in the files.

## 1. What the handlers are for

The Port lets the camera (Nikon Z6III, firmware C2.01) play a WAV clip from the card instead of the
stock shutter click. The Port (C code, not part of this task) loads the clip as 48 kHz 16-bit stereo
PCM into a "state block" in the camera's audio memory pool and publishes the block's address. Two
firmware functions are hooked; the handlers decide, per call, whether to leave the call alone or to
point the audio driver at the clip (or at silence).

## 2. How the handlers are installed and run

- The Port copies the linked handler bytes to `CAVE + 0x40` where `CAVE = 0x417fc000` (one 4 KiB page,
  executable; the code must fit in `0x1000 - 0x40 = 0xFC0` bytes). The code is linked to run at that
  address (fixed address, not position-independent). Everything must be in one section named `.cave`;
  `.text`, `.data` and `.bss` are discarded by the link, so there must be no writable globals and no
  zero-initialised globals. Read-only constants inside `.cave` are fine.
- The Port then replaces the first instruction of each hooked function with a `B` to an entry symbol:

  | Entry symbol | Hooked function | Its first instruction (displaced) | Resume address symbol |
  | --- | --- | --- | --- |
  | `shs_api` | audio API, `0x40e4043c` | `str x30, [sp, #-0x40]!` | `API_NEXT` (= `0x40e40440`) |
  | `shs_pcm` | PCM submit, `0x40d28024` | `sub sp, sp, #0x90` | `PCM_NEXT` (= `0x40d28028`) |

  `API_NEXT` and `PCM_NEXT` are defined by the linker script; the code must branch to them with a plain
  `b API_NEXT` / `b PCM_NEXT` (they are within B range of the cave). Each entry must, after its work,
  restore everything it must preserve, execute the displaced instruction itself, and branch to the
  resume address.
- Calling context: the hooked functions are called by firmware tasks (the audio driver and the shutter
  engine) at any time, possibly from tasks that cannot see the Port's own memory. The handlers may
  only touch: the cave page (read only), the state block, their own stack, the system counter
  registers, and the one firmware function in 5.3.
- Register contract at entry (AArch64, AAPCS64): x0..x7 are the hooked function's arguments, x30 is
  its return address (the caller's link), sp is the caller's stack pointer (16-byte aligned).
  On leaving, x0..x8, x18..x30 and sp must be exactly as at entry, except the argument registers that
  section 5 says to change. x9..x17 and the condition flags may be left changed. Do not use x18.
  SIMD/FP registers must not be touched (build C with `-mgeneral-regs-only`).
- Stack: the handlers may use up to 512 bytes below the caller's sp, including what the function in
  5.3 needs for its own frame (that function is ordinary firmware code; leave it at least 256 bytes).

## 3. The cave header (written by the Port, read-only for the handlers)

| Offset from CAVE | Type | Meaning |
| --- | --- | --- |
| `+0x00` | u64 | address of the state block, 0 until published |
| `+0x08` | u32 | 1 once the address at `+0x00` is valid (written after it) |
| `+0x10` | u32 | `0x31535846` once the Port finished installing (not needed by the handlers) |

## 4. The state block (written by the Port; the handlers read it and write only the fields marked H)

Little-endian, 0x840 bytes, then the PCM buffer (the Port sets `pcm` to `block + 0x840` rounded up to 64).

| Offset | Type | Field | Notes |
| --- | --- | --- | --- |
| 0 | u32 | magic | must equal `0x32444e53`; otherwise the block is not trusted |
| 4 | u32 | mode | 0 = off, 4 = play the clip; any other value: treat as off |
| 8 | u32 | armed (H) | 0 = not armed; 1, 2 = armed with that phase; 3 = armed for a one-call shot |
| 12 | u32 | cap | size of the PCM buffer in bytes (288000) |
| 16 | u64 | pcm | address of the PCM buffer |
| 24 | u32 | bytes | clip length in bytes (a multiple of 4; 0 = no clip); the buffer after the clip is zero |
| 28 | u32 | api_hits (H) | +1 each time the API handler arms |
| 32 | u32 | swaps (H) | +1 each time the PCM handler hands over clip or silence |
| 36 | u32 | last_w1 (H) | w1 of the last armed PCM submission |
| 40 | u32 | last_w2 (H) | w2 of the last armed PCM submission |
| 44 | u32 | skips (H) | +1 each time the PCM handler wanted to swap but could not |
| 48 | u32 | calls (H) | number of recorder entries written so far (see 4.1) |
| 52 | u32 | bps | clip bytes per second (192000) |
| 56 | u64 | t1 (H) | system counter value when the clip last started; 0 before the first |
| 64 | 64 x 32 bytes | call[] (H) | call recorder |

The block is shared with the Port and with other tasks; plain loads and stores are enough (32/64-bit
aligned accesses are single-copy atomic). No locking.

### 4.1 Call recorder

Every call that passes the trust check (5.1) writes one entry, before anything else is decided, at
index `calls % 64`, then `calls` is incremented. Entry layout (32 bytes):

| Offset | Type | API call | PCM submission |
| --- | --- | --- | --- |
| 0 | u32 | `1 | mode << 8 | armed << 16` (values before this call changes them) | `2 | mode << 8 | armed << 16` |
| 4 | u32 | w0 | w1 |
| 8 | u32 | w1 | w2 |
| 12 | u32 | low 32 bits of `cntvct_el0` | low 32 bits of `cntvct_el0` |
| 16 | u64 | x3 | x0 |
| 24 | u64 | x30 | `w3 | (u64)w4 << 32` |

If the API handler sends the stop in 5.3, it also sets bit 24 of word 0 of the entry it wrote for this
call.

## 5. Behaviour

### 5.1 Trust check (both handlers)

Pass the call through unchanged (no recording) unless: the cave word at `+0x08` is 1, the block address
at `+0x00` is not 0, and the block's magic is right.

### 5.2 Audio API handler (`shs_api`)

Arguments: w0 = sound index, w1 = a flag, x3 = completion callback, x30 = who called.

After recording, pass through unchanged unless mode is 4 and x3 equals `0x40f89678` (the shutter
engine's callback). Then, by caller:

| x30 | Caller | Action |
| --- | --- | --- |
| `0x40e40408` | single-shot path W1 | if w0 is 1 or 2: armed = w0. Otherwise: armed = 3, then the stop check in 5.3 |
| `0x40e405a4` | single-shot path W2 | only if w1 is 0: armed = 3 (if w1 != 0, pass through without arming) |
| `0x40e40608` | continuous-shooting path W3 | armed = 3 |
| anything else | | pass through without arming |

Whenever it arms, it adds 1 to api_hits. It never changes the API's arguments.

### 5.3 Stopping a clip that still plays (W1, armed = 3 case only)

Purpose: in a burst each frame makes one such call; each frame must restart the clip, so a clip that
is still playing is stopped first. The firmware function at `0x40e407bc` (no arguments, returns
nothing, AAPCS64) asks the sound task to stop the current sound; it goes through the same queue as the
play request the API is about to send, so the stop is handled first.

If t1 != 0 and the clip has not finished by now, call `0x40e407bc` once (after arming), and mark the
recorder entry (bit 24). "Finished" means `(now - t1) * bps / freq >= bytes`, where now =
`cntvct_el0`, freq = `cntfrq_el0`; if freq is 0, do not call it. Compute without overflow for
`now - t1` up to at least 2^40 ticks. The API's arguments must be intact after the call.

### 5.4 PCM submit handler (`shs_pcm`)

Arguments: x0 = PCM data address, w1 = bytes per chunk, w2 = number of chunks, w3, w4 = other
arguments (never changed). "stock" = w1 * w2 (as 64-bit).

After recording: if armed is 0, pass through. Otherwise set armed = 0 and store w1, w2 in last_w1,
last_w2, then:

1. If the `pcm` field is not within `[block + 0x840, block + 0x880)`, pass through.
2. If mode is not 4, pass through.
3. phase = armed (as read before clearing); phase 3 counts as phase 2.
4. Phase 1 (silence): if `bytes + stock > cap`, skips += 1 and pass through. Otherwise set
   x0 = `pcm + cap - stock` (the zero tail, same length as the stock sound), swaps += 1.
5. Phase 2 (the clip): t1 = now (`cntvct_el0`). If bytes is 0, skips += 1 and pass through. Otherwise
   chunks = 2 if `bytes / 4 > 0xffff` else 1; set w2 = chunks, w1 = bytes / chunks (integer division),
   x0 = pcm; swaps += 1.

When changing w1/w2, write them as 32-bit values (the upper halves of x1/x2 become 0).

## 6. Build and integration facts

- Toolchain: clang `--target=aarch64-none-elf`, `ld.lld`, `llvm-objcopy`, `llvm-nm` (LLVM is in
  `C:\Users\AIPC\scoop\apps\llvm\current\bin`). C: `-std=c11 -Os -ffreestanding -fno-builtin
  -mgeneral-regs-only -fno-stack-protector -fno-pic -mcmodel=tiny -fno-unwind-tables
  -fno-asynchronous-unwind-tables -mstrict-align` (absolute addresses are reached with constants;
  everything is within ±1 MiB of the cave except the firmware addresses, which must be called through
  a register, not `bl`).
- Linker script the Port build uses (it will be adapted to link several objects):
  `API_NEXT = 0x40e40440; PCM_NEXT = 0x40d28028; SECTIONS { . = 0x417fc040; .cave : { *(.cave) }
  /DISCARD/ : { *(.text) *(.data) *(.bss) } }` - so put all code and read-only data in `.cave`
  (`__attribute__((section(".cave")))` for C functions and constants, or
  `-ffunction-sections`/`-fdata-sections` plus `*(.cave .text.* .rodata*)` if you prefer; say which).
- The Port reads the addresses of `shs_api` and `shs_pcm` from the linked ELF with `llvm-nm`; both must
  be 4-byte aligned and inside the blob.
- Recommended shape (not required): two small assembly entry stubs that save the registers to a frame,
  call one C function per hook with a pointer to the frame, restore (with any changed argument
  registers), run the displaced instruction and branch back; the C side reads hardware through a few
  inline functions so the same C file can be compiled on the PC for tests with those functions
  replaced by test doubles.

## 7. Tests the result must pass (write them as a host-side program; PC build with clang)

Use a fake block in memory (any address works for the host build: make the cave header and the
firmware-call and counter accessors test doubles). freq = 24 MHz unless stated; bps 192000;
cap 288000; bytes 9600 unless stated.

1. Not published (+0x08 = 0), or block 0, or wrong magic: both handlers change nothing and record
   nothing.
2. Mode 0: every call is recorded, nothing is armed or swapped; arguments unchanged.
3. Mode 4, W1 pair: API (w0=1, x3=callback, x30=0x40e40408) arms 1; PCM (4800 x 1) gets x0 = zero
   tail (pcm + cap - 4800), w1/w2 unchanged, swaps=1, armed=0. API (w0=2) arms 2; PCM (4800 x 1)
   gets x0 = pcm, w1 = 9600, w2 = 1, t1 set. No stop call in either.
4. Mode 4, W1 one-call shot (w0=0): arms 3; with t1 = 0 no stop call; PCM (9600 x 1) gets the whole
   clip (phase 2) and sets t1.
5. Burst: as 4 again 50 ms later with a 1 s clip (bytes 192000): stop called once, entry bit 24 set;
   PCM gives the whole clip again. Again 2 s after the last start: no stop call.
6. W2 (x30=0x40e405a4): w1=0 arms 3 and the next PCM gives the clip; w1=1 does not arm.
7. W3 (x30=0x40e40608, w0=0, w1=0): arms 3; next PCM (9600 x 1, w4=1) gives the clip, w3/w4 kept.
8. Callback not 0x40f89678, or unknown x30: recorded, not armed.
9. Long clip (bytes 288000 - but use cap 576000 for this case): phase 2 gives w2 = 2, w1 = 144000.
10. bytes 0: phase 2 counts a skip and passes through. Phase 1 with bytes + stock > cap counts a skip.
11. `pcm` field outside the window: armed is cleared but nothing is swapped.
12. Recorder wraps after 64 entries (entry 64 overwrites entry 0; calls keeps counting).
13. freq 0: no stop call.

Also build the cave for the target and report: the blob size, the addresses of `shs_api` and
`shs_pcm`, and a disassembly check that each entry ends with the displaced instruction followed by a
`b` to the resume address on every path.
