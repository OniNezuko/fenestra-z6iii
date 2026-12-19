/* Themes: the menu background handlers, linked where they run (never-loaded memory, page 0x416fd000). */
BOX_NEXT   = 0x403310f0;
ERASE_NEXT = 0x40336594;
PALRES     = 0x40339c10;
SECTIONS {
  . = 0x416fd040;
  .bgc : { *(.entry) *(.text .text.*) *(.rodata .rodata.*) . = ALIGN(4); tbg_end = .; }
  .data : { *(.data .data.*) }
  .bss : { *(.bss .bss.* COMMON) }
  ASSERT(SIZEOF(.data) == 0 && SIZEOF(.bss) == 0, "the handlers have no data of their own")
  ASSERT(. <= 0x416fde00, "the handlers stay below the state words")
  /DISCARD/ : { *(.comment) *(.eh_frame) *(.note*) *(.ARM.attributes) }
}
