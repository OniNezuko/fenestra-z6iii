# Z6III C2.01 Item 51: native video menu slice and black-level fix

Status: C2.01 Port compiles and host tests pass; no QEMU, real camera,
recording, playback, or NLE validation has been run. 第二批 N-RAW Open Gate
与 ProRes 422 档位的实现和前像表见
[z63-item51-open-gate-prores.md](z63-item51-open-gate-prores.md)。

The C2-4 pixel-shift group-browser and FNX1 merge foundation is documented in
`docs/z63-item51-pixel-shift.md`.

## Master switch and native placement

`Settings > Fenestra` keeps diagnostics plus one `Features: Off/On` row.  The
master switch defaults **Off**.  While Off, the video page and all three
feature menu entries resolve to stock and every route passes the stock call
through unchanged.

While On:

- `Video recording > N-RAW quality` offers High / Fine / Normal / Basic.
- `Video recording > H.265 quality` offers 100 / 60 / 45 / 30 / 20 percent.
- `Video recording > Anamorphic desqueeze` offers Off and 1.25x through 2.00x.
- `Video recording > High ISO NR` reuses the stock row (item `0x3006`) and
  offers High / Normal / Low / Off for N-Log.
- `Video recording > Log type` is inserted after the desqueeze row and offers
  N-Log / S-Log3 / Log3G10.
- The stock `View Assist` row (page `0x193`, row 88, item `0x33d1`) opens
  an Off / On page (`0x700B`).
- `Custom Settings > Shooting/display > Stills black level` (page `0x193`, row 29, item `0x3487`) offers Off / On (`0x700C`).

The rows are inserted into a copy of the stock page
`group=2, page=0x10A` (`0xA02908F10`, descriptor `0xA028CAE10`).  The stock
45-row table is retained; row 9 and the inserted rows carry N-RAW quality,
H.265 quality, Desqueeze, and Log type.  The stock High ISO NR row keeps its
position and label and only its enter handlers change.  Page `0x193` keeps
the stock rows and event table until the View Assist feature is armed; only
row 88's enter handlers are replaced.  The three features have independent
`extension_gate` catalog entries (`item51.nlog_nr`, `item51.log_type`,
`item51.view_assist`) and item-state bits; the master Off path returns the
original page/descriptor/event tables and clears those bits and values.
Menu selection and the master switch are refused while a recording session
is busy.

The black-level row reuses the native Custom Settings page
`group=2, page=0x193` (`0xA0290C270`, descriptor `0xA028C1F40`, 97 rows) and
its hidden row 29 (`0x3487`) in the Shooting/display group. While the master
switch is On, the copied page shows the row with dynamic Off / On text and a
dedicated Off / On subpage (`0x7007`). Turning the master Off returns the
stock page and descriptor, hides the row, resets the stills opt-in to Off and
stops all injected sensor packets. Recent-settings registration for the
hidden stock row is suppressed while the row is projected.

## Feature behavior

- H.265 scales only row word 7 of the stock 36-byte target-bitrate row using
  integer truncation.  Tier 100 leaves the row unchanged; the 200/240p
  selector-key rate rule is retained.
- N-RAW maps the native-menu tiers to absolute budget factor indices
  `{Basic 0, Fine 1, Normal 7, High 2}`; 6K Open Gate High uses index 8 and
  falls back to index 1 when the stock `0x670E00` usable region is exceeded.
  The existing lease-based `z63.nraw.tier` mapping remains intact.
- Desqueeze changes only the rear output 0, class 1, full-width 1024x682
  movie window with stock rows 54..630.  The recorded frame is untouched.
  AF centre/height, touch rows (on stack copies), and lit AF points follow the
  shown window.  Photo live view, EVF, HDMI, Open Gate 3:2, playback and
  paused preview deliberately stay on the stock path.  The view mask is
  nudged only when the effective ratio changes.
- N-Log High ISO NR redirects the reason-115 tone read (`0x403B0394`) and the
  movie frame builder (`0x40F10F10`): with Fenestra active, N-Log exposes the
  stock NR row and writes the selected `0x40000301` level into frame
  `+0x5C0/+0x5BC` from the stock level getter (`0x40F0C1D8`) with the stock
  C2.01 TDNR table (`0x4427ABE8`).
