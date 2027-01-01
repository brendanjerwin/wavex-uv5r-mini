/* WaveX Mini / wavexradio.com: FAST UPDATE, the running system's part (fup.h). Our own code. */
#include "wavex/wx.h"
#include "wavex/fup.h"
#include "driver/extflash.h"
#include "driver/spi1.h"
#include "driver/system.h"
#include "module/map.h"
#include "variant.h"
#ifdef __PI32V2__
#include "driver/crash.h"
#include "bsp/ac695n.h"
#endif

static FupJob s_job;
static bool   s_ready;

uint32_t FUP_Crc32(uint32_t crc, const uint8_t *p, uint32_t n)
{
	crc = ~crc;
	while (n--) {
		crc ^= *p++;
		for (int i = 0; i < 8; i++)
			crc = crc >> 1 ^ (0xEDB88320u & (0u - (crc & 1u)));
	}
	return ~crc;
}

static uint32_t w32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static void get(uint32_t off, uint8_t *b, uint32_t n)
{
	while (n) {                          /* a place's end is a sector's end */
		uint32_t k = FUP_SECTOR - (off & (FUP_SECTOR - 1u));
		if (k > n)
			k = n;
		EXTFLASH_Read(FUP_At(off), b, k);
		off += k;
		b += k;
		n -= k;
	}
}

static bool same(const uint8_t *a, const char *t, unsigned n)
{
	while (n--)
		if (*a++ != (uint8_t)*t++)
			return false;
	return true;
}

static uint32_t crc_of(uint32_t off, uint32_t n)
{
	uint8_t b[128];                      /* both are whole numbers of 32 bytes */
	uint32_t crc = 0;

	for (uint32_t o = 0; o < n; o += sizeof b) {
		uint32_t k = n - o < sizeof b ? n - o : sizeof b;
		get(off + o, b, k);
		crc = FUP_Crc32(crc, b, k);
		if (!(o & 0xFFFu))
			SYSTEM_WatchdogClear();
	}
	return crc;
}

bool FUP_Ready(void) { return s_ready; }

static bool check(uint32_t total)
{
	uint8_t b[128];
	uint32_t len;

	s_job.magic = 0;
	if (total < FUP_TOTAL(0x4D000u) || total > FUP_TOTAL(FUP_MAX))   /* it always has its second part, at +0x4C000 */
		return false;
	len = total - FUP_SECTOR - FUP_TAIL;
	get(total - FUP_TAIL, b, FUP_TAIL);
	if ((len & 31u) || w32(b) != FUP_TAIL_MAGIC || w32(b + 4) != len)
		return false;
	s_job.crc = w32(b + 8);
	if (crc_of(0, len) != s_job.crc || crc_of(len, FUP_SECTOR) != w32(b + 12))
		return false;
	/* the updater: its header is one the core takes, so it can carry on after a power cut */
	get(len, b, 32);
	if (w32(b) != SYS_MAGIC || w32(b + 4) != MAP_LAYOUT || w32(b + 8) != gVariantKind || w32(b + 12) != MAP_SYSTEM + 0x80u
	    || w32(b + 16) != MAP_SYSTEM + FUP_SECTOR)
		return false;
	/* what the core will look at (module/map.h SysHead_t), and what WaveX's own start does (main.c) */
	get(0, b, sizeof b);
	if (w32(b) != SYS_MAGIC || w32(b + 4) != MAP_LAYOUT || w32(b + 8) != gVariantKind || w32(b + 12) < MAP_SYSTEM + 0x80u
	    || w32(b + 12) >= MAP_SYSTEM_END || w32(b + 16) > MAP_SYSTEM_END || !same(b + 0x40, "WAVEX-UPDATE-MODE/1", 19))
		return false;
	get(MAP_SYSTEM_END - MAP_SYSTEM, b, 8);
	if (!same(b, "WX2FLASH", 8))
		return false;
	s_job.len = len;
	s_job.magic = FUP_JOB;
	s_job.check = FUP_JOB ^ len ^ s_job.crc ^ FUP_JOB_KEY;
	return true;
}

bool FUP_Begin(void)
{
	uint8_t b[16];

	s_ready = false;
	EXTFLASH_Read(FUP_MARK_AT, b, sizeof b);
	for (unsigned i = 0; i < sizeof b; i++)
		if (b[i] != 0xFF)
			return EXTFLASH_Erase4K(FUP_MARK_AT) == 0;
	return true;
}

bool FUP_Commit(uint32_t total)
{
	uint8_t b[12];
	const uint32_t w[3] = { FUP_MARK, total, FUP_MARK ^ total };

	if (!check(total) || !FUP_Begin())
		return false;
	for (unsigned i = 0; i < sizeof b; i++)
		b[i] = (uint8_t)(w[i / 4u] >> (8u * (i & 3u)));
	return s_ready = EXTFLASH_Program(FUP_MARK_AT, b, sizeof b) == 0;
}

void FUP_Boot(void)
{
	static const uint8_t used[4];
	uint8_t b[16];
	uint32_t total;

	SPI1_Init();
	EXTFLASH_Init();
	EXTFLASH_Read(FUP_MARK_AT, b, sizeof b);
	total = w32(b + 4);
	if (w32(b) != FUP_MARK || w32(b + 8) != (FUP_MARK ^ total) || w32(b + 12) != 0xFFFFFFFFu)
		return;
	if (EXTFLASH_Program(FUP_MARK_AT + 12u, used, 4) || !check(total))   /* used up before it is tried: never a loop */
		return;
	FUP_Go();
}

#ifdef __PI32V2__
void FUP_Go(void)
{
	volatile uint32_t *to = (volatile uint32_t *)(uintptr_t)FUP_RAM;
	const uint32_t *job = (const uint32_t *)(const void *)&s_job;
	uint32_t b[32], mode = REG32(0x001F0200u) >> 8 & 0xFu;

	if (mode == 6u || mode == 7u)        /* the flash read without commands (driver/flash.c): it would take none of ours */
		return;
	SPI1_Wait();
	SYSTEM_WatchdogClear();
	__asm__ volatile("cli");             /* (no interrupt is on yet) for good: the RAM code there now goes, then the flash */
	for (uint32_t o = 0; o < FUP_SECTOR; o += sizeof b) {
		get(s_job.len + o, (uint8_t *)b, sizeof b);
		for (uint32_t i = 0; i < 32u; i++)
			to[o / 4u + i] = b[i];
	}
	for (uint32_t i = 0; i < sizeof s_job / 4u; i++)
		to[FUP_JOB_AT / 4u + i] = job[i];
	__asm__ volatile("csync");
	((void (*)(uint32_t))(uintptr_t)(0x02000000u + FUP_RAM + FUP_RUN))(0);
	for (;;)
		;
}

void FUP_Restart(void)
{
	CRASH_CleanOff();                    /* meant, not a crash */
	SYSTEM_DelayMs(100);
	__asm__ volatile("cli");
	P33_Write(0xA0u, 0x10u);             /* the chip's own restart, as Open UV-5R Mini's updater does it */
	for (;;)
		;                                /* or the watchdog's */
}
#endif
