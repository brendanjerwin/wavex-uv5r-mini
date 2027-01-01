/* WaveX Mini / wavexradio.com: the home screen, the apps, the status bar with its island, messages, boot. Our own code.
 *
 * The WaveX iPhone look on the Mini's 128 x 128 screen. Home shows one side, full screen: a large card with the
 * frequency, pills, an S-meter. PTT A sends on A and brings A up, PTT B sends on B and brings B up (app.c picks the
 * side; the screen follows gActive); A/B swaps them without sending. The side that isn't shown lives in the island
 * at the top, which grows and lights when that side is heard (dual watch) or sends.
 *
 * Every screen is drawn whole into the frame (gfx.c) whenever something on it may have changed, and at least every
 * 100 ms; gfx_present() sends the panel only the tiles that changed. */
#include "wavex/look.h"
#include "wavex/wx.h"
#include "wavex/uniq.h"
#include "wavex/txp.h"
#include "wavex/zone.h"
#include "wavex/zui.h"
#include "wavex/phone.h"
#include "driver/keyboard.h"
#include "driver/system.h"
#include "radio/tones.h"
#include "store/channels.h"
#include "store/settings.h"

#define BAR_H    12                     /* the status bar */
#define CARD_Y   14
#define CARD_H   103
#define DOTS_Y   122
#define FRAME_MS 100u                   /* drawn again this often while something on it is live ... */
#define IDLE_MS  250u                   /* ... and this often when nothing is (the battery, the island) */
#define ENTRY_VFO_MAX 7                 /* the digits of a frequency typed on home (XXX.XXXX MHz, 0.1.1) */

static Screen_t s_scr = SCR_MAIN;
static Screen_t s_from[SCR_COUNT];
static bool     s_force = true;
static uint32_t s_drawn_ms;
static char     s_note[28];
static uint16_t s_note_col;
static uint32_t s_note_ms;
static bool     s_note_on;
/* the slide between A and B, and between app pages: the frames left and the direction. Only with Settings > Display &
 * sound > Slides on (gOwn.slides, off by default): on the radio's panel each frame of a slide changes every tile, so it
 * is a whole screen sent (about 0.12 s; the five took 0.6 s on a test radio, torn as they went). Off, the new side
 * or page is drawn once, at once. On, a slide is one frame for each pass of the main loop (UI_Tick), never more: PTT,
 * the keys, the cable and the time-out are looked at between its frames as always. */
static uint8_t  s_shown = 0xFF;          /* the side home showed last */
static int8_t   s_slide_dir;
static uint8_t  s_slide_n, s_slide_from;
static uint8_t  s_island_w;              /* the island's width now (it grows and shrinks over a few frames) */
static uint8_t  s_island_want;
static uint8_t  s_app_i, s_page;         /* the apps: the selected item; the page shown */
static uint8_t  s_page_from;
static int8_t   s_page_dir;
static uint8_t  s_page_n;

static const uint8_t SLIDE[] = { 92, 58, 32, 15, 5 };    /* how far the new one still has to come, of 128 */
#define SLIDE_N (sizeof SLIDE)

/* ------------------------------------------------------------------------------------------- the apps
 * (0.1.2) Grouped by theme as the WaveX DM-32's grid: each group starts a page of its own (six apps a page; a bigger
 * group goes on over the next page), so the pages read: the radio, tune and check, hunt and measure, ham tools, fun and
 * time, the radio itself (a group with no app yet has no page). The places planned for the apps coming from the other 0.1.2 branches are noted in each group, so
 * the pages stay grouped when they come in; the dock is as before. */
enum { G_RADIO = 0, G_TUNE, G_HUNT, G_HAM, G_FUN, G_SYS };
typedef struct { uint8_t icon; uint16_t col; const char *name; uint8_t scr, group; } App;
/* every app, at its number (look.h AP_*) */
static const App ALL[AP_COUNT] = {
	[AP_TEXT]    = { IC_BUBBLE, C_GREEN, "Text", SCR_TEXT, G_RADIO },
	[AP_SCAN]    = { IC_SCAN, C_RED, "Scanner", SCR_SCAN, G_RADIO },
	[AP_SCOPE]   = { IC_SCOPE, C_MINT, "Scope", SCR_SCOPE, G_RADIO },
	[AP_FINDER]  = { IC_FINDER, C_BLUE, "Finder", SCR_FINDER, G_RADIO },
	[AP_RECENT]  = { IC_RECENT, C_PURPLE, "Recent", SCR_RECENT, G_RADIO },
	[AP_ZONES]   = { IC_PIN, C_INDIGO, "Zones", SCR_ZONES, G_RADIO },
	[AP_APRS]    = { IC_PIN, C_GREEN, "APRS", SCR_APRS, G_TUNE },
	[AP_SAT]     = { IC_SAT, C_TEAL, "Satellites", SCR_SAT, G_TUNE },
	[AP_LISTS]   = { IC_LISTS, C_ORANGE, "Lists", SCR_LISTS, G_TUNE },
	[AP_WEATHER] = { IC_WEATHER, C_CYAN, "Weather", SCR_WEATHER, G_TUNE },
	[AP_FOX]     = { IC_FOX, C_ORANGE, "Fox", SCR_FOX, G_TUNE },
	[AP_DFIND]   = { IC_DFIND, C_ORANGE, "Direction", SCR_DFIND, G_TUNE },
	[AP_GAMES]   = { IC_GAMES, C_GREEN, "Games", SCR_GAMES, G_SYS },
	[AP_TOOLS]   = { IC_TOOLS, C_GRAY, "Tools", SCR_TOOLS, G_SYS },
	[AP_RFI]     = { IC_RFI, C_RED, "RFI hunt", SCR_RFI, G_SYS },
	[AP_ABOUT]   = { IC_INFO, C_INDIGO, "About", SCR_ABOUT, G_SYS },
	/* 0.2.0 */
	[AP_MATCH]   = { IC_MATCH, C_BLUE, "Can't talk", SCR_MATCH, G_HUNT },
	[AP_DOCTOR]  = { IC_DOCTOR, C_RED, "Doctor", SCR_DOCTOR, G_HUNT },
	[AP_PICS]    = { IC_PICTURE, C_PURPLE, "Pictures", SCR_PICS, G_HUNT },
	[AP_PHONE]   = { IC_PHONE, C_INDIGO, "Phone", SCR_PHONE, G_HUNT },
	[AP_ALERTS]  = { IC_ALERT, C_ORANGE, "Warnings", SCR_ALERTS, G_HUNT },
	[AP_WHERE]   = { IC_PIN, C_TEAL, "Position", SCR_WHERE, G_HUNT },
	[AP_SIMPLE]  = { IC_SIMPLE, C_PINK, "Simple", SCR_SIMPLE, G_SYS },
	[AP_SOS]     = { IC_SOS, C_RED, "SOS card", SCR_SOS, G_SYS },
};
/* the order as built: the radio; ham and hunting; the rest (Tools holds the small ones); then 0.2.0's page, so that
 * every app from before stays where the fingers know it */
static const uint8_t BUILT[] = {
	AP_TEXT, AP_SCAN, AP_SCOPE, AP_FINDER, AP_RECENT, AP_ZONES,
	AP_APRS, AP_SAT, AP_LISTS, AP_WEATHER, AP_FOX, AP_DFIND,
	AP_GAMES, AP_TOOLS, AP_RFI, AP_ABOUT, AP_SIMPLE, AP_SOS,
	AP_MATCH, AP_DOCTOR, AP_PICS, AP_PHONE, AP_ALERTS, AP_WHERE,
};
static uint8_t  s_grid[AP_COUNT];        /* the apps shown, in order (the CPS's Studio can change both) */
static uint8_t  s_grid_n;
#define APPS(i) ALL[s_grid[i]]
#define APP_N   ((unsigned)s_grid_n)

void UI_GridSet(void)                     /* gX changed */
{
	s_grid_n = (uint8_t)LOOK_Grid(s_grid, BUILT, sizeof BUILT);
	s_app_i = s_page = s_page_n = 0;
}
#define PER_PAGE 6

/* the pages, six apps each: page p's first app and the one after its last (APP_N past the last page); returns how many
 * pages there are (0.2.0: as built the groups fill whole pages, and an order of the user's own has no groups) */
static unsigned page_span(unsigned p, unsigned *first, unsigned *end)
{
	*first = p * PER_PAGE < APP_N ? p * PER_PAGE : APP_N;
	*end = *first + PER_PAGE < APP_N ? *first + PER_PAGE : APP_N;
	return (APP_N + PER_PAGE - 1u) / PER_PAGE;
}

static unsigned page_count(void)
{
	unsigned a, b;
	return page_span(0, &a, &b);
}

static unsigned page_of(unsigned i)       /* the page app i is on */
{
	for (unsigned p = 0, a, b; p < page_count(); p++) {
		page_span(p, &a, &b);
		if (i >= a && i < b)
			return p;
	}
	return 0;
}

static unsigned page_first(unsigned p)
{
	unsigned a, b;
	page_span(p, &a, &b);
	return a;
}
#define PAGES   page_count()
/* the dock, as the WaveX DM-32's row of four: the keypad's bottom row opens them (7 8 9 #) */
static const App DOCK[4] = {
	{ IC_LIST, C_GREEN, "Channels", SCR_CHANNELS, 0 }, { IC_NOTE, C_PINK, "FM radio", SCR_FM, 0 },
	{ IC_TOWER, C_BLUE, "Radio", SCR_MAIN, 0 },        { IC_GEAR, C_GRAY, "Settings", SCR_SETTINGS, 0 },
};
#define ITEMS (APP_N + 4)

static bool s_backing;
bool UI_Backing(void) { return s_backing; }

Screen_t UI_Now(void) { return s_scr; }

static void go(Screen_t s, bool remember)
{
	if (SIMPLE_On() && s != SCR_SOS && s != SCR_RANGE && !SIMPLE_May(s))   /* (0.2.0) simple mode: whatever asks for a screen, it stays */
		s = SCR_SIMPLE;
	if (s_scr != s && s_scr != SCR_MAIN && s_scr != SCR_APPS)
		APPS_Close(s_scr);
	if (remember && s != s_scr)
		s_from[s] = s_scr;
	s_scr = s;
	gEntryN = 0;
	if (s != SCR_MAIN && s != SCR_APPS)
		APPS_Open(s);
	if (s == SCR_MAIN)
		s_shown = gActive;               /* no slide when coming back home */
	UI_Draw(true);
}

void UI_Go(Screen_t s)
{
	if (s == SCR_MAIN || s == SCR_APPS)
		s_from[s] = SCR_MAIN;
	go(s, false);
	if (s != SCR_MAIN && s != SCR_APPS)
		s_from[s] = SCR_APPS;
}

void UI_Open(Screen_t s) { go(s, true); }

void UI_Back(void)
{
	Screen_t b = s_from[s_scr];
	s_backing = true;                /* (0.2.1) Settings and Tools come back on the row that was opened (apps.c) */
	go(b == s_scr ? SCR_APPS : b, false);
	s_backing = false;
}

/* FM watch (fm.c): the radio heard something while FM played. From the FM radio's own screen, home shows it (the island
 * shows it everywhere else). */
void UI_FmHeard(void)
{
	if (s_scr == SCR_FM)
		UI_Go(SCR_MAIN);
	else
		s_force = true;
}

void UI_Note(const char *msg, uint16_t col)
{
	wx_strcpy(s_note, msg, sizeof s_note);
	s_note_col = col;
	s_note_ms = SYSTEM_Ms();
	s_note_on = true;
	s_force = true;
}

/* ------------------------------------------------------------------------------------------- shared parts */
int UI_SUnits(char *b, int dbm)
{
	int s = dbm <= -121 ? 0 : dbm >= -73 ? 9 : (dbm + 127) / 6;   /* S9 = -73 dBm, 6 dB a unit */
	b[0] = 'S';
	b[1] = (char)('0' + s);
	b[2] = 0;
	if (dbm > -73 + 2) {
		int over = (dbm + 73 + 5) / 10 * 10;
		if (over >= 10) {
			b[2] = '+';
			wx_dec(b + 3, (uint32_t)(over > 60 ? 60 : over), 0);
			return 1;
		}
	}
	return 0;
}

uint8_t UI_Bars(void)
{
	int dbm = WR_Dbm();
	if (APP_Transmitting())
		return 4;
	return (uint8_t)(dbm < -118 ? 0 : dbm < -103 ? 1 : dbm < -88 ? 2 : dbm < -75 ? 3 : 4);
}

/* the S-meter: S1-S9 shading teal to orange, +10 to +60 red; unlit segments a dark shade of their colour */
static uint16_t seg_col(int i)
{
	static const uint16_t C[9] = {
		RGB(64, 200, 224), RGB(70, 210, 200), RGB(80, 216, 170), RGB(100, 220, 130), RGB(150, 222, 90),
		RGB(205, 222, 60), RGB(255, 214, 10), RGB(255, 186, 10), RGB(255, 159, 10),
	};
	return i < 9 ? C[i] : C_RED;
}

/* 13 segments: S1-S9, a white tick, then +10 to +40; 108 pixels wide, centred in w. lit: how many are lit. */
void UI_MeterSegs(int x, int y, int w, int lit, uint16_t only, bool dim)
{
	int sx = x + (w - 108) / 2;
	for (int i = 0; i < 13; i++) {
		uint16_t c = only ? only : seg_col(i);
		if (i == 9) {
			gfx_rrect(sx, y - 2, 2, 10, 1, dim ? C_DIM3 : C_TEXT);
			sx += 4;
		}
		/* unlit: a tint of its colour over a mid grey, plain to see on the radio's panel (0.1.1; 0.1 had 5/32 over
		 * the card, which the panel showed as black) */
		gfx_rrect(sx, y, 7, 6, 2, i < lit ? c : dim ? gfx_mix(seg_col(i), C_CARD2, 6, 32) : gfx_mix(seg_col(i), C_HAIR, 11, 32));
		sx += 8;
	}
}

int UI_MeterLit(int dbm)
{
	int lit = dbm <= -127 ? 0 : dbm < -73 ? (dbm + 127) / 6 + 1 : 9 + (dbm + 73 + 5) / 10;
	return lit > 13 ? 13 : lit;
}

/* the scale under it: 1 3 5 7 9 +20 +40 */
void UI_MeterScale(int x, int y, int w)
{
	static const struct { uint8_t seg; const char *t; } L[] = {
		{ 0, "1" }, { 2, "3" }, { 4, "5" }, { 6, "7" }, { 8, "9" }, { 10, "+20" }, { 12, "+40" },
	};
	int sx = x + (w - 108) / 2;
	for (unsigned i = 0; i < sizeof L / sizeof L[0]; i++) {
		int cx = sx + L[i].seg * 8 + (L[i].seg >= 9 ? 4 : 0) + 3;
		gfx_text_c(&F_TINY, cx + (L[i].seg >= 9 ? 1 : 0), y, L[i].t,
		           L[i].seg == 8 ? C_ORANGE : L[i].seg > 8 ? gfx_mix(C_RED, C_CARD, 14, 16) : C_DIM);
	}
}

void UI_Meter(int x, int y, int w, int dbm, bool live, bool tx)
{
	UI_MeterSegs(x, y, w, live && !tx ? UI_MeterLit(dbm) : 0, 0, tx);
}

void UI_Switch(int x, int y, bool on)
{
	gfx_rrect(x, y, 22, 13, 6, on ? C_GREEN : C_DIM3);
	gfx_disc16((x + (on ? 15 : 6)) * 16 + 8, y * 16 + 6 * 16 + 8, 5 * 16 + 4, C_TEXT);
}

/* the battery: a white pill with the level in it, red when low; empty: a red rim and a red sliver (not "unknown") */
static void battery(int x, int y)
{
	uint8_t p = BATT_Percent();
	bool empty = BATT_Empty() || p == 0;
	int fill = empty ? 2 : p == 0xFF ? 0 : (p * 14 + 50) / 100;   /* 0.1.8: 14 = the whole inside (13 left a gap at 100 %) */
	uint16_t c = empty || (p != 0xFF && p <= 15) ? C_RED : p != 0xFF && p <= 25 ? C_YELLOW : C_TEXT;
	uint16_t rim = empty ? C_RED : gfx_mix(C_TEXT, C_BG, 9, 16);

	gfx_rframe(x, y, 18, 9, 3, 1, rim);
	gfx_rrect(x + 18, y + 3, 2, 3, 1, rim);
	if (fill > 0)
		gfx_rrect(x + 2, y + 2, fill < 2 ? 2 : fill, 5, 1, c);
}

static void bars(int x, int y)
{
	uint8_t n = UI_Bars();
	for (int i = 0; i < 4; i++) {
		int h = 3 + i * 2;
		gfx_rrect(x + i * 3, y + 8 - h, 2, h, 1, i < n ? (APP_Transmitting() ? C_RED : C_TEXT) : C_DIM3);
	}
}

static void freq_short(char *b, uint32_t f)       /* 446.006 */
{
	wx_freq(b, f);
	b[wx_strlen(b) - 2] = 0;
}

static uint32_t tx_left_s(void)
{
	extern uint32_t UI_TxStartMs;
	uint32_t used = SYSTEM_Ms() - UI_TxStartMs, tot = APP_TotMs();
	return used >= tot ? 0 : (tot - used + 999u) / 1000u;
}

static void mmss(char *b, uint32_t s)
{
	wx_dec(b, s / 60u, 0);
	int n = wx_strlen(b);
	b[n] = ':';
	b[n + 1] = (char)('0' + s % 60u / 10u);
	b[n + 2] = (char)('0' + s % 10u);
	b[n + 3] = 0;
}

/* The island: a black pill at the top. Home: the side not shown ("B 446.006"); it grows and lights green with
 * the S units while that side is heard, red while it sends. Elsewhere: empty, lighting up the same way for the
 * side the radio is on. A message takes it over for 2 s. (0.1.1c) Its width comes from what it shows, with room
 * for the longest reading (S9+40) and the longest time left, so nothing in it runs into anything else and it
 * doesn't change size while a signal comes and goes; UI_StatusBar keeps what is beside it SB_GAP pixels clear. */
