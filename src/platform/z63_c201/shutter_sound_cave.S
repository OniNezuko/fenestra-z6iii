/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Built-in shutter sound handlers (Nikon Z6III C2.01), from the camera-tested
 * shutter.wlm (z6iii-shutter-sound, cave.S), which derives from GoldJohnKing's
 * z8shuttersound. host/build_z63_card_port.py links this file on its own at
 * CAVE + 0x40 and the Port copies the bytes into that kept cave page at attach,
 * then writes one B over the first instruction of each hooked function. The
 * handlers run there, not in the Port image: the audio driver calls them from
 * tasks that may not map the Port's memory.
 *   CAVE+0x00  u64  state block (audio pool), 0 until published
 *   CAVE+0x08  u32  1 once that pointer is valid (written after it)
 *   CAVE+0x10  u32  'FXS1' once the Port has installed everything
 * Sites (C2.01 EG): audio API 0x40e4043c (str x30,[sp,#-0x40]!), PCM submit
 * 0x40d28024 (sub sp,sp,#0x90). Each handler runs that instruction itself and
 * branches back to the second one; at a function entry x9..x17 are free.
 * Differences from the module: CAVE is 0x417fc000 (a page no module uses, so
 * an old shutter.wlm still on the card finds the sites taken and refuses) and
 * the unused video matrices in front of the handlers are gone. */
        .equ CAVE,        0x417fc000

        .section .cave, "ax"
/* audio API entry. Camera record 2026-12-11 (electronic shutter, single frame): every shot calls it twice
   from W1 (lr 0x40e40408) with w0 = 1 then 2, w1 = 1, x3 = the shutter engine callback, each followed by one
   PCM submission of 4800 bytes x 1 (25 ms). W2 (lr 0x40e405a4, w1 = 0) submitted 7680 x 1 on another
   shutter type. Camera record 2026-12-12: at 1/125 s the same engine makes ONE call from W1 with w0 = 0
   (9600 bytes x 1, the buffer right before sound 1's); at 1/40 and 1/60 s it was always 1 then 2. w0 is the
   sound index (W1 0x40e403dc reads w1 from a table by it). Arm with the phase for sounds 1 and 2, as a
   one-call shot (3) for any other sound the engine plays through W1, and from W2. */
        .globl shs_api
shs_api:
        movz x16, #0x417f, lsl #16      /* CAVE */
        movk x16, #0xc000
        ldr  w9, [x16, #8]
        cbz  w9, 9f
        ldr  x16, [x16]
        cbz  x16, 9f
        ldr  w9, [x16]                  /* the block must still be ours ("SND2") */
        mov  w10, #0x4e53
        movk w10, #0x3244, lsl #16
        cmp  w9, w10
        b.ne 9f
        ldr  w10, [x16, #48]            /* call recorder: 64 entries of 32 bytes from state+64 */
        add  w11, w10, #1
        str  w11, [x16, #48]
        and  w10, w10, #63
        mov  w11, #32
        mul  w10, w10, w11
        add  x10, x16, x10
        ldr  w11, [x16, #4]
        lsl  w11, w11, #8
        orr  w11, w11, #1               /* kind 1 | mode << 8 | armed << 16 */
        ldr  w12, [x16, #8]
        orr  w11, w11, w12, lsl #16
        str  w11, [x10, #64]
        str  w0, [x10, #68]
        str  w1, [x10, #72]
        mrs  x11, cntvct_el0
        str  w11, [x10, #76]            /* time stamp (low 32 bits of the counter) */
        str  x3, [x10, #80]
        str  x30, [x10, #88]
        ldr  w9, [x16, #4]              /* mode */
        cbz  w9, 9f
        mov  x17, #0x9678
        movk x17, #0x40f8, lsl #16
        cmp  x3, x17                    /* shutter engine completion callback */
        b.ne 9f
        mov  x17, #0x05a4
        movk x17, #0x40e4, lsl #16
        cmp  x30, x17                   /* from W2 */
        b.eq 5f
        mov  x17, #0x0408
        movk x17, #0x40e4, lsl #16
        cmp  x30, x17                   /* from W1 */
        b.ne 10f
        sub  w10, w0, #1
        cmp  w10, #1
        b.hi 7f                         /* not sound 1 or 2: a whole shutter sound in one call */
        str  w0, [x16, #8]              /* armed with the phase */
        b    6f
7:      mov  w10, #3
        str  w10, [x16, #8]
        /* Full length (modes 3 and 4): if the clip of an earlier shot still plays, cut it first, so each
           frame of a burst starts the clip again (user's choice 2026-12-19). Camera 2026-12-19: bursts at
           7 to 10 frames/s make one such call per frame; the player queues what it is given.
           The cut is message 0x04210032 to the sound task (0x40e407bc, sent by the shutter engine at
           0x40f89138/0x40f8922c). Its handler (0x40e43a1c, table 0x440b1488, every state) stops the audio
           driver and waits for it (0x40e42514, driver event 0x431d0016), sets the sound task idle and
           reports the end (0x04212005) to the last request's callback, as a sound that ended normally does
           (0x40e43c50). NOT 0x04210031 (0x40e40634): sent while idle it sets state 2, where every new sound
           is refused until a 0x32 comes; camera 2026-12-19 lost all shutter sounds that way.
           It goes through the same sender (0x40e41ec0) as the play request this function is about to send,
           so the sound task handles the cut first. */
        cmp  w9, #3
        b.lo 6f
        ldr  x14, [x16, #56]            /* when the last clip started, 0 before the first */
        cbz  x14, 6f
        mrs  x12, cntvct_el0
        sub  x12, x12, x14
        ldr  w14, [x16, #52]            /* bytes per second of the loaded clip */
        mul  x12, x12, x14
        mrs  x14, cntfrq_el0
        cbz  x14, 6f
        udiv x12, x12, x14              /* bytes played by now */
        ldr  w14, [x16, #24]            /* clip bytes */
        cmp  x12, x14
        b.hs 6f
        ldr  w10, [x16, #48]            /* mark this call's record: kind bit 24 = stop sent */
        sub  w10, w10, #1
        and  w10, w10, #63
        lsl  w10, w10, #5
        add  x10, x16, x10
        ldr  w11, [x10, #64]
        orr  w11, w11, #0x1000000
        str  w11, [x10, #64]
        stp  x0, x1, [sp, #-0x60]!
        stp  x2, x3, [sp, #0x10]
        stp  x4, x5, [sp, #0x20]
        stp  x6, x7, [sp, #0x30]
        stp  x16, x30, [sp, #0x40]
        mov  x17, #0x07bc
        movk x17, #0x40e4, lsl #16
        blr  x17                        /* 0x40e407bc: cut the sound that plays */
        ldp  x16, x30, [sp, #0x40]
        ldp  x6, x7, [sp, #0x30]
        ldp  x4, x5, [sp, #0x20]
        ldp  x2, x3, [sp, #0x10]
        ldp  x0, x1, [sp], #0x60
        b    6f
/* W3 (lr 0x40e40608): the shutter engine's continuous-shooting sound. Camera 2026-12-18: one call per
   burst (w0 = 0, w1 = 0, the engine passes 0x42 as W3's second argument) and one PCM submission of
   9600 bytes x 1 with w4 = 1, and the user heard the stock clicks through the whole burst. Arm it as a
   one-call shot: mode 1 hands over the clip's first 9600 bytes, modes 3 and 4 the whole clip. */
10:     mov  x17, #0x0608
        movk x17, #0x40e4, lsl #16
        cmp  x30, x17
        b.ne 9f
        mov  w10, #3
        str  w10, [x16, #8]
        b    6f
5:      cbnz w1, 9f
        mov  w10, #3                    /* a shot that makes one call only */
        str  w10, [x16, #8]
        cmp  w9, #2
        b.ne 6f
        ldr  w10, [x16, #24]
        lsr  w10, w10, #2
        mov  w11, #0xffff
        cmp  w10, w11
        cset w1, hi
        add  w1, w1, #1                 /* W2, full length: 1 or 2 chunks */
6:      ldr  w10, [x16, #28]
        add  w10, w10, #1
        str  w10, [x16, #28]
9:      str  x30, [sp, #-0x40]!
        b    API_NEXT

/* PCM submit entry: the first submission after arming plays the custom PCM.
   Same length (mode 1): phase 1 plays custom[0 .. n), phase 2 custom[n .. 2n), n = the stock byte count,
   so a clip of two stock lengths replaces the pair of clicks one for one (past the clip is silence).
   Full length (mode 2): phase 1 plays the whole clip as one submission, phase 2 plays silence from the
   zero tail of the buffer for the stock length. */
        .globl shs_pcm
shs_pcm:
        movz x16, #0x417f, lsl #16      /* CAVE */
        movk x16, #0xc000
        ldr  w9, [x16, #8]
        cbz  w9, 9f
        ldr  x16, [x16]
        cbz  x16, 9f
        ldr  w9, [x16]                  /* the block must still be ours ("SND2") */
        mov  w10, #0x4e53
        movk w10, #0x3244, lsl #16
        cmp  w9, w10
        b.ne 9f
        ldr  w10, [x16, #48]            /* call recorder */
        add  w11, w10, #1
        str  w11, [x16, #48]
        and  w10, w10, #63
        mov  w11, #32
        mul  w10, w10, w11
        add  x10, x16, x10
        ldr  w11, [x16, #4]
        lsl  w11, w11, #8
        orr  w11, w11, #2               /* kind 2 | mode << 8 | armed << 16 */
        ldr  w12, [x16, #8]
        orr  w11, w11, w12, lsl #16
        str  w11, [x10, #64]
        str  w1, [x10, #68]
        str  w2, [x10, #72]
        mrs  x11, cntvct_el0
        str  w11, [x10, #76]
        str  x0, [x10, #80]
        mov  w11, w3
        orr  x11, x11, x4, lsl #32
        str  x11, [x10, #88]            /* w3 | w4 << 32 */
        ldr  w9, [x16, #8]              /* armed phase */
        cbz  w9, 9f
        str  wzr, [x16, #8]
        str  w1, [x16, #36]
        str  w2, [x16, #40]
        ldr  x11, [x16, #16]            /* the PCM pointer must be the one we set: state + 0x840..0x87f */
        sub  x11, x11, x16
        sub  x11, x11, #0x840
        cmp  x11, #0x40
        b.hs 9f
        ldr  w11, [x16, #4]             /* mode */
        cbz  w11, 9f
        cmp  w9, #3                     /* one-call shot: the piece that carries the clip (shs_api has
                                           already cut a clip that still played) */
        b.ne 20f
        cmp  w11, #4
        cset w9, eq
        add  w9, w9, #1                 /* phase 2 in mode 4, else phase 1 */
20:     umull x10, w1, w2               /* stock bytes */
        ldr  w13, [x16, #12]            /* cap */
        cmp  w11, #2
        b.hs 2f
        sub  w12, w9, #1
        mul  x12, x12, x10              /* slice offset */
        add  x14, x12, x10
        cmp  x14, x13
        b.hi 3f
        ldr  x0, [x16, #16]
        add  x0, x0, x12
        b    4f
2:      cmp  w11, #4
        b.ne 21f
        cmp  w9, #2
        b.ne 6f                         /* mode 4, first call: silence */
        b    22f                        /* mode 4, second call: the whole clip */
21:     cmp  w9, #2
        b.eq 7f
22:     mrs  x12, cntvct_el0
        str  x12, [x16, #56]            /* when the clip started */
        ldr  w10, [x16, #24]            /* clip bytes */
        cbz  w10, 3f
        lsr  w11, w10, #2
        mov  w12, #0xffff
        cmp  w11, w12
        cset w2, hi
        add  w2, w2, #1
        udiv w1, w10, w2
        ldr  x0, [x16, #16]
        b    4f
7:      cmp  w11, #3
        b.eq 8f
6:      ldr  w12, [x16, #24]
        add  x14, x12, x10
        cmp  x14, x13                   /* zero tail long enough? */
        b.hi 3f
        sub  x14, x13, x10
        ldr  x0, [x16, #16]
        add  x0, x0, x14
4:      ldr  w10, [x16, #32]
        add  w10, w10, #1
        str  w10, [x16, #32]
        b    9f
3:      ldr  w10, [x16, #44]
        add  w10, w10, #1
        str  w10, [x16, #44]
9:      sub  sp, sp, #0x90
        b    PCM_NEXT
/* mode 3, phase 2: go on with the clip from where it is by now (for a player that replaces what is playing) */
8:      mrs  x12, cntvct_el0
        ldr  x14, [x16, #56]
        sub  x12, x12, x14              /* ticks since the clip started */
        ldr  w14, [x16, #52]            /* bytes per second of the loaded clip */
        mul  x12, x12, x14
        mrs  x14, cntfrq_el0
        cbz  x14, 6b
        udiv x12, x12, x14
        and  x12, x12, #0xfffffffffffffffc   /* bytes played, whole 4 bytes */
        ldr  w14, [x16, #24]            /* clip bytes */
        cmp  x12, x14
        b.hs 6b                         /* the clip is over: silence */
        sub  x14, x14, x12
        and  x14, x14, #0xfffffffffffffff8
        cbz  x14, 6b
        lsr  x11, x14, #2
        mov  w13, #0xffff
        cmp  x11, x13
        cset w2, hi
        add  w2, w2, #1
        udiv w1, w14, w2
        ldr  x0, [x16, #16]
        add  x0, x0, x12
        b    4b

        .globl cave_end
cave_end:
