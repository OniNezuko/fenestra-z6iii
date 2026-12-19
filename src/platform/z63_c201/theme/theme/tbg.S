/* Menu background picture: the handlers' entry points. SPDX-License-Identifier: MPL-2.0.
 *
 * The first instruction of each hooked spot becomes a branch here; each entry does its part, then runs the
 * replaced instruction and goes back. Nothing happens unless the theme in use has a picture: the state's
 * table word must be the icon table in use, and that table's block a version-4 one (LIVE below).
 *   0x403310ec  the filled-box draw (x0 = the box element)            -> tb_box: the picture before the tab column;
 *                                                                        a whole-screen box ends the menu
 *   0x40336590  the erase-to-transparent, after its unlock (x20 = the  -> tb_erase: the picture back into it
 *               rectangle, x19 = the surface size, [sp+0x2c] = w, h)
 *   0x4032c7a0, 0x4032c7f0  "bl 0x40339c10" (colour type w0, number w2) in the tab tiles' draw
 *                                                                     -> tb_tile1/2: palette 0 -> the theme's
 */
#include "tbg.h"

    .macro  LIVE no                     // x16 = the state words; to \no unless a picture is in use
    ldr     x16, st_rw
    ldr     x17, [x16, #TS_TBL]
    cbz     x17, \no
    ldr     x15, tbl_var
    ldr     x15, [x15]
    cmp     x15, x17
    b.ne    \no
    ldur    w15, [x17, #-0x7c]          // the version word of the block holding that table
    cmp     w15, #4
    b.ne    \no
    .endm

    .macro  SAVE
    stp     x29, x30, [sp, #-0x60]!
    mov     x29, sp
    stp     x0, x1, [sp, #0x10]
    stp     x2, x3, [sp, #0x20]
    stp     x4, x5, [sp, #0x30]
    stp     x6, x7, [sp, #0x40]
    stp     x8, x18, [sp, #0x50]
    .endm

    .macro  RESTORE
    ldp     x8, x18, [sp, #0x50]
    ldp     x6, x7, [sp, #0x40]
    ldp     x4, x5, [sp, #0x30]
    ldp     x2, x3, [sp, #0x20]
    ldp     x0, x1, [sp, #0x10]
    ldp     x29, x30, [sp], #0x60
    .endm

    .section .entry, "ax"
    .globl  tb_box
tb_box:
    LIVE    2f
    SAVE
    bl      tb_box_c
    mov     w16, w0
    RESTORE
    cbz     w16, 1f
    mov     w0, #1                      // what the box draw returns when it is done
    ret
2:  ldr     w17, [x16, #TS_WIPE]        // no picture in use: is a black screen owed after one was shown?
    cbz     w17, 1f
    SAVE
    bl      tb_wipe_c
    RESTORE
1:  sub     sp, sp, #0x40
    b       BOX_NEXT

    .globl  tb_erase
tb_erase:
    LIVE    1f
    ldr     w17, [x16, #TS_ACTIVE]
    cbz     w17, 1f
    SAVE
    mov     x0, x20
    mov     x1, x19
    ldr     w2, [sp, #0x60 + 0x2c]
    bl      tb_erase_c
    RESTORE
1:  ldp     x20, x19, [sp, #0x30]
    b       ERASE_NEXT

    .globl  tb_tile1
tb_tile1:
    ldr     x30, ret1
    b       2f
    .globl  tb_tile2
tb_tile2:
    ldr     x30, ret2
2:  cbnz    w0, 9f
    cbnz    w2, 9f
    LIVE    9f
    ldr     w17, [x16, #TS_ACTIVE]
    cbz     w17, 9f
    ldr     w17, [x16, #TS_TILEIDX]
    cbz     w17, 9f
    mov     w2, w17
9:  b       PALRES

    .balign 8
st_rw:      .quad   TBG_ST_RW
tbl_var:    .quad   0xa0305f8c0         // the icon table's address, a variable
ret1:       .quad   0x4032c7a4
ret2:       .quad   0x4032c7f4
