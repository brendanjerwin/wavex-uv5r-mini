/* WaveX Mini / wavexradio.com: the emergency card: three lines of the owner's (a name, a phone number, what helpers must
 * know), the battery and the channel, large enough for somebody else to read. In Tools, on the app grid, and in simple
 * mode with * held. The lines are typed here (MENU) or in the CPS; gX.sos. Our own code. */
#include "wavex/ext.h"
#include "wavex/uniq.h"
#include "driver/keyboard.h"
#include "driver/system.h"

static uint8_t s_line;

static void s_open(void)
{
	if (s_line > 2u)
		s_line = 0;
}

static void done(void) { EXT_SaveSoon(); }

static void s_draw(void)
{
	static const char *const ASK[3] = { "Your name", "A phone to call", "What helpers must know" };
	const WxFont *const FONTS[] = { &F_BIG, &F_TITLE, &F_ROW, &F_BODYB };
	const WxSide *d = &gSide[gActive];
	bool edit = !SIMPLE_On(), any = gX.sos[0][0] || gX.sos[1][0] || gX.sos[2][0];
	char b[24];

	gfx_rrect(2, 14, 124, 103, 12, C_CARD);
	gfx_rrect(2, 14, 124, 18, 9, C_RED);
	gfx_fill(2, 23, 124, 9, C_RED);
	gfx_icon(IC_SOS, 12, 8, 17, C_WHITE);
	gfx_text(&F_ROW, 25, 27, "Emergency card", C_WHITE);
	if (!any && !edit) {
		gfx_text_c(&F_ROW, 64, 54, "Nothing on it yet", C_TEXT);
		gfx_text_c(&F_SMALL, 64, 68, "Its owner can fill it in:", C_DIM);
		gfx_text_c(&F_SMALL, 64, 79, "Tools > SOS card", C_DIM);
	} else
		for (int i = 0; i < 3; i++) {
			const char *t = gX.sos[i];
			int y = 34 + i * 21;
			unsigned f = 0;
			if (edit && i == s_line)
				gfx_rrect(5, y, 118, 20, 7, C_SEL);
			if (!t[0]) {
				if (edit)
					gfx_text(&F_SMALL, 10, y + 13, ASK[i], C_DIM2);
				continue;
			}
			while (f < 3u && gfx_text_w(FONTS[f], t) > 110)
				f++;
			if (gfx_text_w(FONTS[f], t) > 110) {     /* long: two lines, still easy to read */
				UQ_Lines(&F_SMALLB, 10, y + 8, 110, 10, t, C_TEXT, 2);
				continue;
			}
			gfx_text_fit(FONTS[f], 10, y + (f == 0 ? 16 : f == 1 ? 15 : 14), 110, t, C_TEXT);
		}
	gfx_fill(8, 99, 112, 1, C_HAIR);
	gfx_icon(IC_BATTERY, 9, 9, 103, C_GREEN);
	if (BATT_Percent() == 0xFF)
		wx_strcpy(b, "--", sizeof b);
	else {
		wx_dec(b, BATT_Percent(), 0);
		wx_cat(b, "%");
	}
	{
		int x = gfx_text(&F_BODYB, 22, 111, b, C_TEXT) + 8;
		if (d->mode == MODE_CH && d->name[0])
			wx_strcpy(b, d->name, sizeof b);
		else {
			wx_freq(b, d->t.rx);
			b[wx_strlen(b) - 1] = 0;
		}
		gfx_text_r(gfx_text_w(&F_BODYB, b) <= 119 - x ? &F_BODYB : &F_SMALL, 119, 111, b, C_DIM);
	}
	UI_Hint(edit ? WX_UP WX_DOWN "  MENU type   EXIT back" : "EXIT back");
}

static void s_key(uint8_t k, bool lng, bool rpt)
{
	static const char *const T[3] = { "Card line 1", "Card line 2", "Card line 3" };

	(void)lng;
	(void)rpt;
	if (k == KEY_EXIT)
		UI_Back();
	else if (SIMPLE_On())
		return;
	else if (k == KEY_UP || k == KEY_DOWN)
		s_line = (uint8_t)((s_line + (k == KEY_DOWN ? 1u : 2u)) % 3u);
	else if (k == KEY_MENU)
		APPS2_Edit(T[s_line], gX.sos[s_line], sizeof gX.sos[0] - 1u, ED_LINE, done);
}

const ExtApp X_SOS = { SCR_SOS, false, s_open, 0, s_draw, 0, s_key, 1000 };
