/* WaveX Mini / wavexradio.com: the system's linker script. Adapted from Open UV-5R Mini's src/firmware.ld (their
 * memory layout, used under their licence, LICENSE-open-uv5r.md), without their app modules.
 *
 * flash: the system's part of the app slot, 0x01E06000-0x01E52000; it starts with the 64-byte header Open UV-5R Mini's
 *   core checks (module/map.h SysHead_t: "OUS1", layout 4, the kind, entry, end, api, build name), our update-mode
 *   marker at +0x40, code from +0x80.
 * ramx: RAM code (the flash drivers) copied to RAM 0x1000 by start.S and run at 0x02001000.
 * ram: .data and .bss at 0x14000..0x22000; the main stack is at 0xD910 (start.S), the interrupt stack in .bss.
 * ram2: 0x22000..0x2A8F0 (not cleared at start): the FM radio's heap, DAC buffer and sample buffer (Open UV-5R Mini's
 *   fm_glue.c / fmrx.c, JieLi's .fm_mem), as in Open UV-5R Mini's layout. keep: 16 bytes that survive a restart.
 * flash2 (0.2.0): 0x01E52000-0x01E77000, the rest of the app slot (Open UV-5R Mini's app modules are there; WaveX has
 *   none): our big constants (.rodata.assets*, .rodata.voice*, .flash2*). It starts with a mark and the build's number, and
 *   main.c checks both before anything uses it. The header's `end` stays the system part's own (the core checks it).
 * Bluetooth (0.2.0, Open UV-5R Mini's layer on JieLi's controller): its variables and heap are in btram while it is on;
 *   the screen's frame lives there while it is off and moves to ram2 (.ram2.frame2) while it is on: the FM radio's
 *   memory, so the FM radio and Bluetooth are never on together.
 * btram: 0x3000..0xC000, low RAM free under this firmware (Open UV-5R Mini's notes: stock's RAM code ran there, theirs
 *   keeps its Bluetooth there): the screen's frame (gfx.c, 32 KB, not cleared at start) or Bluetooth. The main stack
 *   has 0xC000..0xD910 (start.S puts it at 0xD910, growing down).
 * JieLi's FM and DAC libraries bring sections of their own names: their FM interrupt and demodulator (.fm_code) run
 *   from RAM as Open UV-5R Mini's and stock's do, their variables go with .bss.
 * The mask ROM's variables are at 0x2BDC0..0x2BEEC and the interrupt vectors at 0x2BF00: never touched here. */
