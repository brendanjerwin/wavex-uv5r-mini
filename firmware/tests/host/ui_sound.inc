/* 0.2.0: Pictures, Warnings, the voice's settings: what they need from the radio, and their screens. */
#include "wavex/pics.h"
#include "wavex/sstv.h"
#include "wavex/wxsame.h"
#include "wavex/snd.h"
#include "driver/keyboard.h"
#include "driver/spi1.h"
#include "driver/gpio.h"
__attribute__((weak)) void BK4819_TxToneMode(bool on) { (void)on; }
__attribute__((weak)) bool FLASH2_Ok(void) { return true; }
__attribute__((weak)) void ST7735S_FillRect(uint8_t x, uint8_t y, uint8_t w, uint8_t h, uint16_t c) { (void)x; (void)y; (void)w; (void)h; (void)c; }
__attribute__((weak)) void WR_Cover(bool on) { (void)on; }
__attribute__((weak)) GPIO_Port_t host_gpio[4];
/* the voice: the samples go nowhere, as fast as they are asked for */
static uint32_t so_said;
bool FMRX_PcmStart(void) { m_dac_open = 1; return true; }
uint32_t FMRX_PcmPut(const int16_t *x, uint32_t n) { (void)x; so_said += n; return n; }
uint32_t FMRX_PcmQueued(void) { return 0; }
void FMRX_PcmStop(void) {}
void FMRX_PcmFade(void) {}
void FMRX_PcmPump(void) {}
static uint8_t so_flash[0x1D000];
static bool so_pic;
int so_owns(uint32_t a) { return a >= PIC_BASE && a < PIC_BASE + PIC_SLOTS * PIC_SLOT; }
void so_read(uint32_t a, uint8_t *b, uint32_t n)
{
	if (a < PIC_BASE + PIC_SLOT && so_pic)
		memcpy(b, so_flash + (a - PIC_BASE), n);
	else
		memset(b, 0xFF, n);
}
static uint16_t so_words[200];
static int so_wn, so_wi;
static uint8_t so_lv = 40;
int so_bk_read(uint8_t r)
{
	static uint16_t last;
	if (r == 0x5F && so_wn) {                /* (asked twice for one read: ui_host.c) */
		static bool second;
		if (!second)
			last = so_words[so_wi < so_wn ? so_wi++ : so_wn - 1];
		second = !second;
		if (!second && so_wi >= so_wn)
			so_wn = so_wi = 0;
		return last;
	}
	return r == 0x6F && ALERT_CheckOpen() ? so_lv + (int)(now_ms / 10 % 7) : -1;
}
uint16_t so_flags(uint16_t mask)             /* a word every 30 ms */
{
	static uint32_t t;
	if (!so_wn || now_ms - t < 30u)
		return 0;
	t = now_ms;
	return (uint16_t)((so_wi ? 0x1000u : 0x1002u) & mask);
}

static void so_header(const char *t)
{
	uint8_t bits[2400];
	int n = 0;
	for (int i = 0; i < 8; i++)
		for (int k = 0; k < 8; k++)
			bits[n++] = 0xAB >> k & 1;
	for (; *t; t++)
		for (int k = 0; k < 8; k++)
			bits[n++] = (uint8_t)(*t >> k & 1);
	while (n % 16)
		bits[n++] = 0;
	so_wn = so_wi = 0;
	for (int i = 0; i < n; i += 16) {
		uint16_t w = 0;
		for (int k = 0; k < 16; k++)
			w = (uint16_t)(w << 1 | bits[i + k]);
		so_words[so_wn++] = w;
	}
}

static void so_ticks(int n) { while (n--) { now_ms += 10; ALERT_Tick(); TALK_Tick(); UI_Tick(); } }

