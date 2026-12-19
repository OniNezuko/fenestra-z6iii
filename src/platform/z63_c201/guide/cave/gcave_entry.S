/* Handheld guide: the three entry points in the code cave. GPL-3.0-or-later.
 *
 * Each firmware function below has its first instruction replaced by a branch to one of these. The
 * entry keeps every register the C code may change (x0-x18, x29, x30, the flags), calls the C handler,
 * puts them back, runs the replaced instruction and goes on in the firmware function.
 *
 *   0x40e9dc04  the VR task files a report from the stabiliser chip (x0 = the report record)
 *   0x40e9eef0  a command for the stabiliser chip is queued (w0 = command; 0x0b = one exposure)
 *   0x402b39c4  the display driver asks for a layer switch (x0 = display unit, w1 = layer set)
 *
 * Two more, which may also end the firmware function at once (the C handler answers 1):
 *   0x402dd768  the display task switches the rear monitor off (x0 = the request's object, may be 0)
 *   0x402de9d8  the display task switches the rear monitor on again (w0 = an argument)
 */
    .section .entry, "ax"
    .macro keep
    stp     x29, x30, [sp, #-0xc0]!
    stp     x0, x1, [sp, #0x10]
    stp     x2, x3, [sp, #0x20]
    stp     x4, x5, [sp, #0x30]
    stp     x6, x7, [sp, #0x40]
    stp     x8, x9, [sp, #0x50]
    stp     x10, x11, [sp, #0x60]
    stp     x12, x13, [sp, #0x70]
    stp     x14, x15, [sp, #0x80]
    stp     x16, x17, [sp, #0x90]
    mrs     x9, nzcv
    stp     x18, x9, [sp, #0xa0]
    mov     x29, sp
    .endm
    .macro back
    ldp     x18, x9, [sp, #0xa0]
    msr     nzcv, x9
    ldp     x16, x17, [sp, #0x90]
    ldp     x14, x15, [sp, #0x80]
    ldp     x12, x13, [sp, #0x70]
    ldp     x10, x11, [sp, #0x60]
    ldp     x8, x9, [sp, #0x50]
    ldp     x6, x7, [sp, #0x40]
    ldp     x4, x5, [sp, #0x30]
    ldp     x2, x3, [sp, #0x20]
    ldp     x0, x1, [sp, #0x10]
    ldp     x29, x30, [sp], #0xc0
    .endm

    .globl  h_smp
h_smp:
    keep
    bl      c_intake
    back
    mov     x8, #0x14b8                 /* the replaced instruction */
    b       SMP_NEXT

    .globl  h_enq
h_enq:
    keep
    and     w0, w0, #0xff
    bl      c_cmd
    str     x0, [sp, #0x20]             /* x2 of the caller: the data to queue */
    back
    str     x30, [sp, #-0x50]!          /* the replaced instruction */
    b       ENQ_NEXT

    .globl  h_flip
h_flip:
    keep
    bl      c_flip
    back
    ldr     x8, [x0, #8]                /* the replaced instruction */
    b       FLIP_NEXT

    /* called by the menu program's emulator-only self test: one exposure, as h_enq sees it */
    .globl  t_shot
t_shot:
    b       c_shot

    /* The display task is about to switch the rear monitor off. When the handler says so, the whole
       function is left out and the monitor stays exactly as it is. */
    .globl  h_foff
h_foff:
    keep
    mov     x1, x30
    bl      c_foff
    cbnz    w0, 1f
    back
    sub     sp, sp, #0x40               /* the replaced instruction */
    b       FOFF_NEXT
1:  back
    ret

    /* ... and on again. The handler may first run the switch-off that was left out (through t_foff
       below, which is the firmware function without this hook); the switch-on itself always runs. */
    .globl  h_fon
h_fon:
    keep
    mov     x1, x30
    bl      c_fon
    back
    str     x30, [sp, #-0x20]!          /* the replaced instruction */
    b       FON_NEXT

    /* The display task's "set the display up, then switch the monitor on" handler (0x402da66c), which a
       pixel-shift burst calls when it is over. A switch-off that was left out is run here, before the
       handler does anything, so that it finds the monitor as the stock sequence leaves it. */
    .globl  h_seta
h_seta:
    keep
    mov     x1, x30
    bl      c_seta
    back
    sub     sp, sp, #0x70               /* the replaced instruction */
    b       SETA_NEXT

    /* 0x402da020: the display task's handler that starts the displays after they were all switched off.
       A switch-off that was left out is run here, before the panel's power-up sequence. */
    .globl  h_strt
h_strt:
    keep
    mov     x1, x30
    bl      c_start
    back
    str     x30, [sp, #-0x30]!          /* the replaced instruction */
    b       STRT_NEXT

    /* 0x402dc1f4: the display task's handler that blanks the screen for an exposure and shows it again.
       When the C handler says so, the request is answered there and the handler is left out. */
    .globl  h_blk
h_blk:
    keep
    mov     x1, x30
    bl      c_blank
    cbnz    w0, 1f
    back
    str     x30, [sp, #-0x30]!          /* the replaced instruction */
    b       BLK_NEXT
1:  back
    mov     w0, #1                      /* what the handler returns */
    ret

    /* 0x402b0928: the display driver stops parts of a display unit (x0 = unit, w1 = which parts).
       The C handler answers the parts to stop, which goes on in w1. */
    .globl  h_stop
h_stop:
    keep
    mov     x2, x30
    bl      c_stop
    str     w0, [sp, #0x18]             /* the kept w1 */
    back
    str     x30, [sp, #-0x10]!          /* the replaced instruction */
    b       STOP_NEXT

    /* 0x402b0814: the display driver starts parts of a display unit (x0 = unit, w1 = which parts).
       The C handler may first run a stop that was left out (t_stop below). */
    .globl  h_begin
h_begin:
    keep
    mov     x2, x30
    bl      c_begin
    back
    str     x30, [sp, #-0x10]!          /* the replaced instruction */
    b       BEGIN_NEXT

    /* the driver's stop function itself, callable: void t_stop(uint64_t unit, uint32_t parts) */
    .globl  t_stop
t_stop:
    str     x30, [sp, #-0x10]!          /* its first instruction */
    b       STOP_NEXT

    /* 0x402dd65c: the firmware blanks or un-blanks the display output. Listed only. */
    .globl  h_mute
h_mute:
    keep
    mov     x1, x30
    bl      c_mute
    back
    sub     sp, sp, #0x40               /* the replaced instruction */
    b       MUTE_NEXT

    /* the firmware's monitor-off function itself, callable: void t_foff(uint64_t request_object) */
    .globl  t_foff
t_foff:
    sub     sp, sp, #0x40               /* its first instruction */
    b       FOFF_NEXT