#define SB_GAP 4
static void island(void)
{
	char b[28], f[12], one[2];
	uint8_t other = gActive ^ 1u;
	bool home = s_scr == SCR_MAIN;
	uint8_t side = home ? other : gListen;
	bool tx = APP_Transmitting() && APP_TxSide() == side;
	bool rx = !APP_Transmitting() && gListen == side && WR_Open();
	bool fm = FM_State() == FM_PLAY && s_scr != SCR_FM;     /* the FM radio playing: a note and its frequency */
	const char *who = APP_Transmitting() ? 0 : WHO_Line();
	const WxFont *whof = who && gfx_text_w(&F_SMALLB, who) > 108 ? &F_SMALL : &F_SMALLB;
	int want, x, y = 1, h = 11, lw;
	uint16_t edge = C_HAIR;

	one[0] = side ? 'B' : 'A';
	one[1] = 0;
	lw = gfx_text_w(&F_SMALLB, one);
	freq_short(f, gSide[side].t.rx);
	if (s_note_on) {
		want = gfx_text_w(&F_SMALLB, s_note) + 16;
		if (want > 124) want = 124;
	} else if (who) {                             /* (0.2.0) the name tag just heard (who.c) */
		want = gfx_text_w(whof, who) + 16;
		if (want > 124) want = 124;
	} else if (tx)                                /* the dot, the side, "TX 10:00" */
		want = 12 + lw + 3 + gfx_text_w(&F_SMALLB, "TX 10:00") + 6;
	else if (rx)                                  /* the dot, the side, the frequency (home) or RX, the reading */
		want = 12 + lw + 3 + (home ? gfx_text_w(&F_SMALL, f) : gfx_text_w(&F_SMALLB, "RX")) + 4
		     + gfx_text_w(&F_SMALLB, "S9+40") + 6;
	else if (fm)
		want = 47;
	else if (home && !LOOK_Hides(3)) {            /* home: the side and its frequency, 3 pixels from the ends; */
		want = lw + 2 + gfx_text_w(&F_SMALL, f) + 6;   /* A and B the same width */
		if (want < 54)
			want = 54;
	} else
		want = 0;                             /* 0.1.6: nothing to show, no empty box */
	/* grow or shrink a few pixels a frame */
	s_island_want = (uint8_t)want;
	if (!s_island_w)
		s_island_w = (uint8_t)want;
	else if (s_island_w < want)
		s_island_w = (uint8_t)(s_island_w + (want - s_island_w + 1) / 2);
	else if (s_island_w > want)
		s_island_w = (uint8_t)(s_island_w - (s_island_w - want + 1) / 2);
	if (!s_island_w)
		return;
	x = 64 - s_island_w / 2;
	if (s_note_on)
		edge = gfx_mix(s_note_col, C_BG, 7, 16);
	else if (who)
		edge = gfx_mix(C_TEAL, C_BG, 7, 16);
	else if (tx)
		edge = gfx_mix(C_RED, C_BG, 8, 16);
	else if (rx)
		edge = gfx_mix(C_GREEN, C_BG, 8, 16);
	else if (fm)
		edge = gfx_mix(C_PINK, C_BG, 7, 16);
	gfx_rrect(x - 1, y - 1, s_island_w + 2, h + 2, 7, edge);
	gfx_rrect(x, y, s_island_w, h, 6, C_BG);
	if (s_island_w + 4 < want || s_island_w > want + 4)
		return;                               /* still changing size: no text yet */
	gfx_clip(x + 2, y, s_island_w - 4, h);
	if (s_note_on) {
		gfx_text_c(&F_SMALLB, 64, 9, s_note, s_note_col);
	} else if (who) {
		gfx_text_c(whof, 64, 9, who, C_TEAL);
	} else if (tx || rx) {
		uint16_t c = tx ? C_RED : C_GREEN;
		int cx = x + 6;
		gfx_disc16(cx * 16 + 8, 6 * 16 + 8, 40, c);
		cx += 6;
		cx = gfx_text(&F_SMALLB, cx, 9, one, C_TEXT) + 3;
		if (tx) {
			mmss(f, tx_left_s());
			wx_strcpy(b, "TX ", sizeof b);
			wx_cat(b, f);
			gfx_text(&F_SMALLB, cx, 9, b, C_RED);
		} else {
			if (home)
				cx = gfx_text(&F_SMALL, cx, 9, f, C_DIM) + 4;
			else
				cx = gfx_text(&F_SMALLB, cx, 9, "RX", C_GREEN) + 4;
			UI_SUnits(b, WR_Dbm());
			gfx_text_r(&F_SMALLB, x + s_island_w - 6, 9, b, C_GREEN);
		}
	} else if (fm) {
		uint32_t k = FM_Khz();
		int cx;
		wx_dec(f, k / 1000u, 0);
		{
			int n = wx_strlen(f);
			f[n] = '.';
			f[n + 1] = (char)('0' + k / 100u % 10u);
			f[n + 2] = 0;
		}
		cx = x + (s_island_w - 9 - 3 - gfx_text_w(&F_SMALLB, f)) / 2;
		gfx_icon(IC_NOTE, 9, cx, 2, C_PINK);
		gfx_text(&F_SMALLB, cx + 12, 9, f, C_TEXT);
	} else if (home && !LOOK_Hides(3)) {
		int cx = x + (s_island_w - lw - 2 - gfx_text_w(&F_SMALL, f)) / 2;
		cx = gfx_text(&F_SMALLB, cx, 9, one, DW_On() ? C_TEAL : C_TEXT) + 2;   /* teal: dual watch listens to it */
		gfx_text(&F_SMALL, cx, 9, f, C_DIM);
	}
	gfx_clip_all();
}

/* (0.1.1c) Beside the island only what fits with SB_GAP clear pixels to its edge (on the radio's panel two pixels
 * looked like touching): on the left the lock, SCAN / MON / DW (small letters if that is what fits), the TEXT bubble,
 * or WaveX when none of them shows; on the right the battery, and the bars when they fit too. As the island grows
 * over them they go, and come back as it shrinks. */
#ifdef WX_HOST_TEXT_CHECK
int UI_HostIslandW(void) { return s_island_w; }      /* the PC harness checks the gaps */
#endif
void UI_StatusBar(void)
{
	int x = 2, xl, xr, il = 64 - s_island_w / 2 - 1;
	bool any = false;
	const char *st = SCAN_On() ? "SCAN" : WR_MonitorOn() ? "MON" : DW_On() ? "DW" : RELAY_On() ? "RLY" : 0;   /* (0.2.0) the relay runs */

	gfx_fill(0, 0, 128, BAR_H, C_BG);
	island();
	xl = il - SB_GAP;                         /* the left side's items end before this */
	xr = il + s_island_w + 2 + SB_GAP;        /* and the right side's start here or later */
	if (gLocked && x + 7 <= xl) {
		gfx_icon(IC_LOCK, 7, x, 2, C_ORANGE);
		x += 9;
		any = true;
	}
	if (st) {
		uint16_t c = SCAN_On() ? C_RED : WR_MonitorOn() ? C_ORANGE : C_TEAL;
		if (x + gfx_text_w(&F_SMALLB, st) <= xl) {
			x = gfx_text(&F_SMALLB, x, 9, st, c) + 3;
			any = true;
		} else if (x + gfx_text_w(&F_TINY, st) <= xl) {
			x = gfx_text(&F_TINY, x, 8, st, c) + 3;
			any = true;
		}
	}
	/* texts unread (green). 0.1.4 (0.1.3 notes: "a small message icon that won't go away"): the grey one for
	 * TEXT listening outside its app was there all the time, so it read as a glitch; it is left out */
	if (TXR_Unread() && x + 9 <= xl) {
		gfx_icon(IC_BUBBLE, 9, x, 2, C_GREEN);
		x += 11;
		any = true;
	}
	if (!any && x + gfx_text_w(&F_SMALLB, "WaveX") <= xl)
		gfx_text(&F_SMALLB, x, 9, "WaveX", C_TEXT);
	if (LOOK_Hides(4) && BATT_Percent() != 0xFF) {      /* (0.2.0) the battery as a number */
		char b[8];
		wx_dec(b, BATT_Percent(), 0);
		wx_cat(b, "%");
		if (126 - gfx_text_w(&F_SMALLB, b) >= xr)
			gfx_text_r(&F_SMALLB, 126, 9, b, BATT_Percent() <= 15 ? C_RED : C_TEXT);
	} else if (108 >= xr) {
		battery(108, 1);
		if (96 >= xr)
			bars(96, 1);
	}
}

/* a title under the status bar, centred, with the WaveX line under it: blue to purple to pink, fading at the ends */
void UI_Title(const char *t)
{
	int w = gfx_text_w(&F_TITLE, t);
	int x0 = 64 - w / 2 - 6, x1 = 64 + (w + 1) / 2 + 6;

	gfx_text_c(&F_TITLE, 64, 25, t, C_TEXT);
	for (int x = x0; x < x1; x++) {
		int i = x - x0, n = x1 - x0;
		uint16_t c = i < n / 2 ? gfx_mix(C_PURPLE, C_BLUE, (unsigned)i, (unsigned)(n / 2))
		                       : gfx_mix(C_PINK, C_PURPLE, (unsigned)(i - n / 2), (unsigned)(n - n / 2));
		int edge = i < 8 ? i : n - 1 - i < 8 ? n - 1 - i : 8;
		gfx_fill(x, 28, 1, 1, gfx_mix(c, C_BG, (unsigned)(edge * 2 + 1), 17));
	}
}

void UI_Hint(const char *s)
{
	gfx_text_c(&F_SMALL, 64, 125, s, C_DIM2);
}

/* ------------------------------------------------------------------------------------------- home */
uint32_t UI_TxStartMs;
static bool s_was_tx;

static int8_t pill(int x, int y, const char *s, uint16_t bg, uint16_t fg)   /* fg C_WHITE on a colour */
{
	int w = gfx_text_w(&F_SMALLB, s) + 9;
	gfx_rrect(x, y, w, 12, 6, bg);
	gfx_text(&F_SMALLB, x + 5, y + 9, s, fg);
	return (int8_t)w;
}

/* (0.1.1) the receive tone ("rx 100.0", "rx D023N"); or, when only a sent one is set, that one ("tx D023N") */
static void tone_text(char *b, const WxTune *t)
{
	char tf[10];
	b[0] = 0;
	if (t->rx_tone || t->tx_tone) {
		wx_cat(b, t->rx_tone ? "rx " : "tx ");
		TONE_Format(tf, t->rx_tone ? t->rx_tone : t->tx_tone);
		wx_cat(b, tf);
	}
}

