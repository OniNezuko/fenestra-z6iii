/* State of the handheld guide, shared by the handlers in the code cave and the menu program.
 * GPL-3.0-or-later.
 *
 * It lives in the part of the camera's memory that the firmware never loads (0x41670000..0x41800000),
 * so it stays ours for as long as the handlers do: across the power switch, until the battery comes out.
 * The handlers reach it through the writable address of the same memory (GSTATE_RW); the program
 * checks that the two addresses really are one before it installs anything. */
#ifndef GSTATE_H
#define GSTATE_H
#include <stdint.h>

#define GCAVE         0x417e0000ULL      /* +8 flag, +0x10 magic, code from +0x40 */
#define GCAVE_MAGIC_V 0x31454447u       /* 'GDE1' */
#define GSTATE_TEXT   0x417e8000ULL      /* the state page seen through the code mapping (read only) */
#define GSTATE_RW     0xa171e8000ULL     /* the same page, writable */
#define GSTATE_BYTES  4096u
#define GSTATE_MAGIC  0x31545347u       /* 'GST1' */
#define GLOG_MAX      128u

/* calibration: picture pixels per unit of the motion value per frame of 112.5 ms, times 1000.
   Measured on one camera at 120 mm, 1/125 s, pixel shift: two pans (2026-12-15). */
#define GK_X          2876
#define GK_Y          2118
#define GK_DIV        225000000L        /* 2 (trapezoid) * 112500 us * 1000 */
#define G_LIMIT_PX    640               /* the frame: picture pixels of drift from the first shot */
#define G_PX_PER_DOT  10                /* picture pixels per screen pixel */

struct glog { uint32_t t_us; int16_t pa, pb; int32_t x, y; };
struct gstate {
    uint32_t magic, on;
    uint32_t lock, dirty;
    uint64_t frq;                       /* timer ticks per second */
    uint64_t last_shot, last_intake, burst_t0, prev_t;
    uint32_t expect, shots, bursts, have_prev;
    int32_t prev_a, prev_b;
    int64_t sum_a, sum_b;
    int32_t img_x, img_y;               /* estimated picture shift from the first shot, pixels */
    int32_t max_x, max_y;               /* largest |shift| of this burst */
    int32_t dot_x, dot_y;               /* the dot, screen pixels from the frame's centre */
    uint64_t base;                      /* display unit registers, from the last layer switch */
    uint64_t drawn_buf;                 /* colour plane the guide was last drawn in */
    int32_t drawn_x, drawn_y;
    uint32_t flips, draws, refused, busy, intakes, cmds, why;
    uint32_t log_n, always, healed;     /* always: draw at every layer switch, reports or not (emulator test) */
    uint64_t ok_c[4], ok_a[4];          /* planes whose pages were checked writable */
    uint64_t covered_buf;               /* colour plane in which the firmware's own picture covers the guide's square (a menu): left alone */
    struct glog log[GLOG_MAX];
};
/* What the rear monitor's display unit is set to, noted when it changes and at fixed points of a burst.
   Lives in the same page behind the state, so "Save last burst" saves it too. */
