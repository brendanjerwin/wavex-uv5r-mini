/* WaveX Mini / wavexradio.com: the games' best scores over a power-off (keep.h). Our own code.
 *
 * record: 0-1 "WG", 2 layout (1), 3 0, 4-27 the eight best scores, three bytes each (little-endian, at most
 * 16 777 215), 28-29 FF, 30-31 CRC-16/XMODEM of 0-29 (little-endian). */
#include "wavex/keep.h"
#include "wavex/wx.h"
#include "driver/extflash.h"

#define KEEP_LAYOUT 1u

Keep gKeep;
static bool s_loaded, s_foreign;

static uint16_t crc16(const uint8_t *p, unsigned n)   /* CRC-16/XMODEM */
{
	uint16_t c = 0;
	while (n--) {
		c ^= (uint16_t)(*p++ << 8);
		for (int i = 0; i < 8; i++)
			c = (uint16_t)(c & 0x8000u ? (uint32_t)c << 1 ^ 0x1021u : (uint32_t)c << 1);
	}
	return c;
}

void KEEP_Pack(uint8_t r[KEEP_REC], const Keep *k)
{
	uint16_t c;
	for (unsigned i = 0; i < KEEP_REC; i++)
		r[i] = 0xFF;
	r[0] = 'W';
	r[1] = 'G';
	r[2] = KEEP_LAYOUT;
	r[3] = 0;
	for (unsigned g = 0; g < KEEP_GAMES; g++) {
		uint32_t v = k->best[g] > 0xFFFFFFu ? 0xFFFFFFu : k->best[g];
		r[4 + 3 * g] = (uint8_t)v;
		r[5 + 3 * g] = (uint8_t)(v >> 8);
		r[6 + 3 * g] = (uint8_t)(v >> 16);
	}
	c = crc16(r, KEEP_REC - 2u);
	r[KEEP_REC - 2u] = (uint8_t)c;
	r[KEEP_REC - 1u] = (uint8_t)(c >> 8);
}

static bool ours(const uint8_t *r) { return r[0] == 'W' && r[1] == 'G'; }

static bool blank(const uint8_t *r)
{
	for (unsigned i = 0; i < KEEP_REC; i++)
		if (r[i] != 0xFF)
			return false;
	return true;
}

bool KEEP_Unpack(const uint8_t r[KEEP_REC], Keep *k)
{
	if (!ours(r) || r[2] != KEEP_LAYOUT || crc16(r, KEEP_REC - 2u) != (uint16_t)(r[KEEP_REC - 2u] | r[KEEP_REC - 1u] << 8))
		return false;
	for (unsigned g = 0; g < KEEP_GAMES; g++)
		k->best[g] = (uint32_t)r[4 + 3 * g] | (uint32_t)r[5 + 3 * g] << 8 | (uint32_t)r[6 + 3 * g] << 16;
	return true;
}

/* every slot read: blank, or ours (a record cut short by a power-off is ours, and not good: skipped); anything else
 * and the sector is someone else's: never written */
void KEEP_Load(void)
{
	uint8_t r[KEEP_REC];

	s_loaded = true;
	s_foreign = false;
	for (unsigned g = 0; g < KEEP_GAMES; g++)
		gKeep.best[g] = 0;
	if (!APP_MemoryOk()) {
		s_foreign = true;
		return;
	}
	for (unsigned k = 0; k < KEEP_SLOTS; k++) {
		EXTFLASH_Read(KEEP_SECTOR + k * KEEP_REC, r, KEEP_REC);
		if (blank(r))
			continue;
		if (!ours(r)) {
			s_foreign = true;
			for (unsigned g = 0; g < KEEP_GAMES; g++)
				gKeep.best[g] = 0;
			return;
		}
		(void)KEEP_Unpack(r, &gKeep);          /* the newest good one is the last read */
	}
}

bool KEEP_Ours(void)
{
	if (!s_loaded)
		KEEP_Load();
	return !s_foreign;
}

bool KEEP_Save(void)
{
	uint8_t r[KEEP_REC], old[KEEP_REC];
	unsigned k;

	if (!KEEP_Ours() || BATT_Empty() || APP_Transmitting() || !APP_MemoryOk())
		return false;
	for (k = 0; k < KEEP_SLOTS; k++) {
		EXTFLASH_Read(KEEP_SECTOR + k * KEEP_REC, old, KEEP_REC);
		if (blank(old))
			break;
		if (!ours(old)) {                      /* someone else's bytes came since: hands off */
			s_foreign = true;
			return false;
		}
	}
	if (k == KEEP_SLOTS) {                     /* full, and all ours: erased, and the log starts again */
		if (EXTFLASH_Erase4K(KEEP_SECTOR))
			return false;
		k = 0;
	}
	KEEP_Pack(r, &gKeep);
	return EXTFLASH_Program(KEEP_SECTOR + k * KEEP_REC, r, KEEP_REC) == 0;
}
