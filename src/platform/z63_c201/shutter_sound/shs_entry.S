/* Shutter-sound handlers: entry stubs.
 *
 * Each hooked function's first instruction is replaced by a B to one of these.
 * The stub saves x0..x8 and x30 in an 80-byte frame (struct shs_frame in
 * shs.h), calls the C handler with x0 = frame, reloads x0..x8 and x30 from
 * the frame (the C side writes x[n] to change an argument), drops the frame,
 * runs the displaced instruction and branches to the resume address.
 * x19..x29 are callee-saved by the C code (AAPCS64); x18 is never used
 * (C is built with -ffixed-x18); x9..x17 and NZCV may change.
 */
#define FRAME 80

    .section .cave, "ax", %progbits

    .balign 4
    .global shs_api
    .type   shs_api, %function
shs_api:
    sub     sp, sp, #FRAME
    stp     x0, x1, [sp, #0]
    stp     x2, x3, [sp, #16]
    stp     x4, x5, [sp, #32]
    stp     x6, x7, [sp, #48]
    stp     x8, x30, [sp, #64]
    mov     x0, sp
    bl      shs_api_c
    ldp     x0, x1, [sp, #0]
    ldp     x2, x3, [sp, #16]
    ldp     x4, x5, [sp, #32]
    ldp     x6, x7, [sp, #48]
    ldp     x8, x30, [sp, #64]
    add     sp, sp, #FRAME
    str     x30, [sp, #-0x40]!          /* displaced from 0x40e4043c */
    b       API_NEXT
    .size   shs_api, . - shs_api

    .balign 4
    .global shs_pcm
    .type   shs_pcm, %function
shs_pcm:
    sub     sp, sp, #FRAME
    stp     x0, x1, [sp, #0]
    stp     x2, x3, [sp, #16]
    stp     x4, x5, [sp, #32]
    stp     x6, x7, [sp, #48]
    stp     x8, x30, [sp, #64]
    mov     x0, sp
    bl      shs_pcm_c
    ldp     x0, x1, [sp, #0]
    ldp     x2, x3, [sp, #16]
    ldp     x4, x5, [sp, #32]
    ldp     x6, x7, [sp, #48]
    ldp     x8, x30, [sp, #64]
    add     sp, sp, #FRAME
    sub     sp, sp, #0x90               /* displaced from 0x40d28024 */
    b       PCM_NEXT
    .size   shs_pcm, . - shs_pcm