#define GDIAG_OFF     0x900u
#define GDIAG_CHANGES 10u
#define GTRACE_PRE     4u
#define GTRACE_MUTE    6u
#define GTRACE_CPRE    8u
#define GTRACE_CMD     12u
#define GTRACE_IN      4u
#define GDIAG_BURSTS  10u
struct gdiag_e {
    uint32_t t_ms, cmds;               /* time since power on; exposures seen so far */
    uint32_t kind_shots;               /* low byte: 0 change, 1 first shot, 2 sixth shot, 3 after the burst,
                                          4 monitor-off call, 5 monitor-on call (drawn_lo = caller), 6 after a late switch-off, 7 set-up handler entered with a switch-off left out,
                                          8 after the output was un-blanked, 9 display-start handler entered with a switch-off left out; then shots << 8 */
    uint32_t draws, flips, refused_why, drawn_lo;
    uint32_t r1200, r100, r15cc, r2200, r2640, r2440, r2500;
    uint32_t r14cc, r2644;             /* output limits (0 while the firmware blanks the picture); the layer's window bits */
};
struct gdiag {
    uint32_t n_change, n_burst, seen, ended;
    uint32_t last[5];
    uint32_t keep;                     /* test: during a burst, do not let the firmware switch the rear monitor off */
    uint32_t skips, off_calls;         /* switch-offs held back; switch-off calls seen in all */
    uint32_t held, held_ms;            /* 1 while a held-back switch-off waits for its switch-on; when it was held back, then what the late switch-off's wait answered */
    uint32_t on_calls, on_skips;       /* switch-on calls seen; late switch-offs run before one */
    uint32_t from_any, spare;          /* emulator self test only: the switch-off may come from any caller; calls of the set-up handler */
    uint32_t starts, unmutes;          /* calls of the display-start handler; times the output was un-blanked */
    struct gdiag_e change[GDIAG_CHANGES], burst[GDIAG_BURSTS];
    /* For the long-exposure question. Each list: the last few entries before a burst's first exposure
       command (copied from a running list when it comes), then the first ones after it.
       Blanking calls (0x402dd65c): time in ms, then caller - 0x40000000 with the argument's bit 0 in bit 31.
       Stabiliser queue commands other than 0x1d: time in ms << 8 | command. */
    uint32_t mute_n, mute_post;        /* blanking calls in all; entries in mute_after */
    uint32_t mute_run[GTRACE_PRE][2], mute_before[GTRACE_PRE][2], mute_after[GTRACE_MUTE][2];
    uint32_t cmd_n, cmd_post;
    uint32_t cmd_run[GTRACE_CPRE], cmd_before[GTRACE_CPRE], cmd_after[GTRACE_CMD];
    /* One long exposure. The display task's handler 0x402dc1f4 blanks the screen for it (output limits and
       the panel's display-off command) and shows it again afterwards; the exposure has an exposure command
       at its start and one at its end (camera, 2026-12-16: 5 s, blank 19 ms after the first, shown again
       90 ms after the second). While it is blanked, every report is summed up like the shots of a burst. */
    uint64_t lx_logged, lx_t_end;
    uint32_t lx_blank, lx_end;         /* the handler was asked to blank and not yet to show; the end command came */
    uint32_t lx_reports, keep_lx;      /* reports summed; menu switch: leave the blanking out */
    uint32_t lx_skips, lx_calls;       /* blankings left out; calls of the handler */
    /* With the blanking left out the screen was still black (camera, 2026-12-16): 44 ms after the exposure
       command the display driver stops planes of the rear unit (0x402b0928, mask bit 0 = live view at +0x100,
       bit 1 = screen layer at +0x2100, bit 2 = +0x3100; each reads 3 running, 2 stopped) and starts them again
       when live view comes back (0x402b0814). In a pixel-shift burst, where the frame is seen, they keep
       running. So those stops are left out too, and run just before the firmware's start of the same planes.
       Calls for planes of the rear unit: time in ms << 3 | planes, then caller - 0x40000000 with the kind in
       bits 30-31 (0 stop, 1 stop left out, 2 start, 3 start after the late stop). */
    uint32_t in_held, in_holds;        /* planes whose stop is left out now; how many calls were */
    uint32_t in_n, lx_kept;            /* calls listed in all; this exposure's blanking was left out */
    uint32_t in_log[GTRACE_IN][2];
    /* Entries of one long exposure keep the sensor's position in place of the summed-up shift: x = left-right
       | up-down << 16, y = rotation | rotation's motion value << 16 (s16 each, newest of the report's five
       samples; about 95 units are one pixel). Every report is kept until the log is full. */
    uint32_t lx_pos;                   /* how many entries are of that kind (they follow the first one) */
    uint32_t exp_cmd[6];               /* the first exposure command's data after its 8-byte time */
};
_Static_assert(sizeof(struct gstate) <= GDIAG_OFF, "state ends before the display notes");
_Static_assert(GDIAG_OFF + sizeof(struct gdiag) <= GSTATE_BYTES - 64u, "display notes fit the page, last line left free");
/* The stabiliser chip's own running parameters (chip memory 0x000-0xaff, 0x180 per axis), reached with the
   firmware's service request (0x40e9b990: id 0xf040 reads chip memory, 0xf041 writes it). Nothing is
   written to the chip's flash: it loads the block again at its next start.
   During an exposure the chip pulls the sensor back to the centre: every step takes K/65536 of the
   distance away. With the three words below at 0, K is 0 in an exposure of the Normal kind, whatever the
   hand does. This page is separate from the state page, so turning the guide on again keeps the originals. */