/* the TX range chip's width on the card's top line (0: Ham + GMRS, none shown) */
/* the chip on the card's top line: FULL (TX range Full) or RX (Listen only; 0.1.2: or this side only receives, a
 * receive-only channel or a LISTS preset); none in Ham + GMRS */
static const WxSide *s_chip_side;
static const char *chip_text(void)
{
	if ((s_chip_side && s_chip_side->rx_only) || WR_TxRange() == TXRANGE_LISTEN)
		return "RX";
	return WR_TxRange() == TXRANGE_FULL ? "FULL" : 0;
}

static int range_chip_w(void)
{
	const char *t = chip_text();
	return t ? gfx_text_w(&F_SMALLB, t) + 8 : 0;
}

/* (0.1.1c) where a channel's name must end on the card's top line: before the tag and the TX range chip as they
 * stand while a signal is open (the dot at the right), so the name stays put when one opens; with neither, before
 * the dot */
static int name_lim(const char *tag)
{
	int r = 111;

	if (!tag && !range_chip_w())
		return 110;
	if (tag)
		r -= gfx_text_w(&F_SMALLB, tag) + 4;
	if (range_chip_w())
		r -= range_chip_w() + 4;
	return r;
}

/* the row under the pills: the tone, the offset, and the power as a chip that can't be missed (LOW grey, HIGH orange) */
static void row_tones(const WxSide *d, int y)
{
	char b[28];
	int x;

	b[0] = 0;
	if (!LOOK_Hides(1))
		tone_text(b, &d->t);
	x = 8;
	if (b[0])
		x = gfx_text(&F_BODYB, x, y, b, C_TEAL) + 5;
	if (!d->t.tx)
		gfx_text(&F_BODYB, x, y, "RX only", C_ORANGE);
	else if (d->t.tx != d->t.rx) {
		uint32_t off = d->t.tx > d->t.rx ? d->t.tx - d->t.rx : d->t.rx - d->t.tx;
		b[0] = d->t.tx > d->t.rx ? '+' : '-';
		freq_short(b + 1, off);
		/* 0.600 */
		gfx_text(&F_BODYB, x, y, b, C_DIM);
	} else if (!b[0])
		gfx_text(&F_BODYB, x, y, "Simplex", C_DIM);
	{
		const char *pw = d->t.power ? "LOW" : "HIGH";
		int w = gfx_text_w(&F_SMALLB, pw) + 8;
		gfx_rrect(120 - w, y - 9, w, 12, 4, d->t.power ? C_DIM3 : C_ORANGE);
		gfx_text(&F_SMALLB, 124 - w, y, pw, C_WHITE);
	}
}

/* the meter and, under it, the reading; what it sends while it sends */
static void row_meter(const WxSide *d, bool tx, bool here, bool open, int dbm, int y0)
{
	char b[28], f[14];

	if (LOOK_Hides(0) && !tx)
		return;
	int y = y0;
	if (tx)
		UI_MeterSegs(8, y, 112, d->t.power ? 5 : 11, C_RED, false);
	else
		UI_Meter(8, y, 112, dbm, open || (here && WR_Carrier()) || (here && WR_MonitorOn()), false);
	UI_MeterScale(8, y + 13, 112);
	/* the reading */
	y = y0 + 23;
	if (tx) {
		uint32_t t = d->t.tx;
		gfx_text(&F_ROW, 8, y, "On air", C_RED);
		uint8_t svc = TXP_Service(t);              /* (0.1.1 review N1) what it belongs to, as TEXT's rules see it */
		gfx_text_r(&F_BODYB, 120, y, svc == SVC_GMRS ? "GMRS" : svc != SVC_HAM ? "Full range"
		           : t < 20000000u ? "2 m band" : t < 30000000u ? "1.25 m band" : "70 cm band", C_DIM);
	} else {
		bool over = UI_SUnits(b, dbm) && here && (open || WR_Carrier());
		gfx_text(&F_ROW, 8, y, here ? b : "S0", over ? C_RED : open ? C_TEXT : C_DIM);
		if (here && dbm >= -140) {             /* (no reading yet just after start: nothing) */
			int v = dbm < 0 ? -dbm : dbm;
			f[0] = '-';
			wx_dec(f + 1, (uint32_t)v, 0);
			wx_cat(f, " dBm");
			gfx_text_r(&F_BODYB, 120, y, f, open ? C_TEXT : C_DIM);
		}
	}
}

/* (0.2.0) home's other styles (gX.home_style): 1 tall figures, 2 the channel's name big, 3 minimal. Typing a frequency
 * uses the card as built. The same card, the same facts, laid out for what the user wants to see first. */
static void card_styled(uint8_t s, uint8_t style)
{
	const WxSide *d = &gSide[s];
	bool tx = APP_Transmitting() && APP_TxSide() == s, here = gListen == s && !APP_Transmitting();
	bool open = here && WR_Open();
	int dbm = here ? WR_Dbm() : -130, x, n;
	const char *nm = d->mode == MODE_CH && d->name[0] ? d->name : 0;
	uint16_t main_c = tx ? C_RED : C_TEXT;
	char f[14], b[28], z[4];

	gfx_clip(2, CARD_Y, 124, CARD_H);
	if (style != 3)
		gfx_rrect(2, CARD_Y, 124, CARD_H, 12, C_CARD);
	if (tx)
		gfx_rframe(2, CARD_Y, 124, CARD_H, 12, 1, C_RED);
	wx_freq(f, tx ? d->t.tx : d->t.rx);            /* 146.52000: the last two digits (three over 1000 MHz) small */
	n = wx_strlen(f);
	{
		int k = n > 9 ? 3 : 2;
		for (int i = 0; i <= k; i++)
			z[i] = i < k ? f[n - k + i] : 0;
		f[n - k] = 0;
	}
	if (d->mode == MODE_CH)
		wx_dec(b, d->ch + 1u, 3);
	else
		wx_strcpy(b, "VFO", sizeof b);
	if (style == 3) {                              /* minimal: the frequency (or the name) in the middle, one line under it */
		int y = CARD_Y + 47, w;
		if (nm) {
			const WxFont *fn = gfx_text_w(&F_BIG, nm) <= 120 ? &F_BIG : gfx_text_w(&F_TITLE, nm) <= 120 ? &F_TITLE : &F_ROW;
			gfx_text_c(fn, 64, CARD_Y + 22, nm, main_c);
		} else
			gfx_text_c(&F_ROW, 64, CARD_Y + 20, tx ? "TX" : "VFO", tx ? C_RED : C_DIM);
		w = gfx_text_w(&F_NUM, f) + 2 + gfx_text_w(&F_ROW, z);
		x = gfx_text(&F_NUM, 64 - w / 2, y, f, main_c) + 2;
		gfx_text(&F_ROW, x, y, z, C_DIM);
		wx_strcpy(b, d->mode == MODE_CH ? "Ch " : "VFO", sizeof b);
		if (d->mode == MODE_CH)
			wx_dec(b + wx_strlen(b), d->ch + 1u, 0);
		wx_cat(b, d->t.am ? "  AM" : d->t.narrow ? "  NFM" : "  FM");
		wx_cat(b, !d->t.tx ? "  RX only" : d->t.power ? "  Low" : "  High");
		/* (1.0.3) the side in its red circle, as in the other styles: a grey letter was missed for the top bar's */
		const WxFont *fb = gfx_text_w(&F_BODYB, b) <= 104 ? &F_BODYB : &F_SMALLB;
		w = gfx_text_w(fb, b);
		x = 64 - (w + 17) / 2;
		gfx_disc16((x + 6) * 16, (CARD_Y + 59) * 16 + 8, 6 * 16, C_RED);
		gfx_text_c(&F_SMALLB, x + 6, CARD_Y + 63, s ? "B" : "A", C_WHITE);
		gfx_text(fb, x + 17, CARD_Y + 63, b, C_DIM);
		row_meter(d, tx, here, open, dbm, CARD_Y + 74);
		gfx_clip_all();
		return;
	}
	/* the top line: the side, what it is, a dot while something is heard */
	gfx_disc16(14 * 16, (CARD_Y + 9) * 16 + 8, 6 * 16, C_RED);
	gfx_text_c(&F_SMALLB, 14, CARD_Y + 13, s ? "B" : "A", C_WHITE);
	/* the channel's number too, unless its name needs the room */
	if (tx || style != 1 || !nm || 24 + gfx_text_w(&F_ROW, b) + 5 + gfx_text_w(&F_SMALLB, nm) <= 110)
		x = gfx_text(&F_ROW, 24, CARD_Y + 13, b, C_DIM) + 5;
	else
		x = 24;
	if (tx) {
		mmss(b, tx_left_s());
		gfx_text_r(&F_ROW, 111, CARD_Y + 13, b, C_RED);
	} else if (style == 1 && nm)
		gfx_text_fit(gfx_text_w(&F_ROW, nm) <= 110 - x ? &F_ROW : &F_SMALLB, x, CARD_Y + 13, 110 - x, nm, C_TEXT);
	else if (style == 2) {
		x = gfx_text(&F_ROW, x, CARD_Y + 13, f, C_TEXT);
		gfx_text(&F_SMALL, x + 1, CARD_Y + 13, z, C_DIM);
	}
	if (tx || open)
		gfx_disc16(117 * 16 + 8, (CARD_Y + 9) * 16 + 8, 54, tx ? C_RED : C_GREEN);
	if (style == 1 || !nm) {                       /* tall figures (a VFO has no name: its frequency instead) */
		int y = CARD_Y + 49;
		x = gfx_text(&F_TALL, 8, y, f, main_c) + 1;
		gfx_text(&F_SMALL, x, y - 18, "MHz", C_DIM);
		gfx_text(&F_ROW, x, y, z, C_DIM);
	} else if (gfx_text_w(&F_BIG, nm) <= 112)
		gfx_text_c(&F_BIG, 64, CARD_Y + 43, nm, main_c);
	else {                                         /* the name on two lines, at the last space that fits, else in two halves */
		char one[14];
		int len = wx_strlen(nm), cut = 0;
		for (int i = 1; i < len && i < 13; i++) {
			wx_strcpy(one, nm, i + 1);
			if (nm[i] == ' ' && gfx_text_w(&F_BIG, one) <= 112)
				cut = i;
		}
		if (!cut)
			cut = (len + 1) / 2;
		wx_strcpy(one, nm, cut + 1);
		gfx_text_c(&F_BIG, 64, CARD_Y + 34, one, main_c);
		gfx_text_c(&F_BIG, 64, CARD_Y + 52, nm + cut + (nm[cut] == ' '), main_c);
	}
	row_tones(d, CARD_Y + 66);
	row_meter(d, tx, here, open, dbm, CARD_Y + 74);
	gfx_clip_all();
}

