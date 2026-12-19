/* Icon themes: the handler in the camera's icon-drawing function. SPDX-License-Identifier: MPL-2.0.
 *
 * 0x402f9350 draws one icon (w0 = icon number, x6 = its PNG). Its first instruction, sub sp, sp, #0x1b0,
 * is replaced by a branch to t_draw. When the theme program has asked for cache flushes (req != done in
 * the state words) and the icon table is not the camera's own, t_draw empties the cache of decoded icons
 * the way the firmware does when the cache is full (0x402fa8b8), under the cache's lock, and counts the
 * flush. Then the replaced instruction runs and the function goes on.
 * After a restart the firmware points the table at its own again; requests are then left alone.
 * The state words are reached through the writable address of the page (TSTATE_RW):
 *   +0 req      written by the program only (+2 per change of table)
 *   +4 done     written here only, under the lock, never past req
 *   +8 flushes  count, for the log
 */
    .section .entry, "ax"
    .globl  t_draw
t_draw:
    ldr     x16, st_rw
    ldp     w17, w15, [x16]             // req, done
    cmp     w17, w15
    b.ne    1f
0:  sub     sp, sp, #0x1b0
    b       DRAW_NEXT
1:  ldr     x15, tbl_var
    ldr     x15, [x15]
    ldr     x14, stock_tbl
    cmp     x15, x14
    b.eq    0b                          // the camera's own table: nothing of a theme to drop
    stp     x29, x30, [sp, #-0x60]!
    mov     x29, sp
    stp     x0, x1, [sp, #0x10]
    stp     x2, x3, [sp, #0x20]
    stp     x4, x5, [sp, #0x30]
    stp     x6, x7, [sp, #0x40]
    str     x8, [sp, #0x50]
    ldr     x0, cache_lock
    bl      FW_LOCK
    ldr     x16, st_rw                  // again, under the lock: another drawing may have done it
    ldp     w17, w15, [x16]
    cmp     w17, w15
    b.eq    2f
    bl      FW_FLUSH
    ldr     x16, st_rw
    ldp     w17, w15, [x16]
    add     w15, w15, #1
    str     w15, [x16, #4]
    ldr     w15, [x16, #8]
    add     w15, w15, #1
    str     w15, [x16, #8]
2:  ldr     x0, cache_lock
    bl      FW_UNLOCK
    ldr     x8, [sp, #0x50]
    ldp     x6, x7, [sp, #0x40]
    ldp     x4, x5, [sp, #0x30]
    ldp     x2, x3, [sp, #0x20]
    ldp     x0, x1, [sp, #0x10]
    ldp     x29, x30, [sp], #0x60
    b       0b
    .balign 8
st_rw:      .quad   TSTATE_RW
tbl_var:    .quad   0xa0305f8c0         // the icon table's address, a variable
stock_tbl:  .quad   0x43315698          // the camera's own table
cache_lock: .quad   0xa02fc1268         // the decoded-icon cache's lock
    .globl  tcave_end
tcave_end:
