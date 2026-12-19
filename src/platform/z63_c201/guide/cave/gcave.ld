/* Handheld guide: the code cave. Entry points first, then the C handlers and their constants. */
SMP_NEXT  = 0x40e9dc08;
ENQ_NEXT  = 0x40e9eef4;
FLIP_NEXT = 0x402b39c8;
FOFF_NEXT = 0x402dd76c;
FON_NEXT  = 0x402de9dc;
SETA_NEXT = 0x402da670;
STRT_NEXT = 0x402da024;
MUTE_NEXT = 0x402dd660;
BLK_NEXT  = 0x402dc1f8;
STOP_NEXT = 0x402b092c;
BEGIN_NEXT = 0x402b0818;
SECTIONS {
  . = 0x417e0040;
  .cave : { *(.entry) *(.text .text.*) *(.rodata .rodata.*) . = ALIGN(4); gcave_end = .; }
  .data : { *(.data .data.*) }
  .bss : { *(.bss .bss.* COMMON) }
  ASSERT(SIZEOF(.data) == 0 && SIZEOF(.bss) == 0, "the cave has no data of its own")
  ASSERT(gcave_end <= 0x417e8000, "the cave stays below the state page")
  /DISCARD/ : { *(.comment) *(.eh_frame) *(.note*) *(.ARM.attributes) }
}