/* one side's card, drawn at x offset dx (the slide) */
static void card(uint8_t s, int dx)
{
	const WxSide *d = &gSide[s];
	bool tx = APP_Transmitting() && APP_TxSide() == s;
	bool here = gListen == s && !APP_Transmitting();
	bool open = here && WR_Open();
	bool entry = gEntryN && s == gActive && !dx && !tx;   /* (0.1.1 review B2) while it sends, the frequency it sends on */
	bool scan = SCAN_On() && s == gActive;
	char b[28], f[14];
	int x, y, dbm = here ? WR_Dbm() : -130;
	uint16_t top = tx ? C_RED : C_TEXT;
	const char *tag = d->t.tx && d->t.tx == d->t.rx && gWxTalkaround ? "TA"
	                : gWxReverse && d->t.tx && d->t.tx != d->t.rx ? "REV" : 0;

	s_chip_side = d;                                    /* (0.1.2) the chip on the top line is this side's */
	gfx_origin(dx);
	gfx_clip(2, CARD_Y, 124, CARD_H);
	gfx_rrect(2, CARD_Y, 124, CARD_H, 12, C_CARD);
	if (tx)                                             /* a red edge while it sends */
		gfx_rframe(2, CARD_Y, 124, CARD_H, 12, 1, gfx_mix(C_RED, C_CARD, 10, 16));

	/* the top line: what it is, or TX with the power and the time left */
	y = CARD_Y + 13;
	if (tx) {
		mmss(f, tx_left_s());
		wx_strcpy(b, d->t.power ? "TX Low  " : "TX High  ", sizeof b);
		wx_cat(b, f);
		gfx_text(&F_ROW, 8, y, b, C_RED);
	} else if (entry) {
		gfx_text(&F_ROW, 8, y, d->mode == MODE_CH ? "Channel number" : "Frequency", C_BLUE);
	} else if (d->mode == MODE_CH) {
		/* (0.1.1c) the number and the name; a name too long for that leaves the number out (the pill under the
		 * frequency shows it), then takes a smaller font, then a smaller one, and only then is cut short */
		const char *nm = d->name[0] ? d->name : "Channel";
		int lim = name_lim(tag);
		wx_dec(b, d->ch + 1u, 3);
		x = 8 + gfx_text_w(&F_ROW, b) + 5;
		if (x + gfx_text_w(&F_ROW, nm) <= lim) {
			gfx_text(&F_ROW, 8, y, b, C_DIM);
			gfx_text(&F_ROW, x, y, nm, top);
		} else if (8 + gfx_text_w(&F_ROW, nm) <= lim)
			gfx_text(&F_ROW, 8, y, nm, top);
		else if (8 + gfx_text_w(&F_BODYB, nm) <= lim)
			gfx_text(&F_BODYB, 8, y, nm, top);
		else if (8 + gfx_text_w(&F_SMALLB, nm) <= lim)
			gfx_text(&F_SMALLB, 8, y, nm, top);
		else if (8 + gfx_text_w(&F_TINY, nm) <= lim)
			gfx_text(&F_TINY, 8, y - 1, nm, top);
		else
			gfx_text_fit(&F_SMALLB, 8, y, lim - 8, nm, top);
	} else {
		x = gfx_text(&F_ROW, 8, y, "VFO", top) + 5;
		{
			uint16_t st = APP_Step(s);
			wx_dec(b, st / 100u, 0);
			if (st % 100u) {
				int n = wx_strlen(b);
				b[n++] = '.';
				b[n++] = (char)('0' + st % 100u / 10u);
				if (st % 10u)
					b[n++] = (char)('0' + st % 10u);
				b[n] = 0;
			}
			wx_cat(b, "k");
			if (!LOOK_Hides(2))
				gfx_text(&F_BODY, x, y, b, C_DIM2);
		}
	}
	if (tx || open)
		gfx_disc16(117 * 16 + 8, (CARD_Y + 9) * 16 + 8, 54, tx ? C_RED : C_GREEN);
	if (tag && !tx)                                     /* Reverse or Talkaround is on: a small orange tag */
		gfx_text_r(&F_SMALLB, tx || open ? 111 : 119, CARD_Y + 12, tag, C_ORANGE);
	if (!tx && !entry && range_chip_w()) {             /* (0.1.1) the TX range when it isn't Ham + GMRS */
		int w = range_chip_w(), right = (tx || open ? 111 : 119) - (tag ? gfx_text_w(&F_SMALLB, tag) + 4 : 0);
		bool full = chip_text()[0] == 'F';
		gfx_rframe(right - w, CARD_Y + 3, w, 12, 5, 1, full ? C_ORANGE : C_DIM);
		gfx_text_c(&F_SMALLB, right - w / 2, CARD_Y + 12, full ? "FULL" : "RX", full ? C_ORANGE : C_DIM);
	}

	/* the frequency: MHz and kHz large, then a column with MHz over the last two digits */
	y = CARD_Y + 35;
	if (entry) {
		/* as home shows a frequency: XXX.XXX large, then a column with MHz over the seventh digit (0.1.1); a bar where
		 * each digit still to come goes, the next one blue */
		int n = 0;
		uint8_t len = d->mode == MODE_CH ? 3 : 6;
		for (int i = 0; i < len; i++) {
			if (i == 3 && d->mode == MODE_VFO)
				f[n++] = '.';
			f[n++] = i < gEntryN ? gEntry[i] : '-';
		}
		f[n] = 0;
		x = 8;
		for (int i = 0; f[i]; i++) {
			char one[2] = { f[i], 0 };
			if (f[i] == '-') {                   /* a digit still to come: a bar where it will be */
				bool next = i == (d->mode == MODE_VFO && gEntryN >= 3 ? gEntryN + 1 : gEntryN);
				gfx_rrect(x + 1, y - 2, F_NUM.num - 2, 3, 1, next ? C_BLUE : C_DIM3);
				x += F_NUM.num;
			} else
				x = gfx_text(&F_NUM, x, y, one, C_TEXT);
		}
		if (d->mode == MODE_VFO) {
			x += 2;
			gfx_text(&F_SMALL, x, y - 9, "MHz", C_DIM);
			if (gEntryN >= ENTRY_VFO_MAX) {
				char one[2] = { gEntry[ENTRY_VFO_MAX - 1], 0 };
				gfx_text(&F_ROW, x, y, one, C_TEXT);
			} else
				gfx_rrect(x + 1, y - 2, 6, 3, 1, gEntryN == ENTRY_VFO_MAX - 1 ? C_BLUE : C_DIM3);
		}
	} else {
		uint32_t fr = tx ? d->t.tx : d->t.rx;
		int n, k;
		wx_freq(f, fr);                       /* 146.52000; from 1000 MHz (0.1.1) 1296.00000: three small digits */
		n = wx_strlen(f);
		k = n > 9 ? 3 : 2;
		for (int i = 0; i < k; i++)
			b[i] = f[n - k + i];
		b[k] = 0;
		f[n - k] = 0;
		x = gfx_text(&F_NUM, 8, y, f, tx ? C_RED : C_TEXT) + 2;
		gfx_text(&F_SMALL, x, y - 9, "MHz", C_DIM);
		gfx_text(&F_ROW, x, y, b, tx ? gfx_mix(C_RED, C_CARD, 10, 16) : C_DIM);
	}

	/* the pills: the side, VFO or the channel, the squelch, the mode */
	y = CARD_Y + 42;
	gfx_disc16(14 * 16, (y + 6) * 16, 6 * 16, C_RED);
	gfx_text_c(&F_SMALLB, 14, y + 9, s ? "B" : "A", C_WHITE);
	x = 23;
	if (scan)
		x += pill(x, y, "SCAN", C_RED, C_WHITE) + 4;
	else if (d->mode == MODE_CH) {
		wx_dec(b, d->ch + 1u, 3);
		x += pill(x, y, b, C_BLUE, C_WHITE) + 4;
	} else
		x += pill(x, y, "VFO", C_BLUE, C_WHITE) + 4;
	if (WR_MonitorOn() && here)
		x += pill(x, y, "MON", C_ORANGE, C_WHITE) + 4;
	else {
		wx_strcpy(b, "SQ ", sizeof b);
		wx_dec(b + 3, d->t.squelch, 0);
		x += pill(x, y, b, C_ORANGE, C_WHITE) + 4;
	}
	pill(x, y, d->t.am ? "AM" : d->t.narrow ? "NFM" : "FM", C_GREEN, C_WHITE);

	/* tones, the offset, the power; while typing, the keys (0.1.1) */
	y = CARD_Y + 66;
	if (entry) {
		gfx_text(&F_SMALL, 8, y, d->mode == MODE_CH ? "#/MENU done   EXIT cancel" : "#/MENU done   EXIT delete", C_DIM);
		goto meter;
	}
	row_tones(d, y);

	/* the meter: the signal, or while it sends the power in red */
meter:
	row_meter(d, tx, here, open, dbm, CARD_Y + 74);
	gfx_clip_all();
	gfx_origin(0);
}