ENTRY(_start)
boot_info = 0xD920;
MEMORY {
  flash (rx) : ORIGIN = 0x01E06000, LENGTH = 0x4C000
  flash2 (r) : ORIGIN = 0x01E52000, LENGTH = 0x25000
  ramx (rx)  : ORIGIN = 0x02001000, LENGTH = 0x2000
  ram (rwx)  : ORIGIN = 0x00014000, LENGTH = 0xE000
  ram2 (rw)  : ORIGIN = 0x00022000, LENGTH = 0x88F0
  keep (rw)  : ORIGIN = 0x0002A8F0, LENGTH = 0x10
  btram (rw) : ORIGIN = 0x00003000, LENGTH = 0x9000
}
SECTIONS {
  .head : {
    LONG(0x3153554F) LONG(4) KEEP(*(.syshead.kind)) LONG(_start) LONG(__image_end) LONG(0) KEEP(*(.syshead.build))
    . = ADDR(.head) + 0x40; KEEP(*(.wxmark)) . = ADDR(.head) + 0x80; } > flash
  .entry : { KEEP(*(.entry)) } > flash
  /* JieLi's libraries' code and constants go with ours (their names as Open UV-5R Mini's firmware.ld takes them), except
   * .fm_code and .volatile_ram_code, which go to RAM below */
  /* 0.2.0: the big constants, before .text takes every .rodata */
  .flash2 : ALIGN(4) { __flash2_start = .; KEEP(*(.flash2.head)) *(.flash2*) *assets.o(.rodata*) *voicedata.o(.rodata*)
             /* whole apps that need no speed: code runs from here as from the first part (the same flash) */
             *wavex_pics.o(.text* .rodata*) *wavex_sstv.o(.text* .rodata*) *wavex_wxalert.o(.text* .rodata*)
             *wavex_wxsame.o(.text* .rodata*) *wavex_voice.o(.text* .rodata*) *wavex_fup.o(.text* .rodata*) *wavex_proglink.o(.text.look .text.pack_row)
             /* and the words of the screens that have the most */
             *wavex_docl.o(.rodata*) *wavex_doctor.o(.rodata*) *wavex_simple.o(.rodata*) *wavex_match*.o(.rodata*) *wavex_keys.o(.rodata*)
             *wavex_sos.o(.rodata*) *wavex_apps.o(.rodata*) *wavex_sat.o(.rodata*) *wavex_zone.o(.rodata*)
             *wavex_clock.o(.rodata*) *wavex_counter.o(.rodata*) *wavex_aprs.o(.rodata*) . = ALIGN(4);
             __flash2_end = .; } > flash2
  .text : { *(.text*) *(.rodata*) *(.*.text*) *(.[!fv]*_code*) *(.f[!m]*_code*) *(.vendor_manager_code*) *(.LOG_TAG_CONST*) *(.*.rodata*) *(.*_const*)
            *(.srodata*) . = ALIGN(4); } > flash
  .ramfunc : ALIGN(4) { __ramfunc_start = .; *(.ramfunc*) *(.fm_code*) *(.volatile_ram_code*) . = ALIGN(4);
             __ramfunc_end = .; } > ramx AT> flash
  __ramfunc_load = LOADADDR(.ramfunc);
  /* JieLi's Bluetooth controller: its own section names, as Open UV-5R Mini's firmware.ld takes them. Set up at every
   * Bluetooth start (bt_le.c), not at power-on */
  .btram_data : ALIGN(4) { __btram_data_start = .; *(.bt_rf_data*) *(.hci_controller_data*) *(.hci_interface_data*)
            *(.device_manager_data*) *(.vendor_manager_data*) *(.ble_*_data*) *(.classic_*_data*) *(.lmp_*_data*)
            . = ALIGN(4); __btram_data_end = .; } > btram AT> flash
  __btram_data_load = LOADADDR(.btram_data);
  .btram_bss (NOLOAD) : ALIGN(4) { __btram_bss_start = .; *(.btram.bss*) *(.bd_base*) *(.bredr_*bulk*) *(.bt_rf_bss*)
            *(.hci_controller_bss*) *(.hci_interface_bss*) *(.device_manager_bss*) *(.vendor_manager_bss*)
            *(.ble_*_bss*) *(.classic_*_bss*) *(.lmp_*_bss*) . = ALIGN(8); __btram_bss_end = .; } > btram
  acl_tx_pool = __btram_bss_end;  acl_tx_pool_end = __btram_bss_end;
  acl_rx_pool = __btram_bss_end;  acl_rx_pool_end = __btram_bss_end;
  tws_bulk_pool = __btram_bss_end; tws_bulk_pool_end = __btram_bss_end;
  tws_func_stub_begin = __btram_bss_end; tws_func_stub_end = __btram_bss_end;
  tws_sync_channel_begin = __btram_bss_end; tws_sync_channel_end = __btram_bss_end;
  __VERSION_BEGIN = __btram_bss_end;
  __btram_heap_start = __btram_bss_end;
  __btram_heap_end = ORIGIN(btram) + LENGTH(btram);
  /* the screen's frame while Bluetooth is off: the same RAM from its start (gfx.c) */
  __frame_low = ORIGIN(btram);
  .data : ALIGN(4) { __data_start = .; *(.data*) *(.*.data*) *(.sdata*) . = ALIGN(4); __data_end = .; } > ram AT> flash
  __data_load = LOADADDR(.data);
  __image_end = __data_load + SIZEOF(.data);
  .bss (NOLOAD) : ALIGN(4) { __bss_start = .; *(.bss*) *(.*.bss*) *(.sbss*) *(.audio_dac_data*) *(COMMON) . = ALIGN(4);
         __bss_end = .; } > ram
  /* what must outlive the FM radio first (the DAC's ring, the crash record, the rest mark), then the FM radio's own
   * memory: from __frame2 on the screen's frame while Bluetooth is on */
  .ram2 (NOLOAD) : ALIGN(8) { *(.ram2.dac*) *(.ram2.crash*) *(.ram2.rest*) *(.ram2.crumb*) . = ALIGN(8); __frame2 = .;
             *(.ram2.heap*) *(.ram2.rds*) *(.ram2*) *(.fm_mem*) __ram2_end = .; } > ram2
  ASSERT(__frame2 + 0x8000 <= ORIGIN(ram2) + LENGTH(ram2), "no room for the frame beside the DAC's ring")
  .keep (NOLOAD) : { KEEP(*(.keepram)) } > keep
  /DISCARD/ : { *(.comment) *(.note*) *(.llvm*) *(.eh_frame*) }
}