#define GVR_TEXT      0x417e9000ULL
#define GVR_RW        0xa171e9000ULL
#define GVR_MAGIC     0x31525647u       /* 'GVR1' */
#define GVR_BLOCK     0xb00u
#define GVR_CHUNK     0x80u
#define GVR_AXIS      0x180u
#define GVR_FROM      0x12eu            /* axis 0: the words 0x12e..0x143 are written back as one piece */
#define GVR_LEN       22u
#define GPS_MAX       64u
struct gvr {
    uint32_t magic, hold;               /* hold: the words are 0 now (written and read back) */
    uint32_t ps, have;                  /* stabilise pixel-shift frames too; have: orig is filled */
    uint32_t pending, code, status, answers;   /* a request is on its way; what its callback got */
    uint32_t swaps, ps_swaps;           /* exposure commands sent on as Normal: from Sport, from pixel shift */
    uint32_t req[12];                   /* the service request */
    uint32_t cmd[10];                   /* the exposure command that is queued instead */
    uint32_t wish, seen_item, seen_word;      /* wish: hold was not switched off by hand; at the last exposure command: the pixel-shift setting (0 off, 2 on) and the command's first word */
    uint8_t orig[3][24], want[24];
    uint8_t buf[GVR_CHUNK], block[GVR_BLOCK];
    /* build 16, behind the fields of build 15 (a page that build left keeps its meaning) */
    uint32_t slow, slow_no;             /* slow: the drift filter's words are ours now; slow_no: switched off by hand */
    uint8_t want2[40];
    /* build 17 */
    uint32_t gain;                      /* the correction steps (command word 7) of the last stabilised single exposure; 0: none seen */
    uint32_t pos_n;                     /* the sensor's position during a pixel-shift burst: reports seen, the first GPS_MAX kept */
    struct { uint16_t ms; uint8_t shot, kind; int16_t x, y; } pos[GPS_MAX];      /* ms since the burst began; kind 1: exposure sent on as stabilised */
    /* build 24 */
    uint32_t af;                        /* the centre-return flag (GAF_AT) is ours now */
};
/* The exposure command's word 7: one byte per axis, how much of the motion the body corrects, 0x0f all of it.
   The firmware's pixel-shift path leaves it 0, and the chip multiplies the motion by it: with 0 it takes the
   command, enters its stabilising state and does not move the sensor (camera, 2026-12-17; the chip's own code
   on the PC does the same). Single exposures on this camera with the 24-120/4 carry 0x0f0f. */
#define GVR_GAIN      0x0f0fu
/* The chip's slow-drift filter (its function 0x2826b, 1 kHz, per axis): it takes the gyro's own offset for
   what is left of the motion under a low-pass, so a slow sway of the hand is learnt as offset and not
   corrected. Word 0x62 is the low-pass in mHz, 0x68 + 0x66 t + 0x64 t^2 the way down to it after a start
   (t in s), 0x46 the motion above which nothing is learnt (a pan). */
#define GVR2_FROM     0x46u
#define GVR2_LEN      36u               /* 0x46..0x69, one piece; only the five words change */
/* The chip's centre return in an exposure (build 24). Per axis its fast loop (0x1385c + axis * 0x26c) scales
   the sensor's target by +0x1d0 = +0x1d6 * +0x1d4 * +0x1da >> 12 (chip function 1cdd4, run with the 8 kHz
   loop 1bb7d); the target then goes through a low-pass to the sensor. +0x1d4 is 16, but 0 when the axis'
   motion state (+0x1ca, from the drift filter's 0x1491b) is 3, the camera state 0x11add is 0x60, 0x11b01 is
   0, 0x11aee is not 2 and bit 0 of block byte 0xaf1 is set: the target becomes 0 and the sensor glides back
   to the centre while the shutter is open. Camera 2026-12-17 (build 23, five-second exposures, hold and drift
   filter ours): state 3 and +0x1d0 = 0 for 1-3.5 s of each exposure, never in live view. With the bit clear
   +0x1d4 stays 16 in that state (bit 3 does the same when 0x11aee is 2; it is clear already). 0xaf1 is read
   by nothing else but the drift filter (bit 6) and a report to the camera. Written as the 2-byte word 0xaf0. */
#define GAF_AT        0xaf0u
#define GAF_LEN       2u
#define GAF_OWN       0x0100u           /* 0xaf0 = 0, 0xaf1 = 1: the camera's block (VRPAR8-14) */
#define GAF_OURS      0x0000u
#define GVR_PEEK_BOX  0x10f4u           /* chip memory: 1 and a 4-byte address (high byte first) ... */
#define GVR_PEEK      0x3000u           /* ... then a read from here comes from that address */
_Static_assert(sizeof(struct gvr) <= GSTATE_BYTES - 64u, "the chip page fits, last line left free");
/* The three words of a hold piece (GVR_FROM + axis * GVR_AXIS, GVR_LEN bytes) that set the pull to the centre in
   a Normal exposure: byte offsets 0, 6 and 20. Shared by the menu program and the keeper (build 21). */
