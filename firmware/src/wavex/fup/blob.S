/* WaveX Mini / wavexradio.com: FAST UPDATE's sector: its header and its two entries (fup.h, blob.c). Our own code.
 * +0x00 the header the core checks, +0x40 the job, +0x80 what the core jumps to (in the flash): the whole sector to RAM,
 * then on in RAM; +0xC0 the entry in RAM, r0: 0 from the running system, 1 at power-on. */
	.section .head,"ax"
	.long 0x3153554F, 4, FUP_KIND, 0x01E06080, 0x01E07000, 0
	.ascii "WaveX update"
	.balign 64, 0
	.space 16, 0xFF
	.balign 64, 0
	.globl _start
_start:
	cli
	r1 = 0x01E06000
	r2 = 0x1000
	r3 = 0x2000
1:	r0 = [r1+0]
	[r2+0] = r0
	r1 = r1 + 4
	r2 = r2 + 4
	if (r2 < r3) goto 1b
	csync
	r0 = 1
	r1 = blob_run
	goto r1
	.balign 64, 0
	.globl blob_run
blob_run:
	sp = 0xD910
	call BLOB_Main
2:	goto 2b
