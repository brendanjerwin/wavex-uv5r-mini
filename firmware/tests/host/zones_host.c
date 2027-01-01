/* WaveX Mini / wavexradio.com: the channel records, the zone table and the journal (src/wavex/chrec.c, zone.c, wxj.c)
 * on a PC, as a library tests/zones_check.py drives. The external flash is a model of the radio's: erase sets a 4 KB
 * sector to 0xFF, program clears bits and is read back (as driver/extflash.c, which fails when a byte didn't take);
 * every erase and program is counted, checked against a strict fence (only the channel area, the zone table and the
 * journal's two sectors may change: anything else is a violation the tests fail on) and can be cut short: at the n-th
 * one a power cut stops the run there, leaving that operation half done (a program: its first part written; an erase:
 * its first part erased, or the sector left as random bytes), as a battery pulled mid-write would. */
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>
#include "wavex/wx.h"
#include "wavex/chrec.h"
#include "wavex/wxj.h"
#include "wavex/zone.h"
#include "driver/extflash.h"
#include "store/channels.h"

/* ------------------------------------------------------------------------------------------- the flash */
static uint8_t  hf[0x200000];
static long     h_ops, h_cut = -1;
static int      h_mode;                 /* how the cut operation is left: 0 its first half done, 1 nothing, 2 all but a
                                         * byte, 3 an erase leaves random bytes */
static int      h_bad;                  /* writes outside the fence */
static uint32_t h_rand = 12345;
static jmp_buf  h_jb;
static int      h_armed;

uint8_t *host_flash(void) { return hf; }
long host_ops(void) { return h_ops; }
int host_bad(void) { return h_bad; }
void host_cut(long at, int mode) { h_cut = at; h_mode = mode; h_ops = 0; }

static uint32_t rnd(void)
{
	h_rand = h_rand * 1103515245u + 12345u;
	return h_rand >> 8;
}

static int allowed(uint32_t a, uint32_t n)
{
	return (a + n <= 0x8000u) || (a >= 0xC000u && a + n <= 0xD000u) || (a >= XJ_LOG && a + n <= XJ_IMAGE + XJ_SECTOR);
}

static void cut_now(void)
{
	if (h_armed)
		longjmp(h_jb, 1);
	abort();
}

void EXTFLASH_Init(void) {}
uint32_t EXTFLASH_ReadId(void) { return getenv("ZH_NOCHIP") ? 0 : EXTFLASH_ID; }
void EXTFLASH_Read(uint32_t a, uint8_t *b, uint32_t n)
{
	if (a + n > sizeof hf)
		abort();
	memcpy(b, hf + a, n);
}

int EXTFLASH_Erase4K(uint32_t a)
{
	if ((a & 0xFFFu) || !allowed(a, 0x1000u)) {
		h_bad++;
		return -1;
	}
	if (h_ops++ == h_cut) {
		uint32_t k = h_mode == 0 ? 0x800u : h_mode == 1 ? 0 : 0xFFFu;
		if (h_mode == 3)
			for (uint32_t i = 0; i < 0x1000u; i++)
				hf[a + i] = (uint8_t)(hf[a + i] | rnd());
		else
			memset(hf + a, 0xFF, k);
		cut_now();
	}
	memset(hf + a, 0xFF, 0x1000u);
	return 0;
}

int EXTFLASH_Program(uint32_t a, const uint8_t *b, uint32_t n)
{
	if (!allowed(a, n) || a + n > sizeof hf) {
		h_bad++;
		return -1;
	}
	if (h_ops++ == h_cut) {
		uint32_t k = h_mode == 0 ? n / 2u : h_mode == 1 ? 0 : n - 1u;
		for (uint32_t i = 0; i < k; i++)
			hf[a + i] &= b[i];
		cut_now();
	}
	for (uint32_t i = 0; i < n; i++)
		hf[a + i] &= b[i];
	for (uint32_t i = 0; i < n; i++)
		if (hf[a + i] != b[i])
			return -1;                  /* read back: a bit that had to be set again (no erase before) */
	return 0;
}

/* ------------------------------------------------------------------------------------------- what they call */
static uint16_t h_cv = 780;
static int h_tx;
void host_battery(uint16_t cv) { h_cv = cv; }
void host_sending(int on) { h_tx = on; }
uint16_t BATT_CentiVolts(void) { return h_cv; }
uint16_t BATT_ReadNow(void) { return h_cv; }
bool BATT_Empty(void) { return h_cv >= FLAT_MIN_CV && h_cv <= FLAT_CV; }
bool APP_Transmitting(void) { return h_tx != 0; }
void SYSTEM_WatchdogClear(void) {}
WxSide  gSide[2];
uint8_t gActive;
static int h_changed;
void APP_SideChanged(uint8_t s) { (void)s; h_changed++; }
void APP_SaveSoon(void) {}
int host_changed(void) { return h_changed; }
WxSide *host_side(int s) { return &gSide[s & 1]; }
void host_active(int s) { gActive = (uint8_t)(s & 1); }
uint8_t *host_zone(void) { return gZone; }

/* ------------------------------------------------------------------------------------------- runs that can be cut
 * each returns the function's own answer, or -999 when the power was cut */
#define RUN(expr) do { int r_; h_armed = 1; if (setjmp(h_jb)) { h_armed = 0; h_cut = -1; return -999; } \
                       r_ = (expr); h_armed = 0; h_cut = -1; return r_; } while (0)

int h_put_record(int n, const uint8_t *rec) { RUN(XJ_PutRecord((uint16_t)n, rec)); }
int h_write(uint32_t target, const uint8_t *img) { RUN(XJ_Write(target, img)); }
int h_recover(void) { RUN(XJ_Recover()); }
int h_take(void) { RUN(XJ_Take()); }
int h_owner(void) { return XJ_Owner(); }
int h_pending(void) { return XJ_Pending(); }
int h_load(const uint8_t *ext) { RUN((ZN_Load(ext), 0)); }
int h_edit(int op, int z, int fresh, const char *name, const uint8_t *bits, int ch, uint32_t in, uint32_t mask)
{
	ZnEdit e = { (uint8_t)op, (uint8_t)z, fresh != 0, name, bits, (uint16_t)ch, in, mask };
	RUN(ZN_Edit(&e));
}
int h_build(int op, int z, const char *name, const uint8_t *bits, int ch, uint32_t in, uint32_t mask,
            const uint8_t *old, int old_table, uint8_t *out, uint8_t *work)
{
	ZnEdit e = { (uint8_t)op, (uint8_t)z, false, name, bits, (uint16_t)ch, in, mask };
	return ZN_Build(&e, old, old_table != 0, out, work);
}

/* the sides, for the zone logic (only what it reads) */
void host_set_side(int s, int mode, int ch) { gSide[s & 1].mode = (uint8_t)mode; gSide[s & 1].ch = (uint16_t)ch; }
int host_side_mode(int s) { return gSide[s & 1].mode; }
int host_side_ch(int s) { return gSide[s & 1].ch; }
