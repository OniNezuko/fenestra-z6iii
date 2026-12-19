/* Portrait video tag handler (Nikon Z6III C2.01), built into the Port from the
 * camera-tested vorient.wlm (z63-fenestra-plugins/vorient/cave.S). The Port
 * copies it to VO_CAVE + 0x40 at attach (video_orient.c); VO_CAVE..+0x40 holds
 * the run-time words:
 *   VO_CAVE+0x0c  u32  mode: 0 off, 1 90 CW, 2 90 CCW, 3 180
 *   VO_CAVE+0x10  u32  'FXV1' once the handler is in place
 * A single B over the first instruction of the tkhd matrix copy 0x40ce5b70
 * (sub sp,sp,#0x30) reaches vo_copy; it runs that instruction itself and
 * branches back to the second one (COPY_NEXT, set by the build).
 * Differences from the module: the page is 0x417fd000 (Port-owned; the module
 * used 0x41781000) and the magic word.
 * The three matrices are the standard tkhd rotations (ISO/IEC 14496-12 and the QuickTime file
 * format: a, b, c, d, tx, ty in 16.16, u, v, w in 2.30). */
        .equ VO_CAVE,     0x417fd000

        .section .cave, "ax"
        .globl vo_mats
vo_mats:        /* big-endian 16.16 tkhd matrices, w = 2^30 */
        .byte 0,0,0,0, 0,1,0,0, 0,0,0,0,  0xff,0xff,0,0, 0,0,0,0, 0,0,0,0,  0,0,0,0, 0,0,0,0, 0x40,0,0,0
        .byte 0,0,0,0, 0xff,0xff,0,0, 0,0,0,0,  0,1,0,0, 0,0,0,0, 0,0,0,0,  0,0,0,0, 0,0,0,0, 0x40,0,0,0
        .byte 0xff,0xff,0,0, 0,0,0,0, 0,0,0,0,  0,0,0,0, 0xff,0xff,0,0, 0,0,0,0,  0,0,0,0, 0,0,0,0, 0x40,0,0,0
        .balign 64

/* tkhd matrix copy entry: from the video track's tkhd site, copy the selected matrix instead */
        .globl vo_copy
vo_copy:
        mov  x16, #0x5c6c
        movk x16, #0x40ce, lsl #16
        cmp  x30, x16                   /* called from 0x40ce5c60 */
        b.ne 9f
        cmp  w2, #0x24
        b.ne 9f
        ldr  x16, [sp]
        mov  x17, #0x1600
        movk x17, #0x40cf, lsl #16
        cmp  x16, x17                   /* 0x40ce5c60 returns to the video tkhd site */
        b.ne 9f
        mov  x16, #0xd000
        movk x16, #0x417f, lsl #16      /* VO_CAVE */
        ldr  w17, [x16, #12]
        cbz  w17, 9f
        cmp  w17, #3
        b.hi 9f
        sub  w17, w17, #1
        mov  w9, #36
        mul  w9, w17, w9
        add  x16, x16, #0x40            /* vo_mats */
        add  x1, x16, x9
9:      sub  sp, sp, #0x30
        b    COPY_NEXT
        .balign 4

        .globl vo_cave_end
vo_cave_end:
