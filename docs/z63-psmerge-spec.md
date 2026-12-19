# Z6III tripod pixel-shift merge: behaviour and file-format specification

Status: clean-room specification, 2026-12-19. Written from an analysis of the earlier (GPL) engine and the
project's own glue; contains no code of it. The implementation in `src/platform/z63_c201/psmerge/` was
written from this text and the interface files `psm_host.h`, `fxdir.c/h` and `psmerge_builtin.c` only.

Conventions: all multi-byte integers in files are little-endian unless stated. "floor(a/b)" is integer division
of non-negative values. Offsets are byte offsets from the file start. "Frame k" means the frame whose pixel-shift
index is k (1-based). Hex values are written 0x.... Status values are decimal.

Every rule in sections 4 to 6 was checked by an independent re-implementation written from this text: it rebuilt
both reference outputs (groups 130 and 120) bit for bit, header and all rows (see Test plan). The 8-, 16- and
32-frame rules come from analysis only; there are no reference files for them (see section 10).

---------------------------------------------------------------------------------------------------------

## 1. Component boundary

### 1.1 What the new code is

One translation unit set (it replaces `src/platform/z63_c201/psmerge/psmerge_core.c` and everything that file
pulls in) that is linked into the Fenestra C2.01 Port together with the project's `fxdir.c`. The Port's
`psmerge_builtin.c` is the only caller. The build (`host/build_z63_card_port.py`, the `'psmerge'`
`compile_pie_sources` call) compiles the core and `fxdir.c` with `-O2`, FP/SIMD allowed (no
`-mgeneral-regs-only`), as position-independent freestanding AArch64 code. Only `memcpy`, `memset` and `memcmp`
are available from the Port runtime (declare them `extern`); there is no other libc. The code runs only on the
merge task (priority 33, processor 1, 256 KiB stack); a job is never re-entered; at most one job runs at a time.
Keep the stack use well under 64 KiB (large buffers come from the heap).

The new code may use only:
- the host functions declared in `psm_host.h` (`fxh_open/read/write/seek/size/close/remove/save/put/num/sleep/
  stopping/row/presses`, `psm_host_alloc`, `psm_host_release`);
- `fxd_supported` and `fxd_list` from `fxdir.h`;
- the AArch64 generic timer registers for a millisecond clock (see 8.5);
- `memcpy`, `memset`, `memcmp`.

### 1.2 Entry points to provide (signatures as in `psm_host.h`)

`int psm_core_supported(void)` - returns `fxd_supported()` unchanged (1 when the firmware's enumerator matches
the stock C2.01 code, else 0). The host shows "状态: 固件不符, 不可用" and never runs a job when it is 0.

`int psm_core_init(void)` - called once, before the first job (the host keeps an "inited" flag and calls it
again only while it has returned 0). Allocates whatever persistent buffers the core keeps between jobs (the old
code kept a 1024 x 64-byte name table and a 1024 x 8-byte size table: 73,728 bytes in total) and returns 1 on
success, 0 on allocation failure (the host then shows "状态: 内存不足, 不可用"). It must not touch the card.

`int psm_core_run(uint32_t mode)` - one job over the card. mode 0 = merge the newest unmerged complete group,
mode 1 = merge every unmerged complete group, newest first. Returns the job status (table 1.3). The host
ignores the return value of this call (the status line is what the user sees).

`int psm_core_run_frames(const char *const *paths, uint32_t count)` - merge the one group whose frames are
exactly these files ("A:\DCIM\<folder>\<name>" paths, any letter case). Returns the job status; the host maps
0 to "done", 7 to "cancelled", anything else to "failed" for its own merge-selected row.

Host request mapping (`psmerge_builtin.c`): request 1 (row 0 "合成最新一组") -> `psm_core_run(0)`; request 2
(row 1 "合成全部未合成的组") -> `psm_core_run(1)`; request 3 (the Port's own "合成" of picked frames) ->
`psm_core_run_frames(list, n)` with the picked frame paths (at most 32 of them, each a NUL-terminated
string). A `psm_core_run(mode)` with mode > 1 is never issued by the host; the old code then returned status 1
after showing "状态: 开始", writing PSMREAD.LOG and showing "出错 1, 见 PSMERGE.LOG" (no PSMERGE.LOG written).
Keep that.

### 1.3 Status codes (returned, logged and shown as "出错 N")

| value | meaning (labels are this spec's own) |
|---|---|
| 0 | success |
| 1 | internal geometry / parameter error (e.g. a sample above 14 bits at packing, black level not below the white level, CFA pattern of a frame invalid, mode > 1) |
| 2 | group error: frames do not form a consistent group (identity, count, index, sizes changed since the scan, metadata of frames differ, duplicate paths, selected frames not one group, path too long) |
| 3 | lattice error: shift metadata out of range or ambiguous, lattice does not cover R,G,G,B at every phase, 8/32 pair geometry wrong, 4/16 frame order wrong |
| 4 | crop error: sensor/crop dimensions are not the supported ones, or the crop is not covered by a frame |
| 5 | out of memory |
| 6 | read error (open or read failed, folder listing failed, too many entries in a folder) |
| 7 | cancelled |
| 8 | malformed NEF (bad TIFF structure, bad compressed data) |
| 9 | unsupported NEF (not a NIKON Z6_3 file, unsupported RAW variant, unexpected maker-note layout) |
| 10 | write error (FENESTRA\MERGED missing, create/write/close failed, .OK marker not written) |
| 11 | output exists (all of _MERGED, _MERGED_2 .. _MERGED_99 are complete outputs already) |
| 12 | configuration error: no pixel-shift group at all on the card; output path characters invalid |
| 13 | frame count is not 4, 8, 16 or 32 |
| 15 | scan limit exceeded (table sizes, section 2.9) |
| 16 | no card (cannot happen on the Port: card A always answers; kept for completeness) |
| 18 | nothing new: groups exist but every complete one is already merged |

14 and 17 are never produced (17 is the firmware's own "busy"). The host relies on 0 and 7 only; the UI shows
the number for every other value.

### 1.4 Status line (row 2) texts

All status output goes through `fxh_row(2, utf8)`. The host keeps at most 95 bytes and converts UTF-8 with up to
3-byte sequences; keep every text short. Texts and numbers are exact (numbers in decimal, no padding, no
thousands separators). `<...>` marks a substituted value. The Chinese punctuation is ASCII comma/colon/space as
shown.

Texts produced by the host itself (not by the new code): "状态: 功能已关闭", "状态: 没有存储卡",
"状态: 固件不符, 不可用", "状态: 内存不足, 不可用".

Texts the new code must produce:

| text | when |
|---|---|
| `状态: 请先建 FENESTRA\MERGED` (one backslash) | first thing in both run calls, when the probe write into FENESTRA\MERGED fails (8.6); the call returns 10 at once, nothing else is written |
| `状态: 开始` | `psm_core_run`, right after the MERGED probe succeeded |
| `所选照片不是一组像素位移` | `psm_core_run_frames` with count 0 or count > 32; returns 2 |
| `状态: 内存不足` | `psm_core_run_frames` when the scan workspace cannot be allocated; returns 5 |
| `状态: 正在查找` | `psm_core_run_frames`: once, unconditionally, before its scan. Both calls: during the scan, as a throttled step text (below) |
| `状态: 正在读取` | throttled step text while frames of a group are opened and checked |
| `状态: 正在准备` | throttled step text for the steps after the frames are checked and before the first row (choosing the name, allocating, creating, writing the header) |
| `状态: 读取文件夹失败` | the folder enumerator returned -1 for a DCIM folder (the scan then fails with 6) |
| `状态: 文件夹中文件太多` | a DCIM folder (or DCIM itself) listed 1024 or more entries of the asked kind (the scan then fails with 6) |
| `合成中 <i>/<n> <where> <pct>%` | row progress of group i of n targets (see below) |
| `所选照片不是一组未合成的像素位移` | `psm_core_run_frames`: the scan succeeded but no scanned group matches the paths (2.7); returns 2 |
| `完成: 合成 <merged>/<attempted> 组, <s> 秒` | job status 0. merged = groups written, attempted = groups tried; s = floor(job milliseconds / 1000) |
| `没有新的像素位移组` | `psm_core_run` with job status 18 |
| `已取消` | job status 7 |
| `出错 <status>, 见 PSMERGE.LOG` | any other non-zero job status (also when the scan of `psm_core_run_frames` failed, although no PSMERGE.LOG is written then) |

`<where>` is `<card>:<folder>` truncated to its first 12 characters, a space, and the last 4 characters of the
stem (name without ".NEF") of frame 1 (the whole stem when it is shorter). Example: `合成中 1/1 A:130NZ6_3 0001 37%`.
`<pct>` = floor(rows_done x 100 / rows_total), 0 when rows_total is 0.

Cadence (keep it; the UI and the cooperative scheduling depend on it):
- Keep one "time of last status text" (ms). It is set whenever a progress or step text is shown and reset to 0
  when a group starts.
- At the start of every group, show the progress text with 0% immediately (regardless of the timer).
- After each output row r (1-based count of rows done): show the progress text if r equals the total row count
  (always shows 100%), or if at least 500 ms passed since the last status text. Otherwise do not show; and if
  r is a multiple of 8, call `fxh_sleep(0)` (yield).
- Step texts (正在查找 during the scan, before each NEF probe; 正在读取 before each frame is opened at merge
  time; 正在准备 for the later steps): shown only if at least 500 ms passed since the last status text;
  otherwise call `fxh_sleep(0)` instead.
- The final text (完成/没有新的/已取消/出错) is shown last, after the logs are written.

---------------------------------------------------------------------------------------------------------

## 2. Card scanning

### 2.1 What is looked at

Only card A exists for the core: card "B" is always absent. On card A only `A:\DCIM\<folder>\<file>` is scanned:
- The root `A:\` is listed for folders only (`fxd_list("A:\\", FXD_FOLDERS, ...)`); a folder whose name equals
  "DCIM" ignoring case (exactly 4 characters) is used. No files are taken from the root. No folder other than
  DCIM is entered.
- `A:\DCIM` is listed for folders (`FXD_FOLDERS`). Each folder name of 1..12 characters, not starting with '.',
  becomes a scanned folder (in listing order). Longer names are skipped. (fxd_list already drops ".", "..",
  non-ASCII names and names of 64+ characters.)
- Each folder `A:\DCIM\<folder>` is listed for files (`FXD_FILES`, with sizes). A file is a candidate NEF when
  its name ends in ".NEF" (any case), is 5..12 characters long, does not start with '.', and its listed size is
  1 .. 0xFFFFFFFF. Other files are ignored. Call `fxh_sleep(0)` after every 16 listed entries.
- If `fxd_list` returns -1 for a DCIM folder or for DCIM itself: show "状态: 读取文件夹失败", scan status 6. If it
  returns 1024 or more (the table capacity): show "状态: 文件夹中文件太多", scan status 6. (For the root listing
  neither check is made: a failure there simply means "no DCIM".)
- For each DCIM folder, the completed outputs that belong to it are also collected (2.5).

### 2.2 Probing a candidate (metadata read)

Before each candidate: check cancellation (8.1; cancelled -> scan status 7), show the throttled step text
"状态: 正在查找", then open the file read-only (`fxh_open`, `fxh_size` gives its size), read the metadata
below, close it. Open failure -> the file is "refused" (2.3) with status 6. A close failure ends the scan with
status 6.

All reads are positioned reads of the file (8.3). Byte order: the probe accepts only little-endian TIFF. An IFD
entry is 12 bytes: tag u16, type u16, count u32, value-or-offset u32. Type sizes: 1 BYTE 1, 2 ASCII 1, 3 SHORT 2,
4 LONG 4, 5 RATIONAL 8, 7 UNDEFINED 1, 10 SRATIONAL 8. A value of at most 4 bytes is stored in the entry,
otherwise at the offset (relative to the IFD's base, below).

"Reading tag T of IFD I (base B, limit L) with type Y and count C" means: the IFD offset must lie in [B, L] with at
least 2 bytes left; its entry count must be at most 512 and all entries must end at or before L; T must occur
exactly once, with exactly type Y and count C (another type/count, a second occurrence, or no occurrence is a
failure); an out-of-line value must lie wholly in [B + offset, L]. For IFD0 and the Exif IFD, B = 0 and L = file
size. For the maker-note IFD, B = maker-note start + 10 and L = maker-note start + maker-note length, and offsets
are relative to B.

Steps in this order; the first failure gives the status shown and ends the probe:

| # | read | check | failure status |
|---|---|---|---|
| 1 | bytes 0..3 | "II", 42 (49 49 2A 00) | 9 |
| 2 | IFD0 (offset = u32 at 4) tag 0x0110 Model, ASCII, count 11 | equals "NIKON Z6_3" + NUL | 9 |
| - | from here the file counts as "a Z6III NEF" | | |
| 3 | IFD0 tag 0x8769 ExifIFD, LONG, count 1 | present | 8 |
| 4 | Exif IFD (count <= 512, entries inside the file): tag 0x927C MakerNote | exactly one, type UNDEFINED, length >= 18, data inside the file | 8 |
| 5 | maker note bytes 0..17 | bytes 0..13 = "Nikon" 00 02 11 00 00 "II" 2A 00; u32 at 14 (IFD offset relative to B) <= L - B | 8 |
| 6 | MN tag 0x005E, UNDEFINED, count 28 | readable | 8 |
|   | | bytes 0..3 = "0100" | 9 |
|   | | byte 4 = 0: ordinary photo (not pixel shift) | 12 (classification "ordinary") |
|   | | byte 4 > 4 | 9 |
|   | | frame count N = 4 << (byte4 - 1) (1 -> 4, 2 -> 8, 3 -> 16, 4 -> 32); place = byte 5 | |
| 7 | MN tag 0x0056, UNDEFINED, count 16 | bytes 0..3 = "0100"; start word S = u32 at 4 valid (below); u32 at 12 = 1; index k = u32 at 8 with 1 <= k <= N | 2 |
| 8 | MN tag 0x00A7, LONG, count 1 (shutter count) | value >= k; group start = value - k + 1 | 2 |
| 9 | MN tag 0x001D serial, ASCII, count 8; Exif tag 0x9003 DateTimeOriginal, ASCII, count 20 | byte 19 of the date is NUL | 2 |
| - | from here the frame's group is known (identity: count N, index k, start word S, group start, serial, time) | | |
| 10 | place check | expected place = k when k <= h, else 16 + k - h, where h = N/2 for N = 8 or 32 and h = N otherwise; place must equal it | 2 |
| 11 | MN tag 0x0054, UNDEFINED, count 20 | bytes 0..3 = "0100" (else 2); two pairs (signed i32 numerator at 4, u32 denominator at 8) and (numerator at 12, denominator at 16): each denominator = 256 and each numerator in [-4096, 4096] | 3 |
| 12 | MN tag 0x000C white balance, RATIONAL, count 4 | all 8 u32 words in 1 .. 1,000,000 | 2 |
| 13 | MN tag 0x003D black levels, SHORT, count 4 | readable | 2 |
| 14 | MN tag 0x0045 crop, SHORT, count 4 | readable | 2 |
| 15 | MN tag 0x001B sizes, SHORT, count 7 | readable | 2 |
| 16 | size/crop check | sizes[1] = 6064, sizes[2] = 4040, sizes[3] = 6064, sizes[4] = 4040; crop = (8, 4, 6048, 4032) | 4 |
| 17 | Exif 0x829A ExposureTime RATIONAL 1, 0x829D FNumber RATIONAL 1, 0x8827 ISO SHORT 1, 0x920A FocalLength RATIONAL 1 | all readable | 2 |

A failed host read of bytes 0..7 gives 6. A failed host read inside a later step is reported with that step's
failure status (the old code mapped nearly every failure of a tag read, including a failed read, to the step's
status; see section 10).

Start-word validity (0x0056 bytes 4..7, the "first file of the burst" word, identical in every frame of a
sequence): bits 30..31 are 0; folder number = bits 19..28 is 100..999; file number = bits 5..18 is 1..9999; file
type = bits 0..4 is 2. Bit 29 (slot) may be either. The whole 32-bit word is the group id ("id" in the log).
Example: 0x24100022 = 605028386 (group 130), 0x23C00022 = 599785506 (group 120).

The probed record of a frame (used for grouping and re-checked at merge time) consists of: N, k, group id,
group start, the 0x0054 numerators and denominators, DateTimeOriginal (20 bytes), the 8 white-balance words, the
4 black levels, the 4 crop values, the 7 size values, ExposureTime (8 bytes), FNumber (8), ISO (2),
FocalLength (8), and the 8 serial bytes.

### 2.3 Classification of a probed file (counted for the log)

- Probe returned 12 at step 6 (byte 4 = 0): "ordinary"; ignored.
- Open failed, or the probe failed before step 10's identity was known:
  - if the file was opened and failed at step 1 or 2 (not a Z6III NEF): "other"; ignored;
  - otherwise "refused": counted; the first refused file's status and path (first 47 characters) are kept for
    the log. A refused file belongs to no group.
- Otherwise it is a "frame" (candidate). Its frame status is the probe status (0 or the failure of steps 10..17).
  If the probe status is 0 but the size from `fxh_size` differs from the listed size, the frame status is 2.
  The frame is added to its group.

### 2.4 Groups

Group key: (card, group start, group id, frame count N, serial bytes). The frame goes into the group with that
key (search the existing groups, latest created first; create one if none). A group remembers, per index 1..N,
which scanned file holds that frame, plus:
- duplicate flag: set when a second file with an index already present arrives (the first one stays);
- status: the first non-zero frame status among its frames (in arrival order);
- time: DateTimeOriginal of the frame with index 1 (until that frame arrives: the time of the first frame that
  created the group).
A group may span folders (frames are located by their own folder).

"Mergeable" (complete): N is 4, 8, 16 or 32, every index 1..N is present, no duplicate, status 0.

### 2.5 "Already merged" detection

Outputs live in `A:\FENESTRA\MERGED` named `<folder>_<stem>_MERGED.NEFX` or `<folder>_<stem>_MERGED_<n>.NEFX`
(n = 2..99). When a DCIM folder `F` is scanned, `fxd_list("A:\\FENESTRA\\MERGED", FXD_FILES, ...)` is listed and
every name is considered that:
1. starts with F followed by '_' (letter case ignored), and
2. its remainder R (after that '_') has the form `<stem>_MERGED.NEFX` or `<stem>_MERGED_<n>.NEFX`, letter case
   ignored, where the stem has 1..8 characters, n has one digit 2..9 or two digits 10..99 without a leading zero,
   and R has at least 13 characters, and
3. `MERGED\<name>` has at most 120 characters, and
4. it is complete: both `MERGED\<name>` and `MERGED\<name>.OK` exist with size > 0 (open + size each; a missing
   or empty file is "not complete").
Such a name records (folder F, stem). At most 1024 such records in total (else scan status 15).

A group is "merged" when its frame 1 is present and a record exists with the same folder as frame 1 and a stem
equal (ignoring case) to frame 1's file name without its last 4 characters.

### 2.6 Order and targets

Groups are ordered newest first by, in this order: the first 19 bytes of the group time, compared as unsigned
bytes, greater first; then group start, greater first; then card A before B; then group id, greater first. Groups
equal in all of these keep their discovery order (stable sort).

Targets for `psm_core_run(0)`: the first group in this order that is mergeable and not merged (at most one).
Targets for `psm_core_run(1)`: every mergeable, unmerged group in this order.

Job outcome before merging: if the scan found no group at all -> status 12 (shown as "出错 12, 见 PSMERGE.LOG";
this is what an empty card gives). If groups exist but there is no target -> status 18.

### 2.7 Selected-frames rule (`psm_core_run_frames`)

1. MERGED probe (8.6); failure -> 10.
2. count 0 or > 32 -> "所选照片不是一组像素位移", return 2 (no logs).
3. Allocate the scan workspace; failure -> "状态: 内存不足", return 5.
4. Show "状态: 正在查找" and scan exactly as in 2.1-2.6.
5. If the scan failed with status s: no group search, no PSMERGE.LOG; write PSMREAD.LOG (8.4), show
   "出错 s, 见 PSMERGE.LOG" (or "已取消" for 7), return s.
6. Otherwise go through the groups in discovery (creation) order, not newest-first order, and take the first
   group that is mergeable, has N equal to count, and for which each of its N frame paths
   ("A:\DCIM\<folder>\<name>") equals one of the given paths, comparing letter case-insensitively. The merged flag
   is NOT considered: an already merged group is merged again (giving the next free _n name).
7. No such group -> "所选照片不是一组未合成的像素位移", return 2 (no PSMERGE.LOG, no PSMREAD.LOG).
8. Run a job with exactly that one target, using the scan already made (no second scan). The job behaves as
   section 7 with mode label "all" in the log. The elapsed time shown in "完成..." counts from here (not including
   the scan).

### 2.8 Re-check at merge time

When a target group is merged, each frame is opened again and must have the same size as at the scan (else 2),
its metadata is probed again with the same steps (2.2; any failure gives that status), and the record must be
identical to the one probed at the scan (else 2).

### 2.9 Limits

| item | limit | beyond it |
|---|---|---|
| DCIM folders | 1000 (and fxd_list's 1024) | 15 (1024+: 6) |
| entries listed per DCIM folder (all files, any name) | < 1024 | 6 with "状态: 文件夹中文件太多" |
| folder name length | 12 | folder skipped |
| frames (candidates) on the card | 4096 | 15 |
| groups | 512 | 15 |
| merged-output records | 1024 | 15 |

---------------------------------------------------------------------------------------------------------

## 3. NEF fields read at merge time (beyond 2.2)

### 3.1 Group geometry from the records of frames 1..N

Every frame's record must have: identity equal to the group's (N, index = its slot, group start, group id,
serial) (else 2); and all fields from the white balance onward (white balance, black levels, crop, sizes,
exposure time, f-number, ISO, focal length, serial) byte-identical to frame 1's (else 2). Date/time and the
0x0054 shift may differ.

scale s = 1 for N = 4 or 8, s = 2 for N = 16 or 32.
Output size: W = 6048 x s, H = 4032 x s. Crop origin in output pixels: x0 = 8 x s, y0 = 4 x s.

Shift of frame k, per axis a (a = 0 for x from the first 0x0054 pair, a = 1 for y from the second):
- v = numerator x s; m = |v|; q = floor((m + 128) / 256); e = |m - 256 q|.
- If 4 e >= 256 s: lattice error 3 (ambiguous shift).
- t_k,a = (+q if v < 0, else -q) x (2 / s)     (note the sign inversion; 2/s is 2 or 1)
- Normalised: D_k,a = t_k,a - min over all N frames of t_j,a. (D is in half-pixels of the output grid
  at s = 1, in output pixels at s = 2.)
- Displacement in output pixels: d_k,a = D_k,a x s / 2 (always an integer).

Black levels (0x003D) of every frame: each of the 4 values must be below 15311 (0x3BCF, a fixed white level used
only for this check), else 1. The black level is otherwise not used: samples keep raw codes.

CFA: the merge assumes R G / G B (phase (even row, even column) = R, (even, odd) = G, (odd, even) = G,
(odd, odd) = B). Each frame's RAW IFD must have exactly this pattern (3.2), else 2.

### 3.2 RAW location and decoder parameters (per frame)

From the frame file (decoder acceptance, in addition to 2.2; first failure wins):
- File size below 2^31, else 8 (2 if the size is 2^31 or more at the re-open check).
- Walk the TIFF: start at IFD0, follow each IFD's next-IFD pointer, every value of tag 0x014A SubIFDs and of tag
  0x8769 ExifIFD (each 1..16 values of type BYTE/SHORT/LONG). Visit at most 64 IFDs; an IFD seen twice, more
  than 512 entries, entries beyond the file end, or more than 64 pending IFDs -> 8. Big-endian TIFFs would be
  walked too, but the probe already refused them.
- In any IFD, tag 0x927C (MakerNote) must be UNDEFINED with length >= 18, else 8; its first 10 bytes must be
  "Nikon" 00 02 11 00 00 (else 9) followed by a TIFF header "II*" or "MM*" (else 8). In its first IFD (entry
  count <= 512, inside the maker note): tags 0x008C and 0x0096 each at most once (else 8), each UNDEFINED with
  length >= 10 lying inside the maker note (else 8). Use 0x0096 if present, else 0x008C. Its byte 0 must be
  0x46 and byte 1 0x30 (else 9); bytes 2..9 are four u16 predictor seeds (maker-note byte order), each <= 16383
  (else 8). Neither tag present -> no seeds -> 9 at the end. A second maker note with such a tag -> 8.
- The RAW IFD is the IFD whose PhotometricInterpretation (0x0106) is 32803 (CFA). Exactly one must exist
  (else 9). In it: 0x0100 width, 0x0101 height (1..20000), 0x0102 bits = 14, 0x0103 compression = 34713,
  0x0115 samples = 1, 0x010A fill order = 1 if present, 0x828D CFARepeatPatternDim = (2, 2) (count must be 2),
  0x828E CFAPattern count 4; all scalar tags among 0x0100..0x0117 used here must have count 1. Any violation of
  these -> 9; StripOffsets (0x0111) and StripByteCounts (0x0117, non-zero) must lie inside the file -> else 8;
  CFA values > 2 -> 8.
- Then, for the merge: width must be 6064 and height 4040 and the CFA pattern (0,1,1,2), else 2.

Z6III example (group 130, frame 1): RAW IFD = SubIFD 1 at 251392; strip at 3546624, 28814249 bytes; seeds from
0x0096 data at 104164: 46 30, then 0x0800 x 4 (2048 each).

---------------------------------------------------------------------------------------------------------

## 4. RAW decoding (Nikon 14-bit lossless compressed NEF)

The strip is one bit stream, read most-significant bit first, bytes in file order from StripOffsets. There is no
byte stuffing, no restart marker, and no per-row alignment: row r+1 starts at the bit after the last symbol of
row r. Each row holds `width` (6064) samples, each coded as one Huffman symbol followed by its payload bits.

Huffman code (the NEF format's fixed 14-bit lossless table; canonical code, codes assigned in increasing code
value in the order listed). The symbol value is the payload length L (difference category):

| code length | codes (binary) -> L |
|---|---|
| 2 | 00 -> 7 |
| 3 | 010 -> 6, 011 -> 8, 100 -> 5, 101 -> 9 |
| 4 | 1100 -> 4, 1101 -> 10 |
| 5 | 11100 -> 3, 11101 -> 11 |
| 6 | 111100 -> 12, 111101 -> 2, 111110 -> 0 |
| 7 | 1111110 -> 1 |
| 8 | 11111110 -> 13, 11111111 -> 14 |

(Counts per length 1..8: 0,1,4,2,2,3,1,2; symbol list 7,6,8,5,9,4,10,3,11,12,2,0,1,13,14.) The code is
complete, so any 8-bit prefix identifies a symbol. The 0x0096 bytes beyond the seeds (and any "split"/curve
data) are not used; no linearisation curve is applied; output samples are the decoded codes.

Payload: read L bits as an unsigned number p (MSB first). Difference = 0 when L = 0; = p when the top bit of p
(bit L-1) is 1; = p - (2^L - 1) when it is 0.

Prediction: four vertical predictors V[parity][column] for parity = row mod 2 and column 0/1, initialised from
the seeds: V[0][0] = seed0, V[0][1] = seed1, V[1][0] = seed2, V[1][1] = seed3. For each row: column 0 and column
1: V[parity][c] += difference, sample = V[parity][c]; a horizontal predictor for each column parity starts at
those two samples. Columns 2..width-1: horizontal predictor of the column's parity += difference, sample = that
predictor. Arithmetic is signed 32-bit.

Validation: after each row, every sample must be in 0..16383, else 8. Consuming bits beyond the strip's
StripByteCounts, or a symbol whose bits are not all available, -> 8. A failed read of the file -> 6.

Rows are needed strictly in increasing order per frame (each sensor row of each frame is used at most once per
group), so a sequential decoder per frame that decodes up to the requested row suffices.

Not supported (status 9 at decoder setup): big-endian maker notes are tolerated by the decoder but the probe
refuses big-endian files; 12-bit, lossy or "split" NEFs (bits != 14, or 0x0096 version bytes other than
46 30), uncompressed or other compression, several CFA IFDs, multi-strip RAW.

---------------------------------------------------------------------------------------------------------

## 5. Merge mathematics

### 5.1 Validation of the group geometry (in this order)

1. N in {4, 8, 16, 32}, else 13; s as in 3.1.
2. For every frame: D_k,x and D_k,y in [-16, 16] and D x s even, else 3.
3. Black levels below 15311 (3.1), else 1. CFA must contain R once, G twice, B once with the greens on a
   diagonal (always true for R G / G B).
4. Crop coverage for every frame k: x0 >= d_k,x; y0 >= d_k,y; x0 + W - 1 <= d_k,x + s x 6063;
   y0 + H - 1 <= d_k,y + s x 4039; else 4.
5. N = 8 or 32 ("paired" modes, P = N/2 places): for i = 1..P, frame i + P must have D_x equal to frame i's and
   D_y = frame i's D_y + 4 (two sensor rows lower), else 3.
6. Lattice coverage. Use the "place frames": frames 1..N for N = 4 or 16, frames 1..P for N = 8 or 32. For every
   output phase (px, py) with 0 <= px, py < 2s: consider each place frame k for which (px - d_k,x) and
   (py - d_k,y) are both multiples of s; its colour there is the CFA colour at sensor parity
   (((py - d_k,y)/s) mod 2, ((px - d_k,x)/s) mod 2) (mathematical modulo, so negative values work). Over all such
   frames the colours must be exactly one R, two G and one B, else 3.
7. Only for N = 4 or 16 (frame-order rule): for every block of four frames (frames 4b+1 .. 4b+4), frame 4b+4 must
   have the same D_x as frame 4b+1 and D_y = frame 4b+1's D_y + 2, else 3. (This is checked later in the
   sequence, after the output name was chosen, see 7.2; the status is the same.)

Groups 130 and 120 both give D = (0,0), (2,0), (2,2), (0,2) for frames 1..4 (displacements in pixels (0,0),
(1,0), (1,1), (0,1)).

### 5.2 Value of each output pixel

Output pixel (x, y), 0 <= x < W, 0 <= y < H, has three 14-bit samples R, G, B.

For place frame k, the output pixel takes a sample from frame k if X = x0 + x - d_k,x and Y = y0 + y - d_k,y are
both multiples of s; then the sensor position is (sx, sy) = (X/s, Y/s), the colour c is the CFA colour at
(sy mod 2, sx mod 2), and the contribution value is:
- N = 4 or 16: sample(frame k, row sy, column sx);
- N = 8 or 32: floor((a + b) / 2) where a = sample(frame k, sy, sx) and b = sample(frame k + P, sy', sx) with
  sy' = (y0 + y - d_{k+P},y) / s = sy - 2 (must be a multiple of s and inside the sensor; validation makes it so).

By 5.1 every output pixel receives exactly one R contribution, two G contributions and one B contribution.
R = the R contribution, B = the B contribution, G = floor((G1 + G2) / 2). Samples are not black-subtracted,
scaled or clipped (all results stay within 14 bits; a value above 16383 at packing gives status 1).

Worked example, group 130, output pixel (0,0) (x0 = 8, y0 = 4): frame 1 (d = 0,0) at sensor (8,4) is R = 1950;
frame 2 (d = 1,0) at (7,4) is G = 2049; frame 4 (d = 0,1) at (8,3) is G = 1957; frame 3 (d = 1,1) at (7,3) is
B = 1432. Output = (1950, floor(4006/2) = 2003, 1432). See the Test plan for more values.

### 5.3 Phase-detect (AF) rows and the green sum

The old engine contains a phase-detect-row correction for 4/16-frame blue samples (and an AF-row-aware pair
selection for 8/32 frames), driven by a per-sensor-row predicate. In this build the predicate is constant false
(no sensor row is an AF row), so:
- no output sample is ever corrected; the pre-halving green sum is kept by the old code only as an input to that
  dormant correction and has no effect on the output;
- pairs (8/32) always use floor((a + b)/2), for all three colours.
The new code must not implement any AF correction (it would change the output). The only visible remains are
the frame-order rule 5.1(7) and, for N = 4 and 16, an internal one-row (s = 1) or two-row (s = 2) output delay,
which does not affect bytes or progress (progress counts output rows written).

### 5.4 Output sample layout

Each output row is W pixels x 3 samples in the order R, G, B, pixel 0 first: 3W samples of 14 bits. They are
packed into a little-endian bit stream: sample j of the row occupies bits 14j .. 14j+13 of the row's bit
string, where bit b of the row is bit (b mod 8) of byte floor(b/8) (least significant bit first). Four samples
fill exactly 7 bytes; W is a multiple of 4. Row size in the file: row_bytes = 21 x W / 4 rounded up to a
multiple of 16 (zero padding at the row end). W = 6048: 31752 -> 31760. W = 12096: 63504 (no padding). Rows
follow each other with no gap; strip bytes = row_bytes x H.

---------------------------------------------------------------------------------------------------------

## 6. Output .NEFX file format

### 6.1 Overview

The output is frame 1's NEF re-laid-out, with edited tags, a new 3-channel RAW strip and a 640 x 424 preview map.
Every byte comes from frame 1 or from the rules below; nothing from frames 2..N except through the merged
samples. Structures are emitted in a fixed order; every out-of-line value is placed on a 16-byte boundary; every
gap is filled with zero bytes; IFD entries are sorted by tag; every next-IFD pointer is 0. The final positions
of all items are determined by a first layout pass (computing sizes and positions without writing) and then
written in a second pass with identical positions.

Byte order: the output is always little-endian ("II"). Frame 1 must be little-endian (checked by the probe).

### 6.2 Reading frame 1's structure

Parse these IFDs of frame 1 (entry count n: 1 <= n, and n + 4 must not exceed the capacity given, else 9; type
0 or > 13 -> 8; value size count x type size larger than the file or an out-of-line value outside the file -> 8;
a tag twice in one IFD -> 8). Type sizes for 1..13: 1,1,2,4,8,1,1,2,4,8,4,8,4. Values of at most 4 bytes are
inline; larger ones are out-of-line at base + offset. Entries are kept sorted by tag (whatever their order in
the file). The source's next-IFD pointers are ignored.

| IFD | where | offset base | capacity (n + 4 <=) |
|---|---|---|---|
| IFD0 | u32 at file offset 4 | 0 | 64 |
| Exif | IFD0 tag 0x8769 (inline SHORT/LONG/IFD count 1, else 9) | 0 | 96 |
| GPS (optional) | IFD0 tag 0x8825 if present (inline, else 9) | 0 | 64 |
| MakerNote | Exif 0x927C: must be out-of-line, UNDEFINED, >= 18 bytes, first 18 bytes exactly 4E 69 6B 6F 6E 00 02 11 00 00 49 49 2A 00 08 00 00 00 (else 9); IFD at MN start + 18 | MN start + 10 ("MN base") | 160 |
| MN preview | MN tag 0x0011 (inline, count 1): IFD at MN base + value | MN base | 32 |
| SubIFD i | IFD0 0x014A: type LONG or IFD, count 1..8 (else 9); one inline offset, or an array of offsets | 0 | 40 |
| NEFInfo | tag 0xC7D5 of the RAW SubIFD: out-of-line, UNDEFINED, >= 20 bytes, first 18 bytes exactly 4E 69 6B 6F 6E 00 01 03 00 00 49 49 2A 00 08 00 00 00 (else 9); IFD at its start + 18; all its out-of-line values must lie inside the NEFInfo block (else 9) | NEFInfo start + 10 | 40 |

The RAW SubIFD is the first SubIFD whose 0x0106 is inline 32803 (none -> 9).
Preview JPEG: MN preview tags 0x0201 (offset, relative to MN base) and 0x0202 (length), both inline count 1
(else 9), lying inside the file (else 9).
Thumbnail: IFD0 0x0201 (absolute offset) and 0x0202 (length), inline count 1 (else 9), inside the file (else 9).

The output geometry must satisfy W multiple of 4, W >= 640, H >= 424, both <= 65535; strip bytes <= 0x7F000000
(else 1); N in {4,8,16,32} with matching s (else 13).

### 6.3 Edits

IFD0:
- 0x0131 Software (must exist with type ASCII, else 9): the original value with all trailing NUL bytes removed,
  then one NUL appended; count = that length (inline when <= 4 bytes); a trimmed text of more than 63 bytes ->
  9. Example: "Ver.02.01" + 4 NULs (count 13) becomes "Ver.02.01" + NUL (count 10).
- 0x8769, 0x8825 (when GPS was parsed), 0x0201 and, when there is one SubIFD, 0x014A get new positions (6.5).
  When 0x014A has 2..8 entries its out-of-line array is rewritten with the new SubIFD positions.

MakerNote IFD:
- remove tag 0x0058 and tag 0x0096 (if present);
- 0x0045 := type SHORT, count 4, values (0, 0, W, H) (replacing the original whatever its type);
- 0x0051 (must be out-of-line with >= 11 bytes and byte 10 = 3, else 9): byte 10 := 10 (0x0A);
- 0x0054 (out-of-line, >= 20 bytes, else 9): the signed 32-bit numerators at bytes 4 and 12 are multiplied by s
  (unchanged for s = 1);
- s = 2 only: 0x00B7 (out-of-line, >= 80 bytes, else 9): bytes 62..79 := 0;
- add 0x0E2D, UNDEFINED, count 16: "0100" 02 00 m m 00 00 00 00 00 00 00 00, where m = 1, 2, 3, 4 for N = 4,
  8, 16, 32;
- add 0x0E2E, UNDEFINED, count 16 + 640 x 424 x 6 = 1,628,176: a 16-byte head "0100", u32 16, u16 640,
  u16 424, bytes 03 0E 0E 0E, followed by the preview map (6.6);
- 0x0011 gets the new preview-IFD position (6.5).
- All other maker-note entries keep type, count and value bytes; out-of-line ones are copied verbatim.

NEFInfo IFD (CRC-16 below means CRC-16/CCITT-FALSE: polynomial 0x1021, initial value 0xFFFF, MSB-first, no
reflection, no final XOR, computed over all bytes of the value except its last two, stored little-endian in the
last two bytes):
- remove tags 0x0007 and 0x000F (if present);
- 0x0008 (out-of-line, >= 22 bytes, else 9): numerators at bytes 4 and 12 multiplied by s (as 0x0054), then the
  CRC-16 rewritten;
- 0x000B := UNDEFINED, count 14: "0100", u16 0, u16 0, u16 W, u16 H, CRC-16 of these 12 bytes;
- 0x000D (out-of-line, >= 7 bytes, byte 4 = 3, else 9): byte 4 := 10, CRC-16 rewritten.
(These CRCs match the camera's own: e.g. frame 1's original 0x0008 ends with A5 48 = CRC 0x48A5 of its first 22
bytes.)

RAW SubIFD (set or insert in tag order):
- 0x0100 := LONG 1 W; 0x0101 := LONG 1 H; 0x0102 := SHORT 3 (14, 14, 14) (out-of-line, 6 bytes);
  0x0106 := SHORT 1 value 2; 0x0115 := SHORT 1 value 3; 0x0116 := LONG 1 H; 0x0117 := LONG 1 strip bytes;
- 0x0111 gets the new strip position (6.5);
- every other entry is kept as it is (including 0x0103 = 34713, 0x828D, 0x828E, 0x011C, 0x9217, 0xC7D6).
- 0xC7D5 points to the rewritten NEFInfo block; its count = the new block length (6.4).

Every other IFD entry in every IFD is kept (type, count, inline value bytes); out-of-line values are copied
from frame 1 byte for byte.

### 6.4 Emission order and alignment

"Align" = append zero bytes until the length is a multiple of 16. "Write an IFD" = the 2-byte entry count, the
entries (12 bytes each, sorted by tag), a 4-byte zero next pointer, then for each out-of-line entry in tag
order: align, then its value. The value offset stored in an entry is (absolute position of the value - the
IFD's base). The order:

1. TIFF header 49 49 2A 00 08 00 00 00.
2. IFD0 at 8 with its values (in tag order; when SubIFDs > 1 the 0x014A array is one of these values).
3. Align; Exif IFD with its values. The MakerNote is one of these values (at 0x927C's place in tag order):
   align; the 18-byte maker-note head (4E 69 6B 6F 6E 00 02 11 00 00 49 49 2A 00 08 00 00 00); the MN IFD
   immediately (MN base = head position + 10, so the IFD is at MN base + 8); the MN values in tag order, the
   0x0E2E value being the 16-byte head and the 1,628,160-byte map (zeros at this point, see 6.6); align. The
   MakerNote's count in the Exif entry = its total length including this final alignment. Then the remaining
   Exif values (tags above 0x927C).
4. Align; the MN preview IFD (its offsets are relative to the MN base although it lies outside the maker note)
   with its values; align; the preview JPEG (copied); align.
5. If GPS was parsed: the GPS IFD with its values.
6. Align; the IFD0 thumbnail (copied).
7. For each SubIFD in index order: align; the SubIFD with its values. For the RAW SubIFD the NEFInfo block is the
   0xC7D5 value: align; the 18 head bytes copied from frame 1's NEFInfo; the NEFInfo IFD (base = block start +
   10); its values; align. The 0xC7D5 count = block length including this final alignment.
8. Align; the SubIFD data blocks (6.5) in ascending source-offset order (ties: lower SubIFD index first), each
   preceded by an align. The RAW strip must be the last block (else 9); it is not copied: the merged rows go
   there (row_bytes x H bytes). The file ends at the end of the strip.

### 6.5 Position fix-ups (inline pointer entries)

- IFD0 0x8769 = Exif IFD position; 0x8825 = GPS IFD position; 0x0201 = thumbnail position; 0x014A (single
  SubIFD) = that SubIFD's position (or the array, see 6.3).
- MN 0x0011 = preview IFD position - MN base.
- Preview 0x0201 = preview JPEG position - MN base (0x0202 unchanged).
- SubIFD data blocks: a SubIFD contributes a block when it has 0x0201 and an inline non-zero 0x0202 (block = a
  JPEG: offset 0x0201, length 0x0202), otherwise when it has 0x0111 and an inline non-zero 0x0117 (block = a
  strip: offset 0x0111, length 0x0117); the offset tag must be inline count 1 (else 9); a non-RAW block must lie
  inside the file (else 8). For the RAW SubIFD the length is the new strip bytes. The block's offset tag
  (0x0201 or 0x0111) is set to the block's new position. SubIFDs without a block keep their entries
  (e.g. 0x0111 = 0).
- No other inline value is changed (other offset-like tags are not rewritten).

### 6.6 Preview map (MakerNote 0x0E2E data)

640 x 424 cells, 3 u16 per cell (R, G, B), cells row-major (cell row i = 0..423, column j = 0..639), so the map
is at 0x0E2E value position + 16 and cell (i, j) channel c is at + 6 (640 i + j) + 2c.
Column edges xe_j = floor(j x W / 640) for j = 0..640; row edges ye_i = floor(i x H / 424) for i = 0..424.
Cell (i, j) covers output rows ye_i .. ye_{i+1}-1 and columns xe_j .. xe_{j+1}-1; its value per channel is
floor(sum of that channel's output samples over the cell / (number of rows x number of columns)).
The map is computed from the output samples exactly as packed. Because it is only known after the rows, the
header is first written with zeros there and the map region is overwritten later (8.3).

### 6.7 Worked example: the group 130 output (group 130, 4 frames, s = 1)

| item | output offset | size / count | from frame 1 (offset) |
|---|---|---|---|
| IFD0 | 8 | 22 entries | 8 |
| first IFD0 value (0x010F Make) | 288 | 18 | 280 |
| 0x0131 Software | 368 | count 10 | 328 (count 13) |
| 0x014A SubIFD array | 464 | 6 x LONG = 1879952, 1880096, 1881312, 1881456, 1881664, 1881872 | 404 |
| 0x02BC XMP | 544 | 34816 | 476 |
| Exif IFD | 35456 | 41 entries | 35368 |
| MakerNote | 36144 | count 1697264 | 36144 (count 203624) |
| MN IFD (MN base 36154) | 36162 | 84 entries | 36162 |
| first MN value (0x0004) | 37184 | 8 | 37176 |
| MN 0x0E2D | 105216 | 16: 30 31 30 30 02 00 01 01 00 x 8 | new |
| MN 0x0E2E head | 105232 | 16: 30 31 30 30 10 00 00 00 80 02 A8 01 03 0E 0E 0E | new |
| preview map | 105248 | 1628160 | computed |
| Exif 0x9286 (first value after the MN) | 1733408 | 44 | 35964 |
| MN preview IFD | 1733632 (0x0011 = 1697478) | 7 entries | 104988 |
| preview JPEG | 1733760 (0x0201 = 1697606) | 134671 | 105096 |
| GPS IFD | 1868432 | 1 entry | 239768 |
| thumbnail JPEG | 1868464 | 11486 | 239788 |
| SubIFD0 .. SubIFD5 | 1879952, 1880096 (RAW), 1881312, 1881456, 1881664, 1881872 | | 251274, 251392, 252620, 252740, 252932, 253124 |
| RAW 0x0102 (14,14,14) | 1880336 | 6 | new |
| NEFInfo block | 1880384 | count 928, IFD at 1880402, 13 entries | 251644 (count 976, 15 entries) |
| NEFInfo 0x000B | 1880896 | 30 31 30 30 00 00 00 00 A0 17 C0 0F A0 68 | |
| NEFInfo 0x000D | 1880928 | 30 31 30 30 0A 00 A4 81 | |
| SubIFD3 strip (384x256 RGB) | 1882080 | 98304 | 253440 |
| SubIFD2 JPEG | 1980384 | 1033918 | 351744 |
| SubIFD0 JPEG (full size) | 3014304 | 2160603 | 1385984 |
| RAW strip (0x0111 = 5174912, 0x0117 = 128056320) | 5174912 | 4032 rows x 31760 | |
| end of file | 133231232 | | |

The MN 0x0045 becomes 00 00 00 00 A0 17 C0 0F; 0x0051 byte 10 03 -> 0A; RAW IFD 0x0100/0x0101 = 6048/4032,
0x0106 = 2, 0x0115 = 3, 0x0116 = 4032. Group 120's output has the same layout rules; its RAW strip starts at
5207008, file size 133263328.

---------------------------------------------------------------------------------------------------------

## 7. Naming, writing, logs

### 7.1 Names

Engine-side the output of a group is "beside frame 1": take frame 1's path `A:\DCIM\<folder>\<stem>.NEF`
(length L; L >= 5 and L + 9 <= 128, else 2), replace the last 4 characters by "_MERGED.NEFX". All frame paths
and this name must consist of the drive "A:\" and components of the characters A-Z a-z 0-9 _ - . only, no
component empty or starting with '.', total < 128 characters (else 12); no two frame paths may be equal ignoring
case (else 2).

On the card this name is stored as `A:\FENESTRA\MERGED\<folder>_<stem>_MERGED.NEFX` (host path
`MERGED\<folder>_<stem>_MERGED.NEFX`, relative paths being below A:\FENESTRA). If that output is complete (both
it and `<it>.OK` exist with size > 0), try `..._MERGED_2.NEFX`, `_3`, ..., `_99` (the suffix goes before the
".NEFX"; no leading zeros) and take the first that is not complete; all complete -> 11. An existing incomplete
output (missing or empty .OK, or empty output) under the chosen name is simply overwritten.

### 7.2 Writing sequence for one group

1. Open and check frames 1..N in order (cancellation check and step text before each; 2.8, 3.2). In 16- and
   32-frame groups at most 12 input files may be open at once: keep frames 1..11 open and open/close the others
   per read (a re-opened file must still have its original size, else read error 6).
2. Build the geometry (3.1) and validate (5.1, rules 1-6); frame decoder sizes/CFA (3.2).
3. Choose the name (7.1).
4. Allocate work memory (8.2); frame-order rule 5.1(7); read frame 1's structure and prepare the layout
   (6.2-6.5). Any failure up to here: nothing has been written.
5. Create the output (`fxh_open(path, HOST_WRITE)`, which creates or truncates); failure -> 10.
6. Write the header region [0, RAW strip start) (map zeros included).
7. For each output row: check cancellation; merge; pack; write; fold into the map; patch finished map rows
   into the file; report progress.
8. Close the inputs (failure -> 6), close the output (failure -> 10).
9. Mark complete: write `<output>.OK` containing the 3 bytes "ok\n" (6F 6B 0A) with `fxh_save`; failure -> 10.
Any failure after step 5 (including cancellation): close everything and remove the partial output and its
.OK: delete each with `fxh_remove`; where deleting is refused, open it for writing (truncating it to empty)
instead; a missing file is fine. So no complete-looking output is left. Nothing is ever written below DCIM.

### 7.3 Job sequence and per-group errors

1. MERGED probe (8.6). 2. (`psm_core_run`) "状态: 开始". 3. Allocate the log buffer and the scan workspace;
failure -> 5 (no log). 4. Scan; failure -> status, log with the card lines and a " status <s> scan" line.
5. Targets (2.6). 6. Merge each target in order. A failed group does not stop the job unless its status is 7,
10, 5 or 16, or cancellation was requested; the job then stops. 7. Job status: 0 when every target was merged;
else 7 if cancellation was requested; else the first failing group's status. 8. Write PSMERGE.LOG and
PSMREAD.LOG, then the final status text. The time in "完成" is the job's elapsed milliseconds / 1000.

Memory retry per group: when a group fails with 5 before its output was created, retry the same group up to 3
more times with smaller per-frame read buffers (256 KiB, then 128 KiB, then 64 KiB, then 64 KiB), unless
cancellation was requested. No other failure is retried.

### 7.4 PSMERGE.LOG (A:\FENESTRA\PSMERGE.LOG)

Written once per job at the end (whatever the outcome, except the early returns listed in 1.4/2.7 and allocation
failure of the log itself). Content: the last part of the old log, then this job's lines. Keep at most the
last 65,536 bytes of the old file; if that cut away anything, also drop the partial first line (up to and
including the first "\n"); delete the old file; create the file again and write old part + new text with one
write starting at offset 0 (the camera's SD append path misplaces data written at odd offsets: never append
with small writes). This job's text is at most 65,535 bytes (truncate beyond). Lines end with "\n" only.
Numbers are decimal. Times in ms.

Required lines (formats as the old code wrote them; field order fixed):
- line 1: a free engine-identification text (old: `PS12 AF pixel shift merge`; recommended for the new code:
  something that identifies it, e.g. `psmerge cleanroom 1`).
- `mode newest` or `mode all` (the selected-frames job writes `mode all`).
- `clock_hz 1000`.
- per card: `card A folders <F> nef <n> ordinary <o> frames <f> other <x> refused <r>` [` status <s> first <path>`
  when r > 0] ` scan_ms <t>`; and `card B absent`. F counts the root plus each DCIM folder scanned; n = NEF
  candidates probed; o, f, x, r as in 2.3.
- on scan failure: ` status <s> scan` (leading space) and then the job line.
- `groups <g>`.
- per group, newest first: `group <i> <path of its lowest present frame> frames <present>/<N> start <start>
  id <id> time <time with ' ' replaced by '_', 19 chars> merged|unmerged` [` duplicate`]
  [` status <s>` | ` incomplete` when not mergeable for another reason].
- per target: `target <i>/<n> <frame-1 path> status <s>` [` output <engine output path>`] ` rows <rows written>`
  followed by timing keys (below). The old code wrote the engine-side path (e.g.
  `A:\DCIM\130NZ6_3\DSC_0001_MERGED.NEFX`); writing the real card path instead is allowed.
- last: `job status <s> merged <m>/<targets> ms <t>`.
Optional: `setup_attempt <a> target <i> status <s> ...` lines per memory attempt;
`allocation_failed stage <k> bytes <n>`; timing keys. Recommended timing keys on the target line (each
` <key> <value>`): `open_ms`, `rows_ms`, `finish_ms`, `merge_ms`, `decode_ms`, `pack_ms`, `read_ms`,
`write_ms`, `reads`, `read_kib`, `writes`, `write_kib`, `cache_kib`. The old line also had `memory_stage`,
`memory_bytes`, `af_ms`, `async`, `io_fallback`, `io_service_ms`, `input_wait_ms`, `output_wait_ms`,
`prefetch_slots`, `write_buffer_kib`, `prefetch_hits`, `prefetch_misses`, `queue_high`, `read_rows_ms`,
`write_rows_ms`, `reopens`; those are optional (several were always 0 on the Port).
The reference log `module_PSMERGE.LOG` shows the full old format.

### 7.5 PSMREAD.LOG (A:\FENESTRA\PSMREAD.LOG) - required

Rewritten (`fxh_save`) at the end of every job started by either run call, except the early returns of 1.4
(MERGED probe failed, count invalid, scan memory, no matching group). Two lines, each ending "\r\n":
1. `status <s>, merged <m>/<attempted>, groups <g>, <t> ms`
2. one of: `reads: block path, verified on <c> bytes` | `reads: block path on trial, agreed on <c> bytes` |
   `reads: small pieces, block read differed at byte <d> after agreeing on <c>` |
   `reads: small pieces (no block buffer)` (see 8.3). After writing it, release the bounce buffer and reset the
   read mode to "trial" for the next job.

---------------------------------------------------------------------------------------------------------

## 8. Cancellation, memory, I/O, timing, performance

### 8.1 Cancellation

At the start of each run call, record `fxh_presses(0)` and `fxh_presses(1)` (the press that started the job is
already counted). "Cancellation requested" becomes true, and stays true for the rest of the job, when
`fxh_stopping()` returns non-zero or either press counter differs from the recorded value. Check it: before
each NEF probe in the scan, before opening each frame of a group, at least once per output row (the old code
checked before each row and before each frame's contribution to a row), between groups, and at the end of the
job. When it is true the current group ends with 7 (partial output removed, 7.2) and the job ends with 7.

### 8.2 Memory

Allocate only with `psm_host_alloc(bytes, 0)` (pool 0; any other pool returns NULL on the Port) and release
everything with `psm_host_release` before the run call returns (except what `psm_core_init` keeps). Align
buffers to 64 bytes yourself where needed (allocate 64 extra bytes). Allocation failure gives status 5 and must
never crash. Do not allocate per row.

Old peak heap use on the PC harness for a 4-frame group: 2,805,336 bytes including the 73,728 bytes kept by
init (log 128 KiB, scan tables ~0.5 MB, job state including a 512 KiB output batch ~0.56 MB, read buffers
4 x 256 KiB, row and delay buffers ~0.25 MB, file-layout state ~0.14 MB, 64 KiB bounce buffer). Old peaks
computed from the same parts for the other counts: 8 frames ~3.7 MB, 16 frames ~6.3 MB, 32 frames ~10.0 MB
(the N x 256 KiB read buffers dominate). Requirement: the new peak must not exceed the old peak by more than
10 % for any frame count; the retry with smaller read buffers (7.3) must exist so that large groups still merge
on a fragmented heap.

### 8.3 Reads and writes (camera-proven rules)

Reads (all file reads, metadata and strips): on the real Z6III, a `fxh_read` that covers whole 512-byte sectors
DMAs into memory behind the CPU cache. Required read path:
- A 64 KiB bounce buffer, 64-byte aligned, allocated on first use in the job. A read of [off, off+n) is done in
  pieces: start at the sector boundary below off, length up to 64 KiB rounded up to a multiple of 512;
  before each `fxh_read` clean+invalidate the bounce buffer's cache lines (AArch64 `dc civac` per 64-byte line,
  then `dsb sy`); `fxh_seek` to the sector start, `fxh_read` into the bounce buffer, copy the wanted part out. If
  the read returns no more bytes than the skipped head, read that first sector part with small reads instead.
- "Small reads": `fxh_seek` to the offset, then `fxh_read` calls of at most 256 bytes each until done; a
  return <= 0 is a read error.
- Trial mode at the start of each job: before each bounce read fill the bounce buffer with 0x5A; after each
  block read, re-read the first min(n, 64 KiB) bytes of the request with small reads and compare. Count the
  compared bytes; at 262,144 compared bytes switch to "verified" mode (no more comparisons). On any difference
  switch to "small pieces" mode for the rest of the job (record the offset within the request of the 256-byte
  piece that differed) and redo that request with small reads. If the bounce buffer cannot be allocated, use
  small pieces from the start.
- Read large windows: the strip of each frame is consumed through a per-frame buffer of 256 KiB read at
  256 KiB-aligned file offsets (so each window costs four 64 KiB host reads). The old totals for group 130: 680
  reads, 117,553 KiB.

Writes: `fxh_seek` then `fxh_write` until all bytes are written (a return <= 0 is a write error). Every write
must start at a 16-byte-aligned offset (all structures above are 16-aligned) and should be large: batch output
in a 512 KiB buffer and write it when full or when the next write is not contiguous. Write the header region
first, then the rows in order; the map region is patched with positioned writes (old: every 16 finished map
rows = 61,440 bytes, at map position + 3840 x first row; any batched row data is written before such a patch).
Old totals for group 130: 302 writes, 131,698 KiB.

### 8.4 (see 7.5 for the read-mode report)

### 8.5 Clock

Milliseconds = CNTVCT_EL0 / (CNTFRQ_EL0 / 1000) (read both with `mrs`; 0 if the frequency reads 0; divide by 1
if CNTFRQ_EL0 / 1000 is 0), truncated to 32 bits. For host (PC) test builds, where `__aarch64__` is not
defined, use the PC test harness's clock instead.

### 8.6 MERGED probe

`fxh_save("MERGED\\PSMPROBE.TMP", "", 0)` must return 0, then `fxh_remove` it (result ignored). Failure ->
"状态: 请先建 FENESTRA\MERGED", status 10, nothing else written.

### 8.7 Speed target and required techniques

Reference (QEMU emulator, menu open, card with groups 120 and 130, group 130 newest): the old built-in engine's
job took 3617 ms (scan 236 ms; frames open 149 ms; rows 3164 ms, of which decode 1583, merge excluding decode
about 350, pack about 255, row writes 613, reads 755; finish 63 ms). The new code must complete the same job in
at most 1.3 x that (<= 4.7 s by the job line `ms` value, same build conditions) and the PC harness merge of one
4-frame group should stay within 1.3 x the old harness time (old: 0.36-0.38 s on the PC). Required techniques:
- Table-driven Huffman decoding: one table lookup on the next 12 (or more) stream bits that yields, for every
  symbol whose code plus payload fit, both the number of bits consumed and the signed difference; a slower
  general path only for the rest. Keep a 64-bit bit reservoir in registers, refill 32 bits at a time from the
  in-memory window, and check the 14-bit range once per row (OR of all samples) instead of per sample.
- No per-sample function calls, no per-byte host calls; all file access through the large windows of 8.3.
- Merge by walking each frame's lattice directly: per frame and output row compute the first output column and
  sensor column, step through columns with fixed colours per column parity, accumulate into a 16-bit row
  accumulator (it cannot overflow: R and B one 14-bit code, G two), halve G once at the end of the row.
- Pack with word operations (e.g. 32 samples into 7 64-bit words) into the output batch buffer directly, row
  buffers 8-byte aligned; fold each row into the 640 column sums with the precomputed column edges.
- Cooperative yields only as in 1.4 (every 8 rows when no status text is shown; every 16 listed files).
- 512 KiB write batches; keep input files open (up to 12); compile with -O2.

---------------------------------------------------------------------------------------------------------

## 9. Other requirements for identical output and behaviour

- All arithmetic in sections 4-6 is integer; no floating point is needed.
- The output's preview images (MN preview JPEG, IFD0 thumbnail, SubIFD JPEGs and the 384 x 256 strip) are
  frame 1's, copied byte for byte; there is no JPEG decoding and no new preview (the old engine contains an
  unused JPEG thumbnail decoder; do not add one).
- Only frame 1's metadata is copied; other frames contribute only RAW samples.
- Padding bytes (16-byte alignment, row ends) are zero.
- The engine never writes below DCIM; the input files are only opened for reading.
- One job at a time; state such as the cancellation flag, the read mode and the status-text timer is reset at
  the start of each job (read mode at the end, 7.5).
- The host truncates status texts at 95 bytes; all texts in 1.4 fit.

---------------------------------------------------------------------------------------------------------

## 10. Points that are not certain

- 8, 16 and 32-frame groups: rules derived from analysis only (pairing, scale 2 lattice, 0x00B7 clearing,
  numerator scaling, mode codes 2/3/4, the 12-handle rule). No reference file exists; the old engine's own
  note says NX Studio 1.11 opens such NEFX files, which could not be checked here.
- 2.2 status mapping on host read failures inside the probe: the old code reported the step's own status for most
  failures; a new implementation reporting 6 for a failed host read would differ only on a failing card.
- Exact old status for files of 2 GiB or more (2 at the re-open check vs 8 in the decoder); irrelevant for Z6III
  files (about 32 MB).

---------------------------------------------------------------------------------------------------------

## Test plan

Reference data: two real 4-frame groups from a Z6III (folders 130NZ6_3 and 120NZ6_3, DSC_0001..0004.NEF;
group 130 frame sha256 f44ca573..., df2ae9a6..., 2d657bb5..., fb6a107a...) and their outputs from the earlier
engine: group 130, 133,231,232 bytes, sha256 c2a163ca06cdb2331e83c579c0bd43a99d4ad17f4295ff4f142ba1772aa3b928;
group 120, 133,263,328 bytes, sha256 ddee1302bfe0ee24d3a5205f5e1d862267fa8185e03132e57fb3d2a4bb2d6b6d.
The PC harness (`pchost CARD_DIR newest|all|frames PATH...`; env `PSM_CANCEL_AFTER=n` cancels after n status
texts) maps card A to a folder holding DCIM\<folder> and FENESTRA\MERGED.

End-to-end tests (PC harness, card A = a folder):
1. card130, `newest`: status 0; texts 状态: 开始 / 合成中 1/1 A:130NZ6_3 0001 0% / ... 100% / 完成: 合成 1/1 组, 0 秒;
   `FENESTRA\MERGED\130NZ6_3_DSC_0001_MERGED.NEFX` with sha256 c2a163ca...; `.OK` = "ok\n".
2. card120, `newest`: 133,263,328 bytes, sha256 ddee1302...; RAW strip at 5,207,008.
3. Run `newest` again: status 18, "没有新的像素位移组", no new file. `all`: the same.
4. `frames` with the four 130 paths in any order and letter case: status 0, writes `..._MERGED_2.NEFX` (identical
   bytes) because the group is merged again. With 3 of the 4 paths: 2, "所选照片不是一组未合成的像素位移". With 0
   paths: 2, "所选照片不是一组像素位移".
5. Delete only the `.OK` of an output and run `newest`: the same name is written again (incomplete outputs do not
   count).
6. Empty DCIM folder, or no DCIM: 12, "出错 12, 见 PSMERGE.LOG", log ends `groups 0` / `job status 12 merged 0/0 ms <t>`.
7. No FENESTRA\MERGED folder: 10, "状态: 请先建 FENESTRA\MERGED", no logs.
8. Cancellation (`PSM_CANCEL_AFTER=2` with `frames`, or a press-counter change): 7, "已取消", no output and no .OK
   left, log target line `status 7`.
9. Both groups on one card, `all`: group 130 first (newer: 2026:12:15 12:17:50 vs 10:15:27), then 120.
10. Peak allocation and leak printed by pchost: peak within 8.2; leak = only what init keeps.

Intermediate values (computed independently from the files with the spec team's own decoder):
- Decoded samples of group 130 DSC_0001 (row, column -> value): (0,0) 1862; (0,1) 2154; (1,0) 2115; (1,1) 1483;
  (3,7) 1443; (3,8) 2197; (4,7) 2073; (4,8) 1950; (1000,2000) 1084; (2019,3031) 1473; (4039,6063) 1027.
  Row 0 sum 17,595,736; sum of all 6064 x 4040 samples 50,056,845,483.
- Other frames: DSC_0002 (4,7) = 2049; DSC_0003 (3,7) = 1432; DSC_0004 (3,8) = 1957.
- sha256 of all decoded samples of a frame written row-major as u16 little-endian (6064 x 4040 x 2 bytes):
  DSC_0001 33c934c0edf119e8006eec5fa5f54c7eb7b0dd1d0c1d58c8c7036fbfeb09dae5;
  DSC_0002 86f82ff7152d08549cf7a1c3a0e52408fbc37b21aef4f57d54b8aec990bebe41;
  DSC_0003 4dc1cfd651b0744ab0c33a28c016c18c404dfadd33d53895ac7823101639f735;
  DSC_0004 e61b383e5a5e7b730fa8d98e9049f0268cc9a502687ac774d4a3ac6c20994981.
- Group 130 geometry: D = (0,0), (2,0), (2,2), (0,2); W x H = 6048 x 4032; row_bytes 31760; strip 128,056,320.
- Output samples of the group 130 output (row, column -> R, G, B): (0,0) 1950, 2003, 1432; (0,1) 1961, 1986, 1498;
  (1,0) 2114, 2094, 1462; (1,1) 1951, 2098, 1607; (1000,2000) 1055, 1036, 1017; (2015,3023) 1431, 1855, 1473;
  (4031,6047) 999, 1062, 1038. First 16 strip bytes: 9e c7 f4 81 59 a4 1e c2 87 76 e1 79 d8 22 8a c5.
- Preview map of the group 130 output (cell row, column -> R, G, B): (0,0) 1942, 2056, 1492; (0,1) 1940, 2074, 1516;
  (211,319) 1655, 1733, 1319; (423,639) 1033, 1041, 1020.
- Structure offsets: table 6.7. A host test can compare the header region [0, 5174912) of its output with
  the group 130 output before running the rows.
