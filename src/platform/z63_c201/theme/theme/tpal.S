/* Themes: two small functions of the firmware read the colour palette straight from its read-only copy
 * (0x43aa8950) instead of through the palette variable (0xa0305f8d8) that everything else uses.
 * Their first instruction becomes a branch here, and these do the same through the variable, so a theme's
 * palette reaches them too. With the variable on the camera's own palette they give the same results.
 * Linked at 0x416fe200 (the theme page, after the icon handler). SPDX-License-Identifier: MPL-2.0.
 *   0x406c89ac  w0 = colour number -> w0 = colour
 *   0x406c89c4  w0 = colour number, w1 = opacity (0..255; above 255: as it is) -> w0 = colour, opacity applied
 */
    .section .pal, "ax"
    .globl  t_pal1
t_pal1:
    ldr     x8, pal_var
    ldr     x8, [x8]
    ldr     w0, [x8, w0, uxtw #2]
    ret
    .globl  t_pal2
t_pal2:
    ldr     x8, pal_var
    ldr     x8, [x8]
    cmp     w1, #0xff
    ldr     w0, [x8, w0, uxtw #2]
    b.hi    1f
    b       PAL2_NEXT                   // the firmware's own code goes on with the opacity
1:  ret
    .balign 8
pal_var:    .quad   0xa0305f8d8
    .globl  tpal_end
tpal_end:
