/* WaveX Mini / wavexradio.com: FAST UPDATE's updater (fup.h): it runs from RAM with the interrupts off, takes the new
 * system out of the external flash and puts it in the flash the radio runs from. Our own code; what the registers do is
 * written in driver/flash.c, driver/spi1.c, driver/st7735s.c and bsp/ac695n.h.
 *
 * Everything it needs is in its one sector: no other function may be called (the flash they are in is being written), no
 * variables (blob.ld checks). It writes sectors 0 to len / 4 KB of the system and nothing else (fl_ok).
 *
 * BLOB_HOST: the PC test (tests/host/fup_host.c) gives the registers as functions. */
#include "wavex/fup.h"
#include "bsp/ac695n.h"
#include "board.h"

#ifndef BLOB_HOST
#define SPI0_CON  REG32(0x001E1C00u)
#define SPI0_BAUD REG32(0x001E1C04u)
#define SPI0_BUF  REG32(0x001E1C08u)
#define SFC_CON   REG32(0x001F0200u)
#define SFC_BUSY  REG32(0x00101000u)
#define SPI1_CON  REG32(SPI1_BASE + 0x00u)
#define SPI1_BUF  REG32(SPI1_BASE + 0x08u)
#define UART_CON0 REG32(0x001E2100u)
#define UART_CON1 REG32(0x001E2104u)
#define OLD(a)    ((uint8_t *)(uintptr_t)(a))
#endif

#define BUF_A     OLD(0x18000u)          /* a sector as it goes into the flash (the running system's variables: gone) */
#define PAGE      0x100u
#define SECTORS(n) (((n) + FUP_SECTOR - 1u) / FUP_SECTOR)
#define NI        static __attribute__((noinline))

/* ------------------------------------------------------------------------------------------- small things */
static void wdt(void) { P33_Or(0x80, 0x40); }

NI void ms(uint32_t n)
{
	while (n--) {
		wdt();
		for (volatile uint32_t i = 0; i < 6000u; i++)   /* 24 to 48 MHz: a millisecond or more */
			;
	}
}

/* the CRC-32 over n bytes */
NI uint32_t crc32(uint32_t crc, const uint8_t *p, uint32_t n)
{
	while (n--) {
		crc ^= *p++;
		for (int i = 0; i < 8; i++)
			crc = crc >> 1 ^ (0xEDB88320u & (0u - (crc & 1u)));
	}
	return crc;
}

/* the flash's stored bytes are the code's, changed by a key that depends on the place (every 32 bytes) */
NI void crypt(uint32_t at, uint8_t *p, uint32_t n)
{
	uint32_t key = 0;

	for (uint32_t i = 0; i < n; i++) {
		if (!(i & 31u))
			key = (0xB50Fu ^ (at + i - 0x4000u) >> 2) & 0xFFFFu;
		p[i] ^= (uint8_t)key;
		key = (key << 1 ^ (key & 0x8000u ? 0x1021u : 0u)) & 0xFFFFu;
	}
}

/* ------------------------------------------------------------------------------------------- SPI1: the screen, the external flash
 * The hardware when the driver before us had it going (the core and the system both set it up and test it), else the pins. */
NI uint32_t s1(uint32_t out, uint32_t rx)
{
	uint32_t in = 0;

	if (SPI1_CON & 1u) {
		if (rx)
			SPI1_CON |= 0x1000u;
		else
			SPI1_CON &= ~0x1000u;
		SPI1_BUF = rx ? 0xFFu : out;
		for (uint32_t i = 400000u; i && !(SPI1_CON & 0x8000u); i--)
			;
		SPI1_CON |= 0x4000u;
		return SPI1_BUF & 0xFFu;
	}
	for (uint32_t bit = 0x80u; bit; bit >>= 1) {
		if (out & bit)
			GPIOB->OUT |= 1u << 1;
		else
			GPIOB->OUT &= ~(1u << 1);
		GPIOB->OUT |= 1u;
		in = in << 1 | (GPIOB->IN >> 2 & 1u);
		GPIOB->OUT &= ~1u;
	}
	return in;
}

NI void ext_read(uint32_t at, uint8_t *b, uint32_t n)
{
	GPIOB->OUT |= 1u << 5;               /* the screen doesn't listen */
	GPIOA->OUT &= ~(1u << 3);
	s1(0x03, 0);
	s1(at >> 16, 0);
	s1(at >> 8 & 0xFFu, 0);
	s1(at & 0xFFu, 0);
	while (n--)
		*b++ = (uint8_t)s1(0, 1);
	GPIOA->OUT |= 1u << 3;
}

/* ------------------------------------------------------------------------------------------- the screen */
NI void lcd_to(uint32_t data)            /* what comes next is data (1) or a command (0); its chip select low */
{
	uint8_t v = P33_Read(P33_PR_OUT);

	GPIOB->OUT |= 1u << 5;
	P33_Write(P33_PR_OUT, (uint8_t)(data ? v | 2u : v & ~2u));
	GPIOB->OUT &= ~(1u << 5);
}

NI void lcd(uint32_t data, const uint8_t *p, uint32_t n)   /* a command byte or its data */
{
	lcd_to(data);
	while (n--)
		s1(*p++, 0);
	GPIOB->OUT |= 1u << 5;
}

/* as driver/st7735s.c sets the panel up: length, command, data... (length 0: the end) */
static const uint8_t PANEL[] = {
	4, 0xB1, 0x05, 0x3A, 0x3A, 4, 0xB2, 0x05, 0x3A, 0x3A, 7, 0xB3, 0x05, 0x3A, 0x3A, 0x05, 0x3A, 0x3A, 2, 0xB4, 0x03,
	4, 0xC0, 0x62, 0x02, 0x04, 2, 0xC1, 0xC0, 3, 0xC2, 0x0D, 0x00, 3, 0xC3, 0x8D, 0x6A, 3, 0xC4, 0x8D, 0xEE, 2, 0xC5, 0x12,
	17, 0xE0, 0x03, 0x1B, 0x12, 0x11, 0x3F, 0x3A, 0x32, 0x34, 0x2F, 0x2B, 0x30, 0x3A, 0x00, 0x01, 0x02, 0x05,
	17, 0xE1, 0x03, 0x1B, 0x12, 0x11, 0x32, 0x2F, 0x2A, 0x2F, 0x2E, 0x2C, 0x35, 0x3F, 0x00, 0x00, 0x01, 0x05,
	2, 0xFC, 0x8C, 2, 0x36, 0xA8, 2, 0x3A, 0x05, 0 };

#include "fup_art.inc"                   /* ART[]: the words, one bit a point, ART_H rows; [1]: it failed (tools/mk_fup_art.py) */

NI void area(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
	uint8_t b[5];

	b[0] = 0x2A; b[1] = 0; b[2] = (uint8_t)(32u + x); b[3] = 0; b[4] = (uint8_t)(31u + x + w);
	lcd(0, b, 1); lcd(1, b + 1, 4);
	b[0] = 0x2B; b[2] = (uint8_t)y; b[4] = (uint8_t)(y + h - 1u);
	lcd(0, b, 1); lcd(1, b + 1, 4);
	b[0] = 0x2C;
	lcd(0, b, 1);
	lcd_to(1);
}

/* n points of one colour, the area's next (area() left the data coming, the chip select low) */
NI void fill(uint32_t c, uint32_t n)
{
	while (n--) {
		s1(c >> 8, 0);
		s1(c & 0xFFu, 0);
		if (!(n & 0x3FFu))
			wdt();
	}
}

NI void screen(uint32_t bad)
{
	uint8_t c = 0x11;
	const uint8_t *p = PANEL;

	GPIOB->OUT &= ~(1u << 7);            /* dark until it is drawn */
	P33_Write(P33_PR_DIR, P33_Read(P33_PR_DIR) & (uint8_t)~2u);
	SPI1_CON |= 0x4000u;                 /* no old "done" */
	GPIOB->OUT &= ~(1u << 4);
	GPIOB->DIR &= ~(1u << 4 | 1u << 7);
	ms(2);
	GPIOB->OUT |= 1u << 4;
	ms(60);
	lcd(0, &c, 1);
	ms(120);
	for (; *p; p += *p + 1u) {
		lcd(0, p + 1, 1);
		lcd(1, p + 2, *p - 1u);
	}
	area(0, 0, 128, 128);
	fill(0, 128u * 128u);
	area(0, ART_Y, 128, ART_H);
	for (uint32_t i = 0; i < 128u * ART_H; i++)
		fill(!(ART[bad][i >> 3] >> (7u - (i & 7u)) & 1u) ? 0 : i >= 128u * ART_ROW2 ? 0xFFFFu : bad ? 0xFAAAu : 0x2D7Fu, 1);
	if (!bad) {
		area(14, 86, 100, 8);
		fill(0x2124u, 800);
	}
	c = 0x29;
	lcd(0, &c, 1);
	GPIOB->OUT |= 1u << 7;
}

NI void bar(uint32_t from, uint32_t to)  /* points of 100 */
{
	if (to > from) {
		area(14 + from, 86, to - from, 8);
		fill(0x2D7Fu, (to - from) * 8u);
	}
}

/* ------------------------------------------------------------------------------------------- the flash the radio runs from */
NI uint32_t s0(uint32_t out, uint32_t rx)
{
	SPI0_CON |= 0x8u;
	if (rx)
		SPI0_CON |= 0x1000u;
	else
		SPI0_CON &= ~0x1000u;
	SPI0_BUF = rx ? 0xFFu : out;
	for (uint32_t i = 200000u; i && !(SPI0_CON & 0x8000u); i--)
		;
	SPI0_CON |= 0x4000u;
	out = SPI0_BUF & 0xFFu;
	SPI0_CON &= ~0x8u;
	return out;
}

static void cs(uint32_t high)
{
	if (high)
		GPIOA->OUT |= 1u << 13;
	else
		GPIOA->OUT &= ~(1u << 13);
}

NI void cmd(uint32_t c, uint32_t at)     /* at 0: none; the chip select stays low */
{
	cs(0);
	s0(c, 0);
	if (at) {
		s0(at >> 16, 0);
		s0(at >> 8 & 0xFFu, 0);
		s0(at & 0xFFu, 0);
	}
}

NI uint32_t status(uint32_t which)
{
	uint32_t v;

	cmd(which, 0);
	v = s0(0, 1);
	cs(1);
	return v;
}

NI void done(void)                       /* the end of a write: chip select up, then until it isn't busy (2 s at most) */
{
	cs(1);
	for (uint32_t i = 400000u; i && (status(0x05) & 1u); i--)
		if (!(i & 0xFFu))
			wdt();
}

static uint32_t fl_ok(uint32_t at) { return at >= FUP_FLASH(FUP_SYSTEM) && at < FUP_FLASH(FUP_END); }

NI void wren(void) { cmd(0x06, 0); cs(1); }

NI void prog(uint32_t at, const uint8_t *p, uint32_t n)   /* within a page */
{
	if (!fl_ok(at))
		return;
	wren();
	cmd(0x02, at);
	while (n--)
		s0(*p++, 0);
	done();
}

NI uint32_t differs(uint32_t at, const uint8_t *p, uint32_t n)
{
	uint32_t d = 0;

	cmd(0x03, at);
	while (n--)
		d |= s0(0, 1) ^ *p++;
	cs(1);
	return d;
}

/* a sector as it has to be (p: its stored bytes): erased, written, read back, three tries. The first 4 bytes are written
 * last of all: in the system's first sector they are the word the core looks for, and until they are right the core
 * starts nothing. 0: done */
NI uint32_t sector(uint32_t at, const uint8_t *p)
{
	for (uint32_t t = 0; t < 3u; t++) {
		wdt();
		if (!differs(at, p, FUP_SECTOR))
			return 0;
		if (!fl_ok(at))
			break;
		wren();
		cmd(0x20, at);
		done();
		for (uint32_t o = FUP_SECTOR - PAGE; o; o -= PAGE)
			prog(at + o, p + o, PAGE);
		prog(at + 4u, p + 4, PAGE - 4u);
		prog(at, p, 4);
	}
	return 1;
}

