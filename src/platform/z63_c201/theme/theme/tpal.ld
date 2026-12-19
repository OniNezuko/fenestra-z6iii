/* Themes: the palette stubs, linked where they run. */
PAL2_NEXT = 0x406c89e0;
SECTIONS {
  . = 0x416fe200;
  .pal : { *(.pal) . = ALIGN(4); }
  .data : { *(.data .data.*) }
  .bss : { *(.bss .bss.* COMMON) }
  ASSERT(SIZEOF(.data) == 0 && SIZEOF(.bss) == 0, "no data of their own")
  ASSERT(. <= 0x416fe400, "the stubs stay below the font registry")
  /DISCARD/ : { *(.comment) *(.eh_frame) *(.note*) *(.ARM.attributes) }
}