static void page_dots_at(int cx, int y, int n, int cur, int from, int step, int steps)
{
	/* n dots, the one shown a wider white pill; while sliding, the pill moves */
	int gap = 8, x0 = cx - (n * gap) / 2;
	for (int i = 0; i < n; i++)
		gfx_disc16((x0 + i * gap + 4) * 16, y * 16, 40, C_DIM3);
	{
		int a = x0 + from * gap + 4, b = x0 + cur * gap + 4;
		int px = steps ? a + (b - a) * step / steps : b;
		gfx_rrect(px - 5, y - 2, 10, 5, 2, C_TEXT);
	}
}

static void page_dots(int y, int n, int cur, int from, int step, int steps)
{
	page_dots_at(64, y, n, cur, from, step, steps);
}

/* (0.1.2) the side's zone under its card (zone.h ZN_Label: channel mode, a zone chosen, Show zone on): a pin and the
 * name at the left, whole (a smaller font when it needs one), and the page dots at the right; the card's own lines
 * are as they were. 4 clear pixels from the name to the dots. */
#define ZLINE_X    15
#define ZLINE_DOTS 112                  /* the dots' centre: their pill from 103 */
#define ZLINE_END  (ZLINE_DOTS - 9 - 4)
static bool zone_line(uint8_t s)
{
	char z[ZN_NAME_LEN + 1];
	const WxFont *f = &F_SMALLB;
	int x = ZLINE_X;

	if (!ZN_Label(s, z))
		return false;
	if (x + gfx_text_w(f, z) > ZLINE_END)
		f = &F_SMALL;
	if (x + gfx_text_w(f, z) > ZLINE_END)
		f = &F_TINY;
	if (x + gfx_text_w(f, z) > ZLINE_END)
		x = 4;                                  /* the widest names: whole, without the pin */
	else
		gfx_icon(IC_PIN, 9, 4, 118, C_TEAL);
	gfx_text_fit(f, x, 126, ZLINE_END - x, z, C_TEXT);
	return true;
}

/* a text heard outside the TEXT app (background listening): a banner over the card for a few seconds, as iOS shows a
 * message; MENU opens TEXT meanwhile */
static void banner(void)
{
	const TxrMsg *m = TXR_Banner();
	char b[12];
	uint8_t st[2], ln[2], n = 0;

	if (!m)
		return;
	gfx_rrect(4, 15, 120, 37, 10, gfx_mix(C_CARD2, C_BG, 14, 16));
	gfx_rframe(4, 15, 120, 37, 10, 1, C_HAIR);
	gfx_round_tile(IC_BUBBLE, 9, 20, 14, 9, C_GREEN);
	wx_strcpy(b, "TEXT ", sizeof b);
	b[5] = "0123456789ABCDEF"[m->id >> 4];
	b[6] = "0123456789ABCDEF"[m->id & 15u];
	b[7] = 0;
	gfx_text(&F_SMALLB, 27, 27, b, C_TEXT);
	gfx_text_r(&F_SMALL, 119, 27, "now", C_DIM);
	/* the text: two lines at most, the second cut with an ellipsis */
	{
		const char *t = m->text;
		int len = wx_strlen(t), i = 0, w = 108;
		while (i < len && n < 2) {
			char line[52];
			int k = 0, brk = -1;
			while (i + k < len) {
				line[k] = t[i + k];
				line[k + 1] = 0;
				if (gfx_text_w(&F_BODY, line) > w)
					break;
				if (t[i + k] == ' ')
					brk = k;
				k++;
			}
			if (i + k < len && brk > 0 && n == 0)
				k = brk;
			st[n] = (uint8_t)i;
			ln[n] = (uint8_t)k;
			n++;
			i += k;
			while (i < len && t[i] == ' ')
				i++;
		}
		for (uint8_t l = 0; l < n; l++) {
			char line[52];
			for (uint8_t k = 0; k < ln[l]; k++)
				line[k] = t[st[l] + k];
			line[ln[l]] = 0;
			if (l == 1 && st[1] + ln[1] < len)
				gfx_text_fit(&F_BODY, 10, 39 + l * 10, w, t + st[1], C_TEXT);
			else
				gfx_text(&F_BODY, 10, 39 + l * 10, line, C_TEXT);
		}
	}
}

static void home(void)
{
	if (!LOOK_Backdrop(BAR_H, 128))
		gfx_fill(0, BAR_H, 128, 128 - BAR_H, C_BG);
	if (s_shown == 0xFF)
		s_shown = gActive;
	if (s_shown != gActive && !s_slide_n) {      /* the side changed: the new one at once, or (Slides on) slid in */
		if (gOwn.slides) {
			s_slide_from = s_shown;
			s_slide_dir = gActive > s_shown ? 1 : -1;
			s_slide_n = SLIDE_N;
		}
		s_shown = gActive;
	}
	if (s_slide_n) {
		int k = SLIDE[SLIDE_N - s_slide_n];
		int nx = s_slide_dir * k;                    /* the new card's x */
		card(s_slide_from, nx - s_slide_dir * 128);
		card(gActive, nx);
		page_dots(DOTS_Y, 2, gActive, s_slide_from, (int)(SLIDE_N - s_slide_n) + 1, (int)SLIDE_N + 1);
		s_slide_n--;
	} else {
		if (LOOK_Home() && !gEntryN)
			card_styled(gActive, LOOK_Home());
		else
			card(gActive, 0);
		if (zone_line(gActive))
			page_dots_at(ZLINE_DOTS, DOTS_Y, 2, gActive, gActive, 0, 0);
		else
			page_dots(DOTS_Y, 2, gActive, gActive, 0, 0);
	}
	banner();
}

/* ------------------------------------------------------------------------------------------- the app grid
 * As the WaveX DM-32's apps: pages of tiles (three by two here) and a dock of four. UP / DOWN go from app to app in
 * reading order: across the rows of the page shown, then through the dock, then on to the next page, round and round
 * (holding repeats). MENU opens the one chosen; EXIT in an app comes back here with it still chosen; EXIT here goes home.
 * The digits as on the keypad: 1-6 the tile at that place on the page, 7 8 9 # the dock (the keypad's bottom row),
 * 0 the next page, * the page before. */
/* 0.1.1: laid out again so each thing has rows of its own (on the radio the chosen tile's ring ran into its name and
 * the keys' hint sat on the page dots). Rows: 0-11 the status bar; 12-41 the first tiles' ring (the tile 15-38), 42
 * clear, 43-49 the names' capitals and 50-51 their descenders (a glyph sits on the 7 rows above its baseline), 52
 * clear; the second row the same 41 px on (to 92); 93-94 clear; 95-99 the page dots, or the chosen dock app's name
 * (94-100, descenders to 102: the dock has no labels, as iOS); 103-126 the dock and its ring. The keys' hint is gone:
 * the dots and the dock say it. */
#define GRID_Y0   15           /* the first row of tiles (its ring, 3 px up, stays clear of the status bar) */
#define GRID_DY   41
#define TILE      24
#define GRID_X0   12           /* the first column; the others 40 px on */
#define LABEL_DY  35           /* the name's baseline under the tile's top */
#define DOTS_GY   97           /* the page dots (95-99) */
#define NAME_GY   101          /* or the chosen dock app's name: its baseline */
#define DOCK_Y    104          /* the dock (its ring from 103) */
static void grid_page(int page, int dx)
{
	unsigned first, end;

	page_span((unsigned)page, &first, &end);
	gfx_origin(dx);
	for (int k = 0; k < PER_PAGE; k++) {
		unsigned i = first + (unsigned)k;
		int col = k % 3, row = k / 3;
		int x = GRID_X0 + col * 40, y = GRID_Y0 + row * GRID_DY;
		bool sel = i == s_app_i;
		if (i >= end)
			break;
		if (sel)
			gfx_rframe(x - 3, y - 3, TILE + 6, TILE + 6, 9, 2, C_TEXT);
		gfx_tile(APPS(i).icon, x, y, TILE, 18, APPS(i).col);
		if (APPS(i).scr == SCR_TEXT && TXR_Unread()) {   /* texts heard outside the app: a badge, as iOS */
			char b[4];
			wx_dec(b, TXR_Unread() > 9u ? 9u : TXR_Unread(), 0);
			gfx_disc16((x + TILE - 1) * 16, (y + 1) * 16, 88, C_RED);
			gfx_text_c(&F_TINY, x + TILE - 1, y + 4, b, C_WHITE);
		}
		if (APPS(i).scr == SCR_PHONE) {                  /* (1.0.6) what it is */
			gfx_rrect(x + TILE - 9, y - 3, 13, 9, 4, C_BLUE);
			gfx_text_c(&F_TINY, x + TILE - 2, y + 4, "BT", C_WHITE);
		}
		gfx_text_c(sel ? &F_SMALLB : &F_SMALL, x + TILE / 2, y + LABEL_DY, APPS(i).name, sel ? C_TEXT : C_DIM);
	}
	gfx_origin(0);
}

