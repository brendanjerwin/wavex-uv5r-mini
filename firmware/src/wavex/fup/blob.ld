/* WaveX Mini / wavexradio.com: FAST UPDATE's sector (blob.S, blob.c), linked for RAM; it has no variables of its own */
ENTRY(_start)
MEMORY { ramx (rwx) : ORIGIN = 0x02001000, LENGTH = 0x1000 }
SECTIONS {
  .text : { KEEP(*(.head)) *(.text*) *(.rodata*) *(.srodata*) . = ALIGN(4); } > ramx
  .data : { *(.data*) *(.sdata*) } > ramx
  .bss : { *(.bss*) *(.sbss*) *(COMMON) } > ramx
  ASSERT(SIZEOF(.data) + SIZEOF(.bss) == 0, "the updater may have no variables")
  ASSERT(blob_run == 0x020010C0, "its entry in RAM moved")
  /DISCARD/ : { *(.comment) *(.note*) *(.llvm*) *(.eh_frame*) }
}