static inline int gvr_hold_word(uint32_t i) { return (i & ~1u) == 0u || (i & ~1u) == 6u || (i & ~1u) == 20u; }
/* The five drift-filter words of an axis (0x46, 0x62, 0x64, 0x66, 0x68 from the axis' start): the chip's own
   values and ours (see guide_core.c, vr_slow). */
#define GVR2_N        5u
#define SLOW_LIMIT    1150
#define SLOW_CUT      60
#define SLOW_T2       86
#define SLOW_T1       (-345)
static inline uint32_t gvr2_at(uint32_t k) { return k == 0 ? 0x46u : 0x60u + 2u * k; }
static inline int32_t gvr2_word(uint32_t k, int ours)
{
    if (ours) return k == 0 ? SLOW_LIMIT : k == 1 ? SLOW_CUT : k == 2 ? SLOW_T2 : k == 3 ? SLOW_T1 : 400;
    return k == 0 ? 1400 : k == 1 ? 100 : k == 2 ? 100 : k == 3 ? -350 : 400;
}
/* Build 20: the recorder. In live view and during exposures the report handler (c_intake, the
   firmware's stabiliser task) reads a few places of the chip's memory, one request per report, and keeps
   them with a time: the chip's two gyro-zero estimates (plain 2826b at +0x44, refined from picture motion
   at +0x48, which the correction uses), its mode bytes, and the zero the fast loop really uses. It also
   keeps the motion data the camera sends the chip with every live-view frame (packet d0) and every
   exposure command. Requests go straight into the firmware's command queue (0x40e9eef0), as the task
   itself queues its 0x1d poll: the service wrapper 0x40e9b990 takes a lock the task already holds there.
   Only reads, and the chip's peek box (0x10f4) that the menu already used on the camera. */
#define GREC_TEXT     0x417ea000ULL
#define GREC_RW       0xa171ea000ULL
#define GREC_BYTES    0x10000u
#define GREC_MAGIC    0x33435247u       /* 'GRC3' (build 24: a sixth keeper piece; GRC2 = builds 21-23) */
#define GREC_HEAD     1024u
#define GREC_N        ((GREC_BYTES - GREC_HEAD) / 32u)
#define GREC_CYCLE    9u
struct grec_e { uint32_t t_ms; uint8_t kind, len; uint16_t seq; uint8_t d[24]; };
struct grec {
    uint32_t magic, on, hold_off;       /* hold_off: the menu program is open, no chip request from the handler */
    uint32_t n;                         /* entries written in all; entry i is at e[i % GREC_N] */
    uint32_t step, target, pending, got;    /* step 0 write the address, 1 its answer due, 2 read, 3 its answer due */
    uint32_t code, status, answers, sent, refused, timeouts, bad, intakes;
    uint32_t t_sent, t_cmd;             /* ms: last request, last exposure command */
    uint32_t req[12];                   /* the service request: 0x30 bytes */
    uint8_t buf[GVR_CHUNK];
    /* build 21 */
    uint32_t op;                        /* whose request is out: 0 the recorder, 1 the keeper */
    uint32_t why[8];                    /* reports by what came of them: menu open, answer due, chip page not ready, menu request out,
                                           task not running, queue longer than 8, within 60 ms of an exposure command, a request sent */
    uint32_t qmax;                      /* the longest queue seen when a request could go */
    uint32_t k_phase, k_piece, k_mode, k_n;     /* keeper: step, piece, the last check (0 none yet, 1 held, 2 the chip's own values, 3 neither), pieces to write */
    uint32_t k_checks, k_held, k_lost, k_unknown, k_heals, k_fail, k_fail_why, k_cfail;
    uint32_t k_t_check, k_t_held, k_t_lost, k_busy;     /* ms: last check, last check that found the hold, the loss, no writes before this */
    uint32_t k_guards, k_guard_n, k_guard_ans, k_guard_bad;
    uint32_t greq[12];                  /* the guard's request, copied by the queue */
    uint8_t kw[6][40];                  /* each piece as the keeper writes it: three hold pieces, two drift-filter pieces, the centre-return flag */
    /* build 23 */
    uint32_t st_seen[12];               /* reports by the task's state word (0..10, 11 = other) */
    uint32_t bad_code, bad_status, bad_at, bad_by[4];  /* the last answer that was not good; by whose: recorder write, read, keeper write, read */
    uint32_t t_rec, why_gap;            /* build 24: the last read started (ms); reports that waited for its 100 ms gap */
};
_Static_assert(sizeof(struct grec) <= GREC_HEAD, "recorder head");
_Static_assert(sizeof(struct grec_e) == 32u, "recorder entry");
#define VR_STATE_AT   0xa03d51f78ULL    /* the firmware's stabiliser task: 2 idle, 3 a queued command in flight (also 0x26),
                                           4 a service command (1-9, 0x19-0x1b) in flight; 1, 5-8 start-up commands, 9/10 failed.
                                           The firmware's own request path (0x40e9f0e0) queues reads and writes in 2 and 3 only. */