static void apps(void)
{
	unsigned sel_row = s_app_i < APP_N ? (s_app_i - page_first(s_page)) / 3 : 9;

	gfx_fill(0, BAR_H, 128, 128 - BAR_H, C_BG);
	/* the WaveX touch: a navy glow behind the row the selection is in */
	if (sel_row < 2 && !s_page_n) {
		int y = GRID_Y0 - 3 + (int)sel_row * GRID_DY;
		gfx_vgrad(0, y, 128, 19, C_BG, C_NAVY);
		gfx_vgrad(0, y + 19, 128, 19, C_NAVY, C_BG);
	}
	if (s_page_n) {
		int k = SLIDE[SLIDE_N - s_page_n];
		int nx = s_page_dir * k;
		grid_page(s_page_from, nx - s_page_dir * 128);
		grid_page(s_page, nx);
		s_page_n--;
	} else
		grid_page(s_page, 0);
	/* the page dots, or the name of the dock app chosen (the dock has no labels, as iOS) */
	if (s_app_i >= APP_N)
		gfx_text_c(&F_SMALLB, 64, NAME_GY, DOCK[s_app_i - APP_N].name, C_TEXT);
	else
		page_dots(DOTS_GY, PAGES, s_page, s_page_n ? s_page_from : s_page, s_page_n ? (int)(SLIDE_N - s_page_n) : 0,
		          s_page_n ? (int)SLIDE_N : 0);
	/* the dock */
	gfx_rrect(4, DOCK_Y, 120, 23, 11, C_CARD2);
	for (int i = 0; i < 4; i++) {
		int cx = 22 + i * 28;
		if (s_app_i == APP_N + (unsigned)i)
			gfx_rframe(cx - 12, DOCK_Y - 1, 24, 24, 12, 2, C_TEXT);
		gfx_round_tile(DOCK[i].icon, cx - 9, DOCK_Y + 2, 18, 12, DOCK[i].col);
	}
}

/* choose item i (an app, or the dock: APP_N + 0-3) with the page shown; a new page is drawn at once, or (Slides on)
 * slides in */
static void select_on(unsigned i, uint8_t page)
{
	s_app_i = (uint8_t)i;
	if (page != s_page) {
		if (gOwn.slides) {
			s_page_from = s_page;
			s_page_dir = page > s_page ? 1 : -1;
			s_page_n = SLIDE_N;
		}
		s_page = page;
	}
}

static void apps_select(unsigned i) { select_on(i, (uint8_t)(i < APP_N ? page_of(i) : s_page)); }

/* UP / DOWN: one step in reading order (a page's apps, the dock, the next page's apps ...) */
static void grid_step(int dir)
{
	unsigned i = s_app_i, first, last;

	page_span(s_page, &first, &last);
	last--;                                                           /* the page's last app */

	if (dir > 0) {
		if (i < APP_N)
			apps_select(i < last ? i + 1 : APP_N);                   /* the page's last app: on to the dock */
		else if (i < APP_N + 3u)
			apps_select(i + 1);
		else
			apps_select(page_first((s_page + 1u) % PAGES));              /* past the dock: the next page */
	} else {
		if (i < APP_N && i > first)
			apps_select(i - 1);
		else if (i < APP_N)                                           /* the page's first app: back to the dock, */
			select_on(APP_N + 3u, (uint8_t)((s_page + PAGES - 1u) % PAGES));   /* after the page before */
		else if (i > APP_N)
			apps_select(i - 1);
		else
			apps_select(last);                                        /* the dock's first: the page's last app */
	}
}

static void open_item(unsigned i)
{
	const App *a = i < APP_N ? &APPS(i) : &DOCK[i - APP_N];
	UI_Go((Screen_t)a->scr);                      /* an app: EXIT comes back to the grid (UI_Go) */
}

/* ------------------------------------------------------------------------------------------- drawing */
/* where the screens are, for the emulator's tests (tests/emu_session.py "expect"; nothing on the radio reads it):
 * [0] the screen | the app chosen in the grid << 8 | its page << 16 | the side shown << 24 | the FM radio's state << 28,
 * [1] the FM radio's frequency in kHz (in TEXT: txtradio.c TXR_Where). Written at every frame. */
volatile uint32_t gUiWhere[4];

static void render(void)
{
	gUiWhere[0] = (uint32_t)s_scr | (uint32_t)s_app_i << 8 | (uint32_t)s_page << 16 | (uint32_t)(gActive & 1u) << 24
	              | (uint32_t)(FM_State() & 7u) << 28;
	gUiWhere[1] = s_scr == SCR_TEXT ? TXR_Where() : s_scr == SCR_ZONES ? ZUI_Where() : SIG_Owns(s_scr) ? SIG_Where() : FM_Khz();
	gUiWhere[2] = gSide[gActive].t.rx;   /* (0.1.1) the shown side's frequency and the digits being typed */
	gUiWhere[3] = gEntryN;
	if (TXR_Hold() || SIG_Hold() || ALERT_Hold()) {    /* a TEXT packet coming in, the ID or GMRS data keyed: later (the timing; 0.1.1: */
		s_force = true;                /* keys and screen changes wait too, not only the ticks); 0.1.2: a signalling app's */
		return;                        /* packet coming in or timed send (sig.c) */
	}
	gfx_clip_all();
	gfx_origin(0);
	switch (s_scr) {
	case SCR_MAIN: home(); break;
	case SCR_APPS: apps(); break;
	default:       gfx_fill(0, BAR_H, 128, 128 - BAR_H, C_BG); APPS_Draw(s_scr); break;
	}
	if (!UQ_NoBar(s_scr))
		UI_StatusBar();                  /* (SHARE's code is drawn on the whole screen) */
	gfx_present();
	s_drawn_ms = SYSTEM_Ms();
	s_force = false;
}

void UI_Draw(bool all)
{
	(void)all;
	render();
}

const char *APPS_Speak(char *v);
const char *UI_Speak(char *v)                 /* (0.2.0) what is chosen now, for the talking radio (talk.c) */
{
	if (s_scr == SCR_APPS)
		return s_app_i < APP_N ? ALL[s_grid[s_app_i]].name : DOCK[s_app_i - APP_N].name;
	return APPS_Speak(v);
}

void UI_Tick(void)
{
	bool tx = APP_Transmitting();
	bool live = tx || WR_Open() || WR_Carrier() || SCAN_On() || WR_MonitorOn() || gEntryN;
	uint32_t every = live ? FRAME_MS : IDLE_MS;

	if (tx && !s_was_tx)
		UI_TxStartMs = SYSTEM_Ms();
	s_was_tx = tx;
	if (TXR_Hold())                               /* a TEXT packet coming in, or the ID keyed: no redraw now */
		return;
	if (s_note_on && SYSTEM_Ms() - s_note_ms > 2000u) {
		s_note_on = false;
		s_force = true;
	}
	if (s_scr != SCR_MAIN && s_scr != SCR_APPS) {
		uint16_t e = APPS_Every(s_scr);
		APPS_Tick(s_scr);
		if (e && e < every)
			every = e;
	}
	if (s_force || s_slide_n || s_page_n || SYSTEM_Ms() - s_drawn_ms >= every
	    || (s_scr == SCR_MAIN && s_shown != gActive) || s_island_w != s_island_want)
		render();
}

/* ------------------------------------------------------------------------------------------- keys */
static int digit_of(uint8_t k)
{
	switch (k) {
	case KEY_0: return 0;
	case KEY_1: return 1;
	case KEY_2: return 2;
	case KEY_3: return 3;
	case KEY_4: return 4;
	case KEY_5: return 5;
	case KEY_6: return 6;
	case KEY_7: return 7;
	case KEY_8: return 8;
	case KEY_9: return 9;
	default:    return -1;
	}
}

/* Typing on home (0.1.1, as the WaveX DM-32): a frequency of up to seven digits (XXX.XXXX MHz), done at once on the
 * seventh, or with fewer by MENU or #; EXIT deletes the last digit (the last one gone, the entry closes). A channel
 * number: three digits, MENU or # sooner, EXIT cancels. */
/* (0.2.4) a typed frequency onto a side's VFO: seven digits (100 Hz) as typed, or 6.25 kHz within 50 Hz (0.1.1); fewer:
 * onto the 5 / 6.25 kHz grid (462562 is GMRS 1, 462.5625). Another frequency starts without the tones the last one had
 * (a tester: five airband channels typed in, every one saved with the VFO's old tone). false: out of range */
bool UI_TypeVfo(WxSide *d, const char *digits, int n)
{
	uint32_t v = 0;

	for (int i = 0; i < (n == ENTRY_VFO_MAX ? n : 6); i++)
		v = v * 10u + (i < n ? (uint32_t)(digits[i] - '0') : 0u);
	v = n == ENTRY_VFO_MAX ? wx_snap_fine(v * 10u) : wx_snap_entry(v * 100u);
	if (v < 1800000u || v > 99999999u || (v > 66000000u && v < 84000000u)) {
		UI_Note("Out of range", C_ORANGE);
		return false;
	}
	if (v != d->freq && (d->rx_tone || d->tx_tone)) {
		d->rx_tone = d->tx_tone = 0;
		UI_Note("Tones off", C_TEAL);
	}
	d->freq = v;
	return true;
}

static void entry_commit(void)
{
	WxSide *d = &gSide[gActive];

	if (d->mode == MODE_CH) {
		uint32_t v = 0;
		for (int i = 0; i < gEntryN; i++)
			v = v * 10u + (uint32_t)(gEntry[i] - '0');
		if (!v || v > CHANNEL_COUNT || !CHANNEL_Filled((uint16_t)(v - 1u)))
			UI_Note("Empty channel", C_ORANGE);
		else {
			d->ch = (uint16_t)(v - 1u);
			APP_SideChanged(gActive);
		}
	} else if (UI_TypeVfo(d, gEntry, gEntryN))
		APP_SideChanged(gActive);
	gEntryN = 0;
}