- Log type writes the generalized H.265 Log cave and View Assist writes `0x06001862`.
- Black-level video fix follows the Fenestra master switch and Stills black level option (`81 28 30 08` / `81 28 30 01`).

## C5 single-point AF subject overlay

The C5 feature is registered as `af_subject_overlay` in the shared extension
gate.  While the master switch and the feature are enabled, a copy of the
stock photo subject-detection page (`group=2, page=0x92`, object
`0xA02906210`, descriptor `0xA028DA590`) keeps its seven original rows and
callbacks and appends row `0x7f88` (`单点 AF 主体叠加`).  That row opens
`0x7011` with Off / On / Back; both choices stay on the subpage so the current
selection is visible.  With the master switch Off, the native page lookup
returns the unmodified stock page and `0x7011` is hidden.

Disassembly of the stock C2.01 image established the settings and gates:
focus mode is `0x0600056C` (1 AF-S, 2 AF-C), AF-area mode is `0x0600056D`
(1 single-point, row `0x2CD2` control `0xBF7`), and subject category is
`0x0600058D` (0 Off, 1 Auto, 2 People, 3 Animal, 4 Vehicle, 5 Birds,
6 Airplanes).  Photo and video state gates `0x4047C9DC` / `0x404B0A14`
require focus mode 1 or 2 and call the shared state builder `0x40509BDC`.
The Port wraps the two call sites (`0x4047CA6C` / `0x404B0A9C`), keeps the
stock result untouched, records the AF-area and subject values through the
stock setting getter, and refreshes the fail-closed `afcg` gate.

The reused pure C99 `af_codec_gate_core` admits the overlay only for
`AF_SINGLE_POINT` with an exact codec/readout/geometry/fps/bit-depth profile,
temperature and per-rail budgets, fresh matching telemetry, and explicit
overlay capability.  The current C2.01 Port has no validated CEVA-to-OSD
telemetry provider, so the hook always supplies no telemetry and clears any
active plan instead of drawing a synthetic or fixed box.  Single-point AF
focus ownership, lens commands, and stock OSD output remain unchanged until
remains unchanged; the menu switch does not claim hardware acceptance.

## Photo Tools Slice

`host/z63_item51_preimages.py` pins the C2.01 photo-tools windows and instruction sites (`photo.*`).

`host/build_z63_card_port.py` validates the image, windows, site words,
targets, menu descriptor, N-RAW row/event table and factor table before
emitting `fx_z63_item51_preimages`.  The generated table is hashed by
`fx_card_port_preimage_check()` before `fx_card_port_install()` enters its
commit phase; any mismatch returns `FX_INTEGRITY` and no route word is
written.  Each route additionally retains the existing pre-write word check
and rollback path.  The C2.01 loader also enforces the image SHA-256.

Run:

```powershell
$env:FENESTRA_Z63_ORIGINAL = '<local-path><stock-image.bin>'
python tests/verify_item51_preimages.py --original $env:FENESTRA_Z63_ORIGINAL `
  --json build/item51-preimages.json
python -B -m unittest tests.test_z63_blacklevel tests.test_z63_item51 `
  tests.test_z63_fenestra_gate tests.test_z63_h265_quality tests.test_z63_services -v
```

## Still open

- No cold-boot persistence for the Fenestra master or native menu selections;
  they reset to the stock-safe defaults on reboot (including the stills
  black-level option).
- No real H.265 bitrate/file-size, N-RAW encoder/NLE, or AF/touch/lit-point
  screen-position check.  The native menu rows are visible regardless of the
  current movie file type.
- Open Gate Desqueeze, EVF/HDMI, playback, paused preview, QEMU interaction
  and all physical-camera checks remain pending.
remain unverified; the menu switch does not claim hardware acceptance.
- The photo-tools menu slice (`docs/z63-item51-photo-tools.md`) covers SDR
  HEIF/JPEG choice, the three still crop rows and RAW uncropped state; stock
  sensor geometry, HEIF encoder routing and full-FX NEF/XMP behavior remain
  pending and must not be treated as implemented.