static inline int vr_state_ok(uint32_t s) { return s == 2u || s == 3u; }
#define VR_QREAD_AT   0xa03d51f48ULL    /* its command queue: read and write counts */
#define VR_QWRITE_AT  0xa03d51f4cULL
#define VR_D0_AT      0xa03d4ca00ULL    /* the last packet d0 (live-view motion), built by 0x40ea0498 */
/* Screen-design test (HOSHI 1.1 hand-off, 2026-12-17): whole-screen pictures of a proposed rear-monitor
   design, drawn on the screen layer in place of the firmware's own items at every layer switch while the
   guide is on. The pictures come from NLOADER/HOSHI.BIN (made on the PC by hoshi_tools/hpack.py) and are
   kept in never-loaded memory beside the others' areas (z63patch / Z63-Ultra up to 0x416f5100, Z63 Extras
   from 0x41780000): a control page, then the file as it is. Only the writable address is used. */
#define HOSHI_RW      0xa17100000ULL     /* = 0x41700000 seen through the code mapping */
#define HOSHI_BYTES   0x80000u
#define HOSHI_DATA    0x1000u            /* the file starts here */
#define HCTL_MAGIC    0x32544348u        /* 'HCT2' (live values; 'HCT1' = build 25) */
#define HFILE_MAGIC   0x32485348u        /* 'HSH2': backgrounds + glyphs + fields (hoshi_tools/hpack2.py) */
#define HFILE_VERSION 2u
#define HOSHI_SCENES  4u                 /* photo, video, rec, portrait (turned left; turned right = the same, 180 degrees) */
#define HOSHI_FIELDS  32u                /* at most, per scene */
#define HOSHI_LOG     0x70000u           /* the item-change log (struct hlog) starts here; the file must end before */
struct hctl {
    uint32_t magic, loaded;              /* loaded: 1 once the file's CRC was checked in memory */
    uint32_t scene;                      /* 0 off, 1 photo, 2 video, 3 rec, 4 portrait turned left, 5 turned right */
    uint32_t len, n, crc;                /* the file */
    uint32_t draws, refused, covered, moves, why;
    uint32_t t_draw, t_max;              /* timer ticks of the last whole drawing, and the longest */
    uint32_t refreshes;                  /* fields redrawn between layer switches */
    uint32_t no_lv;                      /* layer switches with live view stopped: left alone */
    uint64_t full_c[4], full_a[4];       /* planes whose every page was checked writable */
    /* live values (build 26) */
    uint32_t key[HOSHI_FIELDS];          /* what each field of the shown buffer shows (a value, or a sum) */
    uint32_t key_scene;                  /* the scene those keys belong to */
    uint32_t hist_ok, hist_reads, hist_bad;
    uint64_t hist_t;                     /* when the firmware's histogram was last read */
    uint8_t  hist[96];                   /* bar heights 0..57 */
};
/* Every settings item's value, watched from the report handler; changes (and shots) go to a ring. The menu
   program fills the list from the firmware's item tables (groups 0x440d9f28, items 0x440bf1f8, C2.01). */
#define HLOG_MAGIC    0x474f4c48u        /* 'HLOG' */
#define HLOG_ITEMS    4608u
#define HLOG_RING     2048u
#define HLOG_BASE     0xa03f00000ULL     /* every item lies within 2 MiB above (C2.01: 0xa03f09360..0xa0405a7bc) */
struct hlog_ent { uint16_t idx, kind; uint32_t value, t_ms; };     /* idx 0xffff: a shot */
struct hlog {
    uint32_t magic, n_items, next, seeded;   /* next: where the scan goes on; seeded: one whole pass done */
    uint32_t head, total, passes, spare;     /* ring: next slot, entries ever written */
    uint32_t list[HLOG_ITEMS];               /* offset from HLOG_BASE | bytes << 24 */
    uint32_t snap[HLOG_ITEMS];               /* last value seen */
    struct hlog_ent ring[HLOG_RING];
};
#endif