static void step_side(int dir)
{
	WxSide *d = &gSide[gActive];

	if (d->mode == MODE_CH) {
		int n = ZN_Next(gActive, d->ch, dir);   /* (0.1.2) within the side's zone, if it is in one */
		if (n >= 0)
			d->ch = (uint16_t)n;
	} else {
		uint32_t st = APP_Step(gActive);
		uint32_t f = d->freq / st * st;
		if (dir > 0)
			f += st;
		else if (f == d->freq)
			f -= st;
		/* (0.1.1) all the chip receives: 18-660 and 840-1300 MHz (typing goes to 999.9999; above it, the arrows) */
		if (f > 66000000u && f < 84000000u)
			f = dir > 0 ? 84000000u : 66000000u;
		if (f >= 1800000u && f <= 130000000u)
			d->freq = f;
	}
	APP_SideChanged(gActive);
}

static void main_key(uint8_t k, bool lng, bool rpt)
{
	WxSide *d = &gSide[gActive];
	int digit = digit_of(k);

	(void)rpt;
	if (digit >= 0) {
		if (SCAN_On())
			SCAN_Stop();
		if (gEntryN < (d->mode == MODE_CH ? 3 : ENTRY_VFO_MAX))
			gEntry[gEntryN++] = (char)('0' + digit);
		if (gEntryN == (d->mode == MODE_CH ? 3 : ENTRY_VFO_MAX))
			entry_commit();
		return;
	}
	if (gEntryN) {
		if (k == KEY_MENU || (k == KEY_HASH && !lng))
			entry_commit();
		else if (k == KEY_EXIT)
			gEntryN = d->mode == MODE_CH ? 0 : (uint8_t)(gEntryN - 1u);   /* a frequency: the last digit goes */
		return;
	}
	switch (k) {
	case KEY_MENU:
		if (TXR_Banner())                         /* a text just came in: MENU reads it */
			UI_Go(SCR_TEXT);
		else
			UI_Go(SCR_APPS);
		break;
	case KEY_EXIT:
		if (SCAN_On())
			SCAN_Stop();
		else if (TXR_Banner())
			TXR_Seen();
		break;
	case KEY_UP:
	case KEY_DOWN:
		if (SCAN_On())
			SCAN_Dir(k == KEY_UP ? 1 : -1);
		else
			step_side(k == KEY_UP ? 1 : -1);
		break;
	case KEY_AB:
		if (lng) {
			gStock.raw[SET_DUAL_WATCH] = gStock.raw[SET_DUAL_WATCH] ? 0 : 1;
			UI_Note(gStock.raw[SET_DUAL_WATCH] ? "Dual watch on" : "Dual watch off", C_TEAL);
			DW_Reset();
			APP_SaveSoon();
		} else {
			SCAN_Stop();
			gActive ^= 1u;
			gListen = gActive;
			DW_Reset();
			APP_Retune();
			APP_SaveSoon();
		}
		break;
	case KEY_VM:
		SCAN_Stop();
		if (lng) {                                /* (0.2.0) held: the channel menu (zui.c); it was on * until 0.1.9 */
			ZUI_Menu(-1);
			break;
		}
		if (d->mode == MODE_VFO) {
			int n = CHANNEL_Filled(d->ch) ? d->ch : CHANNEL_Next(d->ch, 1);
			if (n < 0) {
				UI_Note("No channels", C_ORANGE);
				break;
			}
			d->ch = (uint16_t)n;
			d->mode = MODE_CH;
		} else
			d->mode = MODE_VFO;
		APP_SideChanged(gActive);
		break;
	default:
		break;
	}
}

/* (1.0.6) A/B and V/M inside TEXT: as at home */
void UI_SideKey(uint8_t k) { main_key(k, false, false); }

static void grid_key(uint8_t k)
{
	int digit = digit_of(k);

	if (digit >= 1 && digit <= PER_PAGE) {          /* 1-6: the app at that place on this page (the keypad's shape) */
		unsigned a, end;
		page_span(s_page, &a, &end);
		a += (unsigned)(digit - 1);
		if (a < end) {
			s_app_i = (uint8_t)a;
			open_item(a);
		}
		return;
	}
	if (digit >= 7 || k == KEY_HASH) {              /* 7 8 9 #: the dock, the keypad's bottom row */
		unsigned a = APP_N + (unsigned)(k == KEY_HASH ? 3 : digit - 7);
		s_app_i = (uint8_t)a;
		open_item(a);
		return;
	}
	switch (k) {
	case KEY_UP:   grid_step(-1); break;
	case KEY_DOWN: grid_step(1); break;
	case KEY_0:    apps_select(page_first((s_page + 1u) % PAGES)); break;
	case KEY_STAR: apps_select(page_first((s_page + PAGES - 1u) % PAGES)); break;
	case KEY_MENU:
		open_item(s_app_i);
		return;
	case KEY_EXIT:
		UI_Go(SCR_MAIN);
		return;
	default:
		return;
	}
}

void UI_Key(uint8_t k, bool lng, bool rpt)
{
	switch (s_scr) {
	case SCR_MAIN: main_key(k, lng, rpt); break;
	case SCR_APPS: grid_key(k); break;
	default:       APPS_Key(s_scr, k, lng, rpt); break;
	}
	s_force = true;
	/* drawn now (A/B's new side too: one frame), unless a slide is to start: its frames are UI_Tick's, one a pass */
	if (!s_slide_n && !s_page_n && !(gOwn.slides && s_scr == SCR_MAIN && s_shown != gActive))
		render();
}

/* ------------------------------------------------------------------------------------------- boot and busy */
void UI_Boot(void)
{
	gfx_init();
	gfx_clip_all();
	LOOK_Apply();
	UI_GridSet();
	if (LOOK_Boot()) {                           /* (0.2.0) the user's own picture */
		gfx_invalidate();
		gfx_present();
		return;
	}
	gfx_fill(0, 0, 128, 128, C_BG);
	gfx_image(&wx_emblem, (128 - wx_emblem.w) / 2, 14);
	gfx_text_c(&F_BODY, 64, 14 + wx_emblem.h + 15, "Mini " WX_VERSION, C_DIM);
	gfx_text_c(&F_SMALL, 64, 122, "wavexradio.com", C_BLUE);
	gfx_invalidate();
	gfx_present();
}

void UI_Busy(const char *title, const char *line)
{
	bool batt = title[0] == 'B', bye = title[0] == 'W';

	gfx_clip_all();
	gfx_origin(0);
	gfx_fill(0, 0, 128, 128, C_BG);
	if (bye) {                                   /* power off: the emblem */
		gfx_image(&wx_emblem, (128 - wx_emblem.w) / 2, 24);
		if (line)
			gfx_text_c(&F_BODY, 64, 24 + wx_emblem.h + 16, line, C_DIM);
	} else {
		gfx_rrect(8, 20, 112, 88, 14, C_CARD);
		if (batt)
			gfx_tile(IC_BATTERY, 49, 30, 30, 18, C_RED);
		else
			gfx_tile(IC_LAPTOP, 49, 30, 30, 26, C_BLUE);
		gfx_text_c(&F_TITLE, 64, 82, title, C_TEXT);
		if (line)
			gfx_text_c(&F_BODY, 64, 98, line, batt ? C_RED : C_DIM);
	}
	gfx_invalidate();
	gfx_present();
}

/* (0.2.7) a new WaveX comes over the cable (prog.c); fup/blob.c's own screen goes on from it after the restart */
void UI_Update(uint8_t pct)
{
	gfx_clip_all();
	gfx_origin(0);
	gfx_fill(0, 0, 128, 128, C_BG);
	gfx_image(&wx_emblem, (128 - wx_emblem.w) / 2, 0);
	gfx_text_c(&F_TITLE, 64, 89, pct < 100 ? "Getting update" : "Restarting", C_TEXT);
	gfx_rrect(14, 96, 100, 8, 4, C_CARD);
	if (pct >= 8)
		gfx_rrect(14, 96, pct > 100 ? 100 : pct, 8, 4, C_BLUE);
	gfx_text_c(&F_BODY, 64, 120, "Leave it switched on", C_DIM);
	gfx_invalidate();
	gfx_present();
}

/* (0.2.0) the phone's channel and frequency buttons (phlink.c): the shown side, by the same steps and limits as the keys */
const char *UI_PhoneTune(uint8_t op, uint32_t v)
{
	WxSide *d = &gSide[gActive];

	if (APP_Transmitting())
		return "Not while sending";
	if (APPS2_HoldsRadio() || EXT_HoldsRadio(s_scr))
		return "Close the radio's app";
	SCAN_Stop();
	gEntryN = 0;
	switch (op) {
	case PHT_UP:
	case PHT_DOWN:
		step_side(op == PHT_UP ? 1 : -1);
		break;
	case PHT_FREQ:
		v = wx_snap_fine(v);
		if (v < 1800000u || v > 99999999u || (v > 66000000u && v < 84000000u))
			return "Out of range";
		d->mode = MODE_VFO;
		d->freq = v;
		APP_SideChanged(gActive);
		break;
	case PHT_SIDE:
		gActive ^= 1u;
		gListen = gActive;
		DW_Reset();
		APP_Retune();
		APP_SaveSoon();
		break;
	case PHT_CHANNEL:
		if (!v || v > CHANNEL_COUNT || !CHANNEL_Filled((uint16_t)(v - 1u)))
			return "Empty channel";
		d->mode = MODE_CH;
		d->ch = (uint16_t)(v - 1u);
		APP_SideChanged(gActive);
		break;
	default: {
		int n = CHANNEL_Filled(d->ch) ? d->ch : CHANNEL_Next(d->ch, 1);
		if (d->mode == MODE_VFO && n < 0)
			return "No channels";
		if (d->mode == MODE_VFO)
			d->ch = (uint16_t)n;
		d->mode = d->mode == MODE_VFO ? MODE_CH : MODE_VFO;
		APP_SideChanged(gActive);
		break;
	}
	}
	s_force = true;
	return 0;
}