NI void take_flash(void)                 /* from its controller, for good (driver/flash.c's fl_lock) */
{
	uint32_t a, b;

	for (uint32_t i = 200000u; i && !(SFC_BUSY & 0x20u); i--)
		;
	for (uint32_t i = 200000u; i && (SFC_CON & 0x80000000u); i--)
		;
	SFC_CON &= ~1u;
	if ((SPI0_BAUD & 0xFFu) < 7u)
		SPI0_BAUD = 7u;
	SPI0_CON |= 1u;
	cs(1);
	/* blocks that take no write (P25Q80: status 1 bits 2-6, status 2 bit 6): off until the next power-off */
	a = status(0x05);
	b = status(0x35);
	if (a != 0xFFu && b != 0xFFu && ((a & 0x7Cu) || (b & 0x40u))) {
		cmd(0x50, 0);
		cs(1);
		cmd(0x01, 0);
		s0(a & 0x80u, 0);
		s0(b & ~0x40u, 0);
		done();
	}
}

NI void restart(void)
{
	ms(50);
	P33_Write(0xA0u, 0x10u);             /* the chip's own restart; should it not come, the watchdog's */
#ifndef BLOB_HOST
	for (;;)
		;
#endif
}

/* ------------------------------------------------------------------------------------------- the update */
void BLOB_Main(uint32_t resumed);
void BLOB_Main(uint32_t resumed)
{
	const FupJob *job = (const FupJob *)(const void *)OLD(FUP_RAM + FUP_JOB_AT);
	uint8_t *buf = BUF_A;
	uint32_t n = SECTORS(job->len), crc = 0xFFFFFFFFu, bad = 0, shown = 0;
	const uint32_t base = FUP_FLASH(FUP_SYSTEM);

	UART_CON0 = 0;                       /* its receiver writes RAM by itself */
	UART_CON1 = 0;
	wdt();
	screen(0);
	/* what waits must be whole: it was when the session ended, but this may be another power-on */
	bad = job->magic != FUP_JOB || job->check != (FUP_JOB ^ job->len ^ job->crc ^ FUP_JOB_KEY) || !job->len || job->len > FUP_MAX;
	for (uint32_t s = 0; s < n && !bad; s++) {
		uint32_t k = job->len - s * FUP_SECTOR;
		if (k > FUP_SECTOR)
			k = FUP_SECTOR;
		ext_read(FUP_At(s * FUP_SECTOR), buf, k);
		crc = crc32(crc, buf, k);
		wdt();
	}
	bad = bad || (crc ^ 0xFFFFFFFFu) != job->crc;
	take_flash();
	/* the flash is where and how this code thinks: the running system's (or this updater's) first 8 bytes */
	for (uint32_t i = 0; i < 32u; i++)
		buf[i] = OLD(FUP_RAM)[i];
	crypt(base, buf, 32);
	if (differs(base, buf, 8))
		bad |= 2u;
	if (bad) {
		if (resumed && !(bad & 2u)) {    /* half a system and nothing to finish it with: the cable update mode, by the core */
			for (uint32_t i = 0; i < FUP_SECTOR; i++)
				buf[i] = 0xFF;
			sector(base, buf);
		}
		restart();                       /* from the running system: nothing has been changed */
		return;
	}
	/* from here on a power cut carries on at the next power-on */
	for (uint32_t i = 0; i < FUP_SECTOR; i++)
		buf[i] = OLD(FUP_RAM)[i];
	crypt(base, buf, FUP_SECTOR);
	bad = sector(base, buf);
	for (uint32_t s = n; s-- && !bad; ) {    /* the last first, sector 0 at the end */
		uint32_t at = s * FUP_SECTOR, to = (n - s) * 100u / n;
		ext_read(FUP_At(at), buf, FUP_SECTOR);
		for (uint32_t i = job->len - at; i < FUP_SECTOR; i++)
			buf[i] = 0xFF;               /* past its end: erased */
		crypt(base + at, buf, FUP_SECTOR);
		bad = sector(base + at, buf);
		bar(shown, to);
		shown = to;
	}
	if (bad) {
		screen(1);                       /* red: switched off and on it tries again; else PTT-A + the FM key */
		ms(8000);
	}
	restart();
}