static void sound_shots(void)
{
	PicHead h = { PIC_MAGIC, 1, PIC_FMT_R36, 0, PIC_W, PIC_H, PIC_LEN, 0, "Mountain view", { 0 }, 0xFFFFFFFFu };
	uint8_t *d = so_flash + PIC_DATA;

	EXT_Defaults(&gX);
	r_open = false; r_dbm = -130;
	strcpy(gTxr.call, "N0CALL");
	gSide[0].mode = MODE_VFO; gSide[0].freq = 14550000; gSide[0].shift = 0; side_tune(0); gActive = 0;
	/* a made-up picture: a mountain at dusk */
	for (unsigned y = 0; y < 240; y++)
		for (unsigned x = 0; x < 320; x++) {
			int m = 200 - abs((int)x - 190) * 9 / 10, r = 250 - (int)y / 2, g = 120 + (int)y / 4, b = 90 + (int)y / 2;
			if ((int)(240 - y) < m) { r = 230 - (int)(m - (240 - (int)y)) ; g = 235 - (m - (240 - (int)y)); b = 250 - (m - (240 - (int)y)) / 2; if (r < 40) { r = 40; } if (g < 60) { g = 60; } }
			if (y > 200 + (x * 7 % 13) / 2) { r = 20; g = 70; b = 35; }
			d[y * 320 + x] = SSTV_Y(r, g, b);
			if (!(x & 1))
				d[76800 + y * 160 + x / 2] = y & 1 ? SSTV_BY(r, g, b) : SSTV_RY(r, g, b);
		}
	h.crc = EXT_Crc32(d, PIC_LEN);
	memcpy(so_flash, &h, sizeof h);
	so_pic = true;
	if (PICS_Commit(0))
		printf("FAIL a slot without DONE counted (the stand-in's flash drops the write)\n"), fails++;
	h.done = PIC_DONE;
	memcpy(so_flash, &h, sizeof h);
	if (!PICS_Commit(0) || !PICS_Head(0, &h))
		printf("FAIL PICS_Commit refuses a good picture\n"), fails++;
	so_flash[70]++;
	if (PICS_Commit(0))
		printf("FAIL PICS_Commit takes a damaged picture\n"), fails++;
	so_flash[70]--;

	UI_Go(SCR_PICS); settle(1); shot("99-pics-list");
	UI_Key(KEY_MENU, false, false); shot("99a-pics-yours");
	UI_Key(KEY_DOWN, false, false); shot("99b-pics-test-card");
	UI_Key(KEY_DOWN, false, false); shot("99c-pics-cq-card");
	gSide[0].freq = 14652000; side_tune(0); shot("99d-pics-unusual");
	gSide[0].freq = 46262500; side_tune(0); shot("99e-pics-not-ham");
	gSide[0].freq = 14550000; side_tune(0);
	gOwn.tot = 2; shot("99f-pics-timeout");
	gOwn.tot = 12;
	so_pic = false;
	UI_Go(SCR_PICS); settle(1); shot("99g-pics-list-none");
	so_pic = true;

	UI_Go(SCR_WEATHER); settle(1); gX.wx_alert = 1; shot("99h-weather-with-alerts");
	UI_Go(SCR_ALERTS); settle(1); gX.wx_alert = 0; shot("99i-alerts-off");
	gX.wx_alert = 2; shot("99j-alerts-watch");
	/* three headers at the modem, on the check page */
	UI_Key(KEY_UP, false, false); shot("99k-alerts-check-row"); UI_Key(KEY_MENU, false, false);
	so_ticks(5); shot("99l-alerts-check");
	for (int c = 0; c < 3; c++) {
		so_header("ZCZC-WXR-SVR-020177-020045-020091-020087+0045-3121940-KTOP/NWS-");
		so_ticks(200);
		if (!c) { UI_Draw(true); if (UI_Now() == SCR_ALERTS) shot("99m-alerts-check-heard"); }
	}
	so_ticks(20); shot("99n-alerts-card");
	so_ticks(900);
	shot("99o-alerts-card-later");
	UI_Key(KEY_EXIT, false, false); so_ticks(5);
	UI_Go(SCR_MAIN); so_ticks(3); UI_Go(SCR_ALERTS); settle(1); shot("99p-alerts-list");
	UI_Key(KEY_DOWN, false, false); shot("99q-alerts-list-channel");
	UI_Go(SCR_MAIN);
	gX.wx_alert = 0;
	so_ticks(3);

	/* the voice's rows */
	gX.talk = 0;
	UI_Go(SCR_SETTINGS); settle(1);
	UI_Key(KEY_DOWN, false, false); UI_Key(KEY_MENU, false, false);
	for (int i = 0; i < 40 && strcmp(UI_Speak((char[24]){ 0 }), "Voice"); i++)
		UI_Key(KEY_DOWN, false, false);
	shot("99r-voice-off");
	UI_Key(KEY_MENU, false, false); UI_Key(KEY_UP, false, false); UI_Key(KEY_MENU, false, false); shot("99s-voice-asked");
	UI_Key(KEY_DOWN, false, false); UI_Key(KEY_DOWN, false, false); shot("99t-voice-says");
	EXT_Defaults(&gX);
	UI_Go(SCR_MAIN);
}
