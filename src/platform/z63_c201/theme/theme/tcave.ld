/* Icon themes: the handler, linked where it runs (never-loaded memory at 0x416fe000). */
DRAW_NEXT = 0x402f9354;
FW_LOCK   = 0x40d328b8;
FW_UNLOCK = 0x40d32864;
FW_FLUSH  = 0x402fa8b8;
TSTATE_RW = 0xa170fe800;
SECTIONS {
  . = 0x416fe040;
  .cave : { *(.entry) . = ALIGN(4); }
  .data : { *(.data .data.*) }
  .bss : { *(.bss .bss.* COMMON) }
  ASSERT(SIZEOF(.data) == 0 && SIZEOF(.bss) == 0, "the handler has no data of its own")
  ASSERT(. <= 0x416fe800, "the handler stays below the state words")
  /DISCARD/ : { *(.comment) *(.eh_frame) *(.note*) *(.ARM.attributes) }
}
