/* WaveX Mini / wavexradio.com: the newer tool apps' dispatch, their shared working memory and small helpers
 * (uniq.h). Our own code. */
#include "wavex/uniq.h"
#include "wavex/wxtime.h"
#include "driver/system.h"
#include "app/scratch.h"
#include "driver/extflash.h"
#include "driver/keyboard.h"

static const UqApp *const APPS[] = {
	&UQ_SHARE, &UQ_CHCHECK, &UQ_DFIND, &UQ_RPTCHK, &UQ_RFI, &UQ_TMACH, &UQ_SAT,
};
#define NAPPS (sizeof APPS / sizeof APPS[0])

static const UqApp *app_of(Screen_t s)
{
	for (unsigned i = 0; i < NAPPS; i++)
		if (APPS[i]->scr == (uint8_t)s)
			return APPS[i];
	return 0;
}

bool UQ_Open(Screen_t s)
{
	const UqApp *a = app_of(s);
	if (!a)
		return false;
	if (a->flags & UQ_RADIO)
		UQ_HoldRadio();
	if (a->open)
		a->open();
	return true;
}

bool UQ_Close(Screen_t s)
{
	const UqApp *a = app_of(s);
	if (!a)
		return false;
	if (a->close)
		a->close();
	if (a->flags & UQ_RADIO)
		UQ_GiveBack();
	return true;
}

bool UQ_Draw(Screen_t s)
{
	const UqApp *a = app_of(s);
	if (!a)
		return false;
	a->draw();
	return true;
}

bool UQ_Key(Screen_t s, uint8_t k, bool lng, bool rpt)
{
	const UqApp *a = app_of(s);
	if (!a)
		return false;
	if (a->key)
		a->key(k, lng, rpt);
	else if (k == KEY_EXIT)
		UI_Back();
	return true;
}

bool UQ_Tick(Screen_t s)
{
	const UqApp *a = app_of(s);
	if (!a)
		return false;
	if (a->tick)
		a->tick();
	return true;
}

uint16_t UQ_Every(Screen_t s)
{
	const UqApp *a = app_of(s);
	return a ? a->every : 0;
}

bool UQ_HoldsRadio(Screen_t s)
{
	const UqApp *a = app_of(s);
	return a && (a->flags & UQ_RADIO);
}

bool UQ_NoBar(Screen_t s)
{
	const UqApp *a = app_of(s);
	return a && (a->flags & UQ_NOBAR) && (!a->nobar || a->nobar());
}

bool UQ_Ptt(void)
{
	const UqApp *a = app_of(UI_Now());
	return a && a->ptt && a->ptt();
}

/* ------------------------------------------------------------------------------------------- working memory */
static uint8_t  s_owner;
static uint32_t s_sum;

static uint32_t sum(uint16_t n)
{
	uint32_t h = 2166136261u;
	for (unsigned i = 0; i < n && i < SCRATCH_LEN; i++)
		h = (h ^ gScratch[i]) * 16777619u;
	return h;
}

void *UQ_Mem(uint8_t owner, uint16_t size, bool *kept)
{
	bool k = owner == s_owner && size <= SCRATCH_LEN && sum(size) == s_sum;
	if (kept)
		*kept = k;
	s_owner = owner;
	s_sum = 0;
	return gScratch;
}

void UQ_MemDone(uint8_t owner, uint16_t size)
{
	if (owner == s_owner)
		s_sum = sum(size);
}

/* ------------------------------------------------------------------------------------------- helpers */
int UQ_Digit(uint8_t k)
{
	static const uint8_t K[10] = { KEY_0, KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9 };
	for (int i = 0; i < 10; i++)
		if (K[i] == k)
			return i;
	return -1;
}

char *UQ_Freq7(char *b, uint32_t f)
{
	wx_freq(b, f);
	b[wx_strlen(b) - 2] = 0;
	return b;
}

char *UQ_Mhz(char *b, uint32_t f)
{
	int n;
	wx_freq(b, f);
	n = wx_strlen(b);
	while (n > 0 && b[n - 1] == '0')
		n--;
	if (n > 0 && b[n - 1] == '.')
		n--;
	b[n] = 0;
	return b;
}

int UQ_Pill(int x, int y, const char *s, uint16_t bg, uint16_t fg)
{
	int w = gfx_text_w(&F_SMALLB, s) + 8;
	gfx_rrect(x, y, w, 11, 5, bg);
	gfx_text(&F_SMALLB, x + 4, y + 8, s, fg);
	return w;
}

void UQ_Bar(int x, int y, int w, int h, uint32_t num, uint32_t den, uint16_t c)
{
	int f;
	while (den > 0xFFFFu) {
		den >>= 1;
		num >>= 1;
	}
	f = den ? (int)((uint32_t)(w - h) * (num > den ? den : num) / den) + h : 0;
	gfx_rrect(x, y, w, h, h / 2, C_DIM3);
	if (f > 0)
		gfx_rrect(x, y, f, h, h / 2, c);
}

/* s in lines of at most w pixels, broken at spaces where it can; at most max lines */
void UQ_Lines(const WxFont *f, int x, int y, int w, int dy, const char *s, uint16_t c, int max)
{
	char b[48];

	while (*s && max-- > 0) {
		int n = 0, brk = -1;
		while (s[n] && n < (int)sizeof b - 1) {
			b[n] = s[n];
			b[n + 1] = 0;
			if (gfx_text_w(f, b) > w)
				break;
			if (s[n] == ' ')
				brk = n;
			n++;
		}
		if (s[n] && brk > 0)
			n = brk;
		b[n] = 0;
		gfx_text(f, x, y, b, c);
		s += n;
		while (*s == ' ')
			s++;
		y += dy;
	}
}

/* the shown side's VFO to f, sending on tx (simplex when tx is f or 0), the tone both ways (0: none), its width; home
 * shows it */
void UQ_TuneVfo(uint32_t f, uint32_t tx, uint16_t tone, bool narrow)
{
	WxSide *d = &gSide[gActive];

	d->mode = MODE_VFO;
	d->freq = f;
	d->shift = !tx || tx == f ? 0 : tx > f ? 1 : -1;
	if (d->shift)
		d->offset = tx > f ? tx - f : f - tx;
	d->rx_tone = d->tx_tone = tone;
	d->narrow = narrow;
	APP_SideChanged(gActive);
	UI_Go(SCR_MAIN);
}

/* c into the first channel slot that is wholly blank, as the Finder saves (apps2.c rf_save): programmed only, no
 * erase, so no other channel is touched; never on an empty battery */
const char *UQ_SaveChannel(Channel_t *c, uint16_t *slot)
{
	uint8_t r[CHANNEL_SIZE];

	if (!APP_MemoryOk() || BATT_Empty())
		return "Not saved now";
	for (uint16_t n = 0; n < CHANNEL_COUNT; n++) {
		bool blank = true;
		if (CHANNEL_Filled(n))
			continue;
		EXTFLASH_Read((uint32_t)n * CHANNEL_SIZE, r, sizeof r);
		for (unsigned i = 0; i < sizeof r; i++)
			if (r[i] != 0xFF)
				blank = false;
		if (!blank)
			continue;
		if (CHANNEL_Save(n, c))
			return "Save failed";
		*slot = n;
		return 0;
	}
	return "No free channel";
}

/* an app takes the receiver, as Scope and the Finder do (apps2.c hold_radio / give_back) */
void UQ_HoldRadio(void)
{
	SCAN_Stop();
	WR_Monitor(false);
	gListen = gActive;
}

void UQ_GiveBack(void)
{
	WR_Mute(false);
	gListen = gActive;
	DW_Reset();
	APP_Retune();
}

/* ------------------------------------------------------------------------------------------- the FM radio's line */
/* the FM screen's line under the card: the time (teal) and the RadioText a line at a time, the next every 2.5 s */
static bool uq_same(const char *a, const char *b)
{
	while (*a && *a == *b) {
		a++;
		b++;
	}
	return *a == *b;
}

bool UQ_FmLine(int y)
{
	char t[66], tm[10], line[40];
	int n = WXT_Text(t, sizeof t), x = 4, w, pages = 0, page;
	const char *p = t;

	if (!n && !WXT_TimeValid())
		return false;
	if (WXT_TimeValid()) {
		WXT_Format(tm);
		x = gfx_text(&F_SMALLB, n ? 4 : 64 - gfx_text_w(&F_SMALLB, tm) / 2, y, tm, C_TEAL) + 5;
	}
	if (!n)
		return true;
	w = 124 - x;
	/* how many lines the text takes at this width, then the one to show now. (0.1.2b) The count is kept until the text
	 * or the width changes: measuring every line again at every redraw kept the main loop long while FM played */
	static char s_pg_t[66];
	static int s_pg_w = -1, s_pg_n;
	if (s_pg_w == w && uq_same(s_pg_t, t))
		pages = s_pg_n;
	else for (const char *q = t; *q; pages++) {
		int k = 0, brk = -1;
		while (q[k] && k < (int)sizeof line - 1) {
			line[k] = q[k];
			line[k + 1] = 0;
			if (gfx_text_w(&F_SMALL, line) > w)
				break;
			if (q[k] == ' ')
				brk = k;
			k++;
		}
		if (q[k] && brk > 0)
			k = brk;
		if (!k)
			k = 1;
		q += k;
		while (*q == ' ')
			q++;
	}
	if (s_pg_w != w || !uq_same(s_pg_t, t)) {
		wx_strcpy(s_pg_t, t, sizeof s_pg_t);
		s_pg_w = w;
		s_pg_n = pages;
	}
	page = (int)(SYSTEM_Ms() / 2500u % (uint32_t)(pages ? pages : 1));
	for (int i = 0; *p; i++) {
		int k = 0, brk = -1;
		while (p[k] && k < (int)sizeof line - 1) {
			line[k] = p[k];
			line[k + 1] = 0;
			if (gfx_text_w(&F_SMALL, line) > w)
				break;
			if (p[k] == ' ')
				brk = k;
			k++;
		}
		if (p[k] && brk > 0)
			k = brk;
		if (!k)
			k = 1;
		if (i == page) {
			line[k] = 0;
			gfx_text(&F_SMALL, x, y, line, C_TEXT);
			break;
		}
		p += k;
		while (*p == ' ')
			p++;
	}
	return true;
}
