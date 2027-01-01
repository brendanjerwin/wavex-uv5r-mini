/* WaveX Mini / wavexradio.com: the radio around the link code on a PC (prog_host.c, phone_host.c): the external flash as a
 * model (an erase sets, a program clears; a fence; a power cut at the n-th of them), the settings' real stores where they
 * need no hardware (ext.c, zone.c, wxj.c, sigset.c), stand-ins for the rest. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "wavex/wx.h"
#include "wavex/ext.h"
#include "wavex/fup.h"
#include "wavex/look.h"
#include "wavex/pics.h"
#include "wavex/proglink.h"
#include "wavex/sig.h"
#include "wavex/zone.h"
#include "driver/extflash.h"
#include "driver/uart.h"
#include "store/settings.h"

static uint8_t ext[0x200000];
static int bad;
static long ops, cut_at = -1;             /* WX_CUT=n: the power goes at the n-th erase or program, half done */
static const char *out_path;
static bool x_seen;                       /* a WaveX command was seen: its areas may be written too */

uint32_t SYSTEM_Ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint32_t)(t.tv_sec * 1000u + t.tv_nsec / 1000000u) + 5000u;
}
void SYSTEM_WatchdogClear(void) {}
void SYSTEM_DelayMs(uint32_t ms) { usleep(ms * 1000u); }
void SYSTEM_WaitUs(uint32_t us) { usleep(us); }

static void save_out(void)
{
	FILE *f = fopen(out_path, "wb");
	fwrite(ext, 1, sizeof ext, f);
	fclose(f);
}

static void finish(void)
{
	save_out();
	fprintf(stderr, "outside writes: %d\n", bad);
	exit(bad ? 3 : 0);
}

static void op(uint32_t a, const uint8_t *b, uint32_t n)
{
	if (cut_at >= 0 && ops == cut_at) {
		for (uint32_t i = 0; i < n / 2u; i++)
			ext[a + i] = b ? (uint8_t)(ext[a + i] & b[i]) : 0xFF;
		save_out();
		fprintf(stderr, "power cut at %06X\n", a);
		exit(4);
	}
	ops++;
}

/* what may ever change: channels, VFOs, settings, DTMF; with the WaveX commands also the zones, the journal, the pictures
 * and WaveX's own logs. Never 0xB000, 0xD000-0xBFFFF (the calibration), the font slots. */
static int allowed(uint32_t a, uint32_t n)
{
	if (a + n <= 0xB000u)
		return 1;
	if (!x_seen)
		return 0;
	return (a >= 0xC000u && a + n <= 0xD000u) || (a >= 0xC0000u && a + n <= 0xC8000u) || (a >= 0x100000u && a + n <= 0x174000u)
	       || (a >= FUP_X1 && a + n <= FUP_X1 + FUP_X1_LEN) || (a >= FUP_X2 && a + n <= FUP_X2 + FUP_X2_LEN)
	       || (a >= FUP_X3 && a + n <= FUP_X3 + FUP_X3_LEN)
	       || (a >= 0x1F9000u && a + n <= 0x1FD000u) || (a >= 0x1FF000u && a + n <= 0x200000u);
}
void EXTFLASH_Init(void) {}
uint32_t EXTFLASH_ReadId(void) { return EXTFLASH_ID; }
void EXTFLASH_Read(uint32_t a, uint8_t *b, uint32_t n) { memcpy(b, ext + a, n); }
int EXTFLASH_Erase4K(uint32_t a)
{
	if (!allowed(a, 0x1000) || (a & 0xFFFu)) {
		bad++;
		fprintf(stderr, "ERASE OUTSIDE %06X\n", a);
		return -1;
	}
	op(a, 0, 0x1000);
	memset(ext + a, 0xFF, 0x1000);
	return 0;
}
int EXTFLASH_Program(uint32_t a, const uint8_t *b, uint32_t n)
{
	int r = 0;
	if (!allowed(a, n)) {
		bad++;
		fprintf(stderr, "PROGRAM OUTSIDE %06X\n", a);
		return -1;
	}
	op(a, b, n);
	for (uint32_t i = 0; i < n; i++) {
		ext[a + i] &= b[i];
		if (ext[a + i] != b[i])
			r = -1;                      /* as the driver: read back, a byte that didn't take */
	}
	return r;
}

