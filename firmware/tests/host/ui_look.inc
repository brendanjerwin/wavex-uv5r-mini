/* 0.2.0: the look (look.c): home's styles, themes, a picture at power-on and behind home. */
#include "wavex/look.h"
static uint8_t h_pic[0x8000];
static bool    h_pic_on;
static void look_shots(void)
{
	static const char *const ST[4] = { "normal", "tall", "name", "minimal" };
	WxSide keep = gSide[0];
	char nm[40];

	for (int y = 0; y < 128; y++)            /* a made-up picture: a sky, a sun, hills */
		for (int x = 0; x < 128; x++) {
			int dx = x - 88, dy = y - 44, r = 30 + y, g = 60 + y / 2, b = 190 - y;
			if (dx * dx + dy * dy < 300) { r = 255; g = 200; b = 60; }
			if (y > 84 + (x * x / 7 % 23) / 2 - x / 9) { r = 20; g = 110 - y / 3; b = 60; }
			uint16_t c = RGB(r, g, b);
			h_pic[(y * 128 + x) * 2] = (uint8_t)(c >> 8);
			h_pic[(y * 128 + x) * 2 + 1] = (uint8_t)c;
		}
	h_pic_on = true;
	for (int v = 0; v < 3; v++)
		for (int st = 0; st < 4; st++) {
			gSide[0] = keep;
			if (v) {
				gSide[0].mode = MODE_CH;
				gSide[0].ch = 11;
				strcpy(gSide[0].name, v == 1 ? "RPT NORTH" : "Mountain Top");
				gSide[0].t.rx = 14694000; gSide[0].t.tx = 14634000; gSide[0].t.rx_tone = gSide[0].t.tx_tone = 1000;
			}
			gX.home_style = (uint8_t)st;
			r_open = v == 1; r_dbm = v == 1 ? -78 : -124;
			UI_Go(SCR_MAIN); settle(3);
			sprintf(nm, "98-home-%s-%d", ST[st], v); shot(nm);
		}
	for (unsigned t = 0; t < LOOK_THEMES; t++) {
		gX.home_style = (uint8_t)(t & 1);
		LOOK_SetTheme(t); UI_Go(SCR_MAIN); settle(2);
		sprintf(nm, "98t-%02u-home", t); shot(nm);
		UI_Go(SCR_APPS); settle(2);
		sprintf(nm, "98t-%02u-apps", t); shot(nm);
		UI_Go(SCR_SETTINGS); settle(2);
		sprintf(nm, "98t-%02u-settings", t); shot(nm);
	}
	LOOK_SetTheme(0);
	/* 0.2.5: the user's own theme stays in the round */
	{
		static const uint16_t MY[5] = { 0xF81F, 0x0841, 0x1082, 0xFFE0, 0x8410 };
		int bad = 0, seen;
		gX.th_accent = MY[0]; gX.th_bg = MY[1]; gX.th_card = MY[2]; gX.th_text = MY[3]; gX.th_dim = MY[4];
		bad += LOOK_Theme() != -1;
		for (int d = 1; d >= -1; d -= 2) {
			seen = 0;
			for (unsigned i = 0; i < LOOK_THEMES; i++) {
				LOOK_StepTheme(d);
				seen |= 1 << LOOK_Theme();
			}
			bad += seen != (1 << LOOK_THEMES) - 1;
			LOOK_StepTheme(d);
			bad += LOOK_Theme() != -1 || gX.th_accent != MY[0] || gX.th_bg != MY[1] || gX.th_card != MY[2] || gX.th_text != MY[3] || gX.th_dim != MY[4];
		}
		for (int i = 0; i < 5; i++)
			gX.my_theme[i] = 0;
		LOOK_SetTheme(LOOK_THEMES - 1u);
		for (int i = 0; i < 5; i++)
			gX.my_theme[i] = 0;
		LOOK_StepTheme(1);
		bad += LOOK_Theme() != 0;                 /* none kept: as before */
		if (bad) { printf("FAIL the user's own theme (%d)\n", bad); fails++; }
	}
	gX.home_style = 0; gX.wallpaper = 2; strcpy(gX.boot_text, "N0CALL");
	UI_Boot(); shot("98w-boot-picture");
	UI_Go(SCR_MAIN); settle(2); shot("98w-home");
	gX.home_style = 3; UI_Go(SCR_MAIN); settle(2); shot("98w-home-minimal");
	gX.home_items = 31; UI_Go(SCR_MAIN); settle(2); shot("98w-home-minimal-less");
	EXT_Defaults(&gX); LOOK_Apply(); UI_GridSet();
	h_pic_on = false; r_open = false; r_dbm = -130;
	gSide[0] = keep;
	UI_Go(SCR_MAIN);
}