/* ---- the screen, the battery, the app */
static uint16_t fb[128 * 128];
const uint16_t *gfx_pixels(void) { return fb; }
void UI_Busy(const char *t, const char *l)
{
	fprintf(stderr, "[screen] %s / %s\n", t, l ? l : "");
	memset(fb, 0x11, sizeof fb);
}
void UI_Note(const char *m, uint16_t c) { (void)c; fprintf(stderr, "[note] %s\n", m); }
void APP_SaveNow(void) {}
bool BATT_Empty(void) { return getenv("WX_EMPTY") != NULL; }
uint8_t BATT_Percent(void) { return getenv("WX_LOW") ? 19 : 84; }
uint16_t BATT_CentiVolts(void) { return 762; }
uint16_t WR_ChipId(void) { return 0x4829; }
bool APP_MemoryOk(void) { return true; }
void ST7735S_Init(void) {}
void UI_GridSet(void) {}
void LOOK_Apply(void) { fprintf(stderr, "[look] applied\n"); }
void SCAN_Stop(void) {}
void WR_Monitor(bool on) { (void)on; }
void WR_Mute(bool on) { (void)on; }
void DW_Reset(void) {}
void APP_Retune(void) {}
#define XS(n, s) const ExtApp n = { s, 0, 0, 0, 0, 0, 0, 0 }
XS(X_MATCH, SCR_MATCH); XS(X_DOCTOR, SCR_DOCTOR); XS(X_SIMPLE, SCR_SIMPLE); XS(X_PICS, SCR_PICS); XS(X_PHONE, SCR_PHONE);
XS(X_ALERTS, SCR_ALERTS); XS(X_WHERE, SCR_WHERE); XS(X_SOS, SCR_SOS);
void BLIFE_Tick(void) {}
void WHO_Tick(void) {}
void RELAY_Tick(void) {}
void ALERT_Tick(void) {}
void TALK_Tick(void) {}
void PHONE_Tick(void) {}
WxSide gSide[2];
uint8_t gActive, gListen;
uint16_t BATT_ReadNow(void) { return BATT_Empty() ? 560 : 762; }
void APP_SaveSoon(void) {}

/* ---- the fast update: the restart, which is FUP_Boot again here, and the updater, which only says that it was started */
const uint32_t gVariantKind = 2;
bool SPI1_Init(void) { return true; }
void UI_Update(uint8_t pct) { fprintf(stderr, "[update] %u\n", pct); }
void FUP_Go(void) { fprintf(stderr, "[fup] go\n"); }
void FUP_Restart(void)
{
	fprintf(stderr, "[fup] restart\n");
	FUP_Boot();
	fprintf(stderr, "[fup] second power-on\n");
	FUP_Boot();
	finish();
}

/* ---- Text's and APRS's settings */
TxrSet gTxr;
void TXR_SaveSoon(void) {}
void TXR_SaveNow(void) {}
SigSet gSig;
void SIG_Load(void) {}
void SIG_Keep(void) {}
void SIG_GetRec(uint8_t r[256]) { SIG_Pack(r, &gSig); }
bool SIG_PutRec(const uint8_t r[256]) { SigSet n; if (!SIG_Unpack(r, &n)) return false; gSig = n; return true; }

/* ---- PICTURES' commit, as pics.h says it */
bool PICS_Busy(void) { return getenv("WX_ONAIR") != NULL; }
bool PICS_Commit(uint8_t s)
{
	uint32_t at = PIC_BASE + s * PIC_SLOT, done = PIC_DONE;
	PicHead h;
	memcpy(&h, ext + at, sizeof h);
	if (h.magic != PIC_MAGIC || h.ver != 1 || h.fmt != PIC_FMT_R36 || h.w != PIC_W || h.h != PIC_H || h.len != PIC_LEN
	    || h.crc != EXT_Crc32(ext + at + PIC_DATA, PIC_LEN))
		return false;
	if (h.done == PIC_DONE)
		return true;
	return EXTFLASH_Program(at + 60u, (const uint8_t *)&done, 4) == 0;
}

static void host_start(int argc, char **argv)
{
	FILE *f;
	if (argc < 3)
		exit(2);
	f = fopen(argv[1], "rb");
	if (!f || fread(ext, 1, sizeof ext, f) != sizeof ext)
		exit(2);
	fclose(f);
	out_path = argv[2];
	if (getenv("WX_CUT"))
		cut_at = atol(getenv("WX_CUT"));
	x_seen = getenv("WX_X") != NULL;
	for (int i = 0; i < 128 * 128; i++)
		fb[i] = (uint16_t)(i * 7);
	SETTINGS_Load();
	EXT_Load();
	SIG_Defaults(&gSig);
	strcpy(gTxr.call, "N0CALL");
	strcpy(gTxr.quick[0], "OK");
	strcpy(gTxr.quick[1], "ON MY WAY");
}
