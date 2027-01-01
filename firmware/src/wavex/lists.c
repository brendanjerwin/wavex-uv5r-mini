/* WaveX Mini / wavexradio.com: LISTS: receive presets to tune the shown side's VFO from: the ham calling frequencies,
 * FRS / GMRS, MURS, NOAA weather (US and Canada), marine VHF by channel number, the air band's emergency and common
 * frequencies, the ISS, the 40 US CB channels, PMR446 and the US business "dot" frequencies. Our own code; the tables
 * are public band plans (FCC parts 80, 87, 90, 95, 97; NOAA; Environment Canada; Canadian Coast Guard; ARISS; ETSI).
 *
 * Choosing one only tunes: the VFO goes there, simplex, no tone (home shows it). The transmit rules and the TX range
 * are not changed by it: what may be sent is the transmit gate's to say as always. On top of that, the lists that are
 * receive only (weather, marine, air, the ISS, CB) tune the VFO receive only: while it stays on that frequency it
 * sends nothing ("Receive only"), whatever the TX range (app.c side_tune; a step or a typed frequency moves it off and
 * the gate decides again). CB is heard in AM (or FM: #); it never transmits, in any range. */
#include "wavex/apps3.h"
#include "wavex/lists.h"
#include "driver/keyboard.h"
#include "driver/system.h"

#define LIST_X 3
#define LIST_Y 31
#define ROW_H  17               /* the lists: a row each */
#define ROWS   5
#define PR_H   26               /* a list's entries: two lines each */
#define PR_ROWS 3

/* ------------------------------------------------------------------------------------------- the tables */
typedef struct { const char *label; uint32_t f; uint8_t flags; } Preset;

static const Preset HAM[] = {
	{ "2 m FM calling", 14652000, 0 },   { "70 cm FM calling", 44600000, 0 }, { "1.25 m calling", 22350000, 0 },
	{ "6 m FM calling", 5252500, 0 },    { "10 m FM calling", 2960000, 0 },   { "APRS (US)", 14439000, 0 },
	{ "2 m calling, EU", 14550000, 0 },  { "70 cm calling, EU", 43350000, 0 },
};
static const Preset MURS[] = {
	{ "MURS 1", 15182000, LP_N }, { "MURS 2", 15188000, LP_N }, { "MURS 3", 15194000, LP_N },
	{ "MURS 4", 15457000, 0 },    { "MURS 5", 15460000, 0 },
};
static const Preset WEATHER[] = {
	{ "WX1", 16255000, 0 }, { "WX2", 16240000, 0 }, { "WX3", 16247500, 0 }, { "WX4", 16242500, 0 },
	{ "WX5", 16245000, 0 }, { "WX6", 16250000, 0 }, { "WX7", 16252500, 0 },
	{ "Canada 21B", 16165000, 0 }, { "Canada 23B", 16175000, 0 }, { "Canada 83B", 16177500, 0 },
	{ "Canada 25B", 16185000, 0 }, { "Canada 28B", 16200000, 0 },
};
/* US VHF marine, by channel number (the ship's frequency; A: the US simplex use of an international duplex channel) */
static const Preset MARINE[] = {
	{ "01A Port ops", 15605000, 0 },      { "05A Port ops, VTS", 15625000, 0 }, { "06 Safety", 15630000, 0 },
	{ "07A Commercial", 15635000, 0 },    { "08 Commercial", 15640000, 0 },     { "09 Calling", 15645000, 0 },
	{ "10 Commercial", 15650000, 0 },     { "11 Commercial, VTS", 15655000, 0 }, { "12 Port ops, VTS", 15660000, 0 },
	{ "13 Bridge to bridge", 15665000, 0 }, { "14 Port ops, VTS", 15670000, 0 }, { "16 Distress, calling", 15680000, 0 },
	{ "17 State", 15685000, 0 },          { "18A Commercial", 15690000, 0 },    { "19A Commercial", 15695000, 0 },
	{ "20A Port ops", 15700000, 0 },      { "21A Coast Guard", 15705000, 0 },   { "22A Coast Guard", 15710000, 0 },
	{ "23A Coast Guard", 15715000, 0 },   { "63A Port ops, VTS", 15617500, 0 }, { "65A Port ops", 15627500, 0 },
	{ "66A Port ops", 15632500, 0 },      { "67 Commercial", 15637500, 0 },     { "68 Boaters", 15642500, 0 },
	{ "69 Boaters", 15647500, 0 },        { "71 Boaters", 15657500, 0 },        { "72 Boaters, ship", 15662500, 0 },
	{ "73 Port ops", 15667500, 0 },       { "74 Port ops", 15672500, 0 },       { "77 Port ops", 15687500, 0 },
	{ "78A Boaters", 15692500, 0 },       { "79A Commercial", 15697500, 0 },    { "80A Commercial", 15702500, 0 },
	{ "81A Government", 15707500, 0 },    { "82A Government", 15712500, 0 },    { "83A Coast Guard", 15717500, 0 },
	{ "88A Commercial", 15742500, 0 },
};
static const Preset AIR[] = {
	{ "Emergency", 12150000, 0 },  { "Search, rescue", 12310000, 0 }, { "Air to air", 12275000, 0 },
	{ "Helicopters", 12302500, 0 }, { "Multicom", 12290000, 0 },      { "UNICOM", 12280000, 0 },
};
static const Preset SPACE[] = {
	{ "ISS voice, SSTV", 14580000, 0 }, { "ISS APRS", 14582500, 0 }, { "ISS repeater", 43780000, 0 },
};
static const Preset BUSINESS[] = {
	{ "Red dot", 15162500, LP_N },     { "Purple dot", 15195500, LP_N }, { "Blue dot", 15457000, 0 },
	{ "Green dot", 15460000, 0 },      { "Brown dot", 46450000, LP_N },  { "Yellow dot", 46455000, LP_N },
	{ "J dot", 46776250, LP_N },       { "K dot", 46781250, LP_N },      { "Silver star", 46785000, LP_N },
	{ "Gold star", 46787500, LP_N },   { "Red star", 46790000, LP_N },   { "Blue star", 46792500, LP_N },
};
/* the 40 US CB channels: kHz above 26 965 (23 sits between 22 and 24's neighbours, as the plan has it) */
static const uint16_t CB_KHZ[40] = {
	0, 10, 20, 40, 50, 60, 70, 90, 100, 110, 120, 140, 150, 160, 170, 190, 200, 210, 220, 240,
	250, 260, 290, 270, 280, 300, 310, 320, 330, 340, 350, 360, 370, 380, 390, 400, 410, 420, 430, 440,
};

typedef struct {
	const char *name;
	uint8_t icon;
	uint16_t col;
	uint8_t flags;              /* for every entry: LP_RX, LP_AM */
	const Preset *p;            /* the entries, or 0: numbered (LISTS_Entry works them out) */
	uint8_t n;
} PList;

enum { L_HAM = 0, L_GMRS, L_MURS, L_WX, L_MARINE, L_AIR, L_SPACE, L_CB, L_PMR, L_BIZ, L_N };
static const PList LISTS[L_N] = {
	{ "Ham calling", IC_ANTENNA, C_BLUE, 0, HAM, sizeof HAM / sizeof HAM[0] },
	{ "FRS / GMRS", IC_RADIO, C_GREEN, 0, 0, 22 },
	{ "MURS", IC_RADIO, C_ORANGE, 0, MURS, sizeof MURS / sizeof MURS[0] },
	{ "Weather", IC_WEATHER, C_CYAN, LP_RX, WEATHER, sizeof WEATHER / sizeof WEATHER[0] },
	{ "Marine", IC_ANCHOR, C_BLUE, LP_RX, MARINE, sizeof MARINE / sizeof MARINE[0] },
	{ "Air", IC_PLANE, C_INDIGO, LP_RX | LP_AM, AIR, sizeof AIR / sizeof AIR[0] },
	{ "Space", IC_SAT, C_PURPLE, LP_RX, SPACE, sizeof SPACE / sizeof SPACE[0] },
	{ "CB", IC_RADIO, C_YELLOW, LP_RX | LP_AM, 0, 40 },
	{ "PMR446", IC_RADIO, C_PINK, 0, 0, 16 },
	{ "Business", IC_RADIO, C_GRAY, 0, BUSINESS, sizeof BUSINESS / sizeof BUSINESS[0] },
};

uint8_t LISTS_Count(void) { return L_N; }
const char *LISTS_Name(uint8_t l) { return l < L_N ? LISTS[l].name : ""; }
uint8_t LISTS_Size(uint8_t l) { return l < L_N ? LISTS[l].n : 0; }

/* entry i of list l: its label (b, at least 24 bytes), frequency and flags (the list's with its own); false past the end */
bool LISTS_Entry(uint8_t l, uint8_t i, char *b, uint32_t *f, uint8_t *flags)
{
	const PList *p;

	if (l >= L_N || i >= LISTS[l].n)
		return false;
	p = &LISTS[l];
	*flags = p->flags;
	if (p->p) {
		wx_strcpy(b, p->p[i].label, 24);
		*f = p->p[i].f;
		*flags |= p->p[i].flags;
		return true;
	}
	switch (l) {
	case L_GMRS:                              /* 1-7 462.5625 + 25 kHz; 8-14 the same at 467; 15-22 462.550 + 25 kHz */
		*f = i < 7u ? 46256250u + i * 2500u : i < 14u ? 46756250u + (i - 7u) * 2500u : 46255000u + (i - 14u) * 2500u;
		if (i >= 7u && i < 14u)
			*flags |= LP_N;                   /* 8-14: narrow, FRS and GMRS alike */
		wx_strcpy(b, "Ch ", 24);
		break;
	case L_CB:
		*f = 2696500u + CB_KHZ[i] * 100u;
		wx_strcpy(b, i == 8u ? "CB 9 Emergency" : i == 18u ? "CB 19 Highway" : "CB ", 24);
		if (i == 8u || i == 18u)
			return true;
		break;
	default:                                  /* PMR446: 446.00625 + 12.5 kHz */
		*f = 44600625u + i * 1250u;
		*flags |= LP_N;
		wx_strcpy(b, "PMR ", 24);
		break;
	}
	wx_dec(b + wx_strlen(b), i + 1u, 0);
	return true;
}

/* the first number in a label ("16 Distress" 16, "Ch 7" 7, "WX3" 3, "Canada 21B" 21); 0 none */
uint16_t LISTS_Number(const char *s)
{
	uint16_t v = 0;
	while (*s && (*s < '0' || *s > '9'))
		s++;
	while (*s >= '0' && *s <= '9')
		v = (uint16_t)(v * 10u + (uint16_t)(*s++ - '0'));
	return v;
}

/* "146.520", "462.5625", "446.00625", "26.965": three decimals at least, more only when they aren't 0 */
char *LISTS_Freq(char *b, uint32_t f)
{
	int n;
	wx_freq(b, f);
	n = wx_strlen(b);
	while (n > 0 && b[n - 1] == '0' && b[n - 4] != '.')
		b[--n] = 0;
	return b;
}

/* ------------------------------------------------------------------------------------------- the screens */
typedef struct {
	uint8_t  list;              /* 0xFF: the lists themselves */
	uint8_t  sel, top;
	uint8_t  lsel, ltop;        /* where the lists' page was */
	uint16_t typed;             /* a channel number being typed */
	uint32_t typed_ms;
} ListsUi;
static ListsUi s_ui = { 0xFF, 0, 0, 0, 0, 0, 0 };

static void scrollbar(int h, int n, int top)
{
	int bh, by;
	if (n <= ROWS)
		return;
	bh = h * ROWS / n;
	if (bh < 8)
		bh = 8;
	by = LIST_Y + (h - bh) * top / (n - ROWS);
	gfx_rrect(LIST_X + 120, by + 2, 2, bh - 4, 1, C_DIM3);
}

static void row_bg(int r, int rows, bool sel, bool line_before, int line_x)
{
	int y = LIST_Y + r * ROW_H;
	if (sel)
		gfx_rrect(LIST_X + 1, y + (r == 0 ? 1 : 0), 120, ROW_H - (r == 0 || r == rows - 1 ? 1 : 0), 8, C_SEL);
	else if (r > 0 && line_before)
		gfx_fill(line_x, y, LIST_X + 119 - line_x, 1, C_HAIR);
}

static void lists_draw(void)
{
	ListsUi *u = &s_ui;
	char b[24], f[14];

	if (u->list == 0xFF) {                   /* the lists */
		int rows = L_N < ROWS ? L_N : ROWS;
		UI_Title("Lists");
		gfx_rrect(LIST_X, LIST_Y, 122, rows * ROW_H, 10, C_CARD);
		for (int r = 0; r < rows; r++) {
			uint8_t i = (uint8_t)(u->top + r);
			int y = LIST_Y + r * ROW_H;
			bool sel = i == u->sel;
			row_bg(r, rows, sel, i - 1u != u->sel, LIST_X + 21);
			gfx_tile(LISTS[i].icon, LIST_X + 4, y + 2, 13, 9, LISTS[i].col);
			gfx_text_fit(&F_ROW, LIST_X + 21, y + 12, 70, LISTS[i].name, C_TEXT);
			wx_dec(b, LISTS[i].n, 0);
			gfx_text_r(&F_BODY, LIST_X + 108, y + 12, b, sel ? C_TEXT : C_DIM);
			gfx_icon(IC_CHEV, 8, LIST_X + 111, y + 5, sel ? C_DIM : C_DIM2);
		}
		scrollbar(rows * ROW_H, L_N, u->top);
		UI_Hint("MENU open   EXIT back");
		return;
	}
	{                                        /* a list's entries: the name, under it the frequency and how it is heard */
		const PList *p = &LISTS[u->list];
		int n = p->n, rows = n < PR_ROWS ? n : PR_ROWS;
		uint8_t fl;
		uint32_t fr;
		UI_Title(p->name);
		gfx_rrect(LIST_X, LIST_Y, 122, rows * PR_H, 10, C_CARD);
		for (int r = 0; r < rows; r++) {
			uint8_t i = (uint8_t)(u->top + r);
			int y = LIST_Y + r * PR_H, x;
			bool sel = i == u->sel;
			LISTS_Entry(u->list, i, b, &fr, &fl);
			if (sel)
				gfx_rrect(LIST_X + 1, y + (r == 0 ? 1 : 0), 120, PR_H - (r == 0 || r == rows - 1 ? 1 : 0), 9, C_SEL);
			else if (r > 0 && i - 1u != u->sel)
				gfx_fill(LIST_X + 7, y, 112, 1, C_HAIR);
			gfx_text(gfx_text_w(&F_ROW, b) <= 108 ? &F_ROW : &F_BODYB, LIST_X + 7, y + 12, b, C_TEXT);
			LISTS_Freq(f, fr);
			x = gfx_text(&F_SMALL, LIST_X + 7, y + 23, f, sel ? C_TEXT : C_DIM);
			gfx_text(&F_SMALL, x + 3, y + 23, "MHz", C_DIM2);
			gfx_text_r(&F_SMALLB, LIST_X + 115, y + 23, fl & LP_AM ? "AM" : fl & LP_N ? "NFM" : "FM",
			           fl & LP_RX ? C_ORANGE : C_GREEN);
		}
		if (n > PR_ROWS) {
			int h = rows * PR_H, bh = h * PR_ROWS / n, by = LIST_Y + (h - bh) * u->top / (n - PR_ROWS);
			gfx_rrect(LIST_X + 120, by + 2, 2, bh - 4, 1, C_DIM3);
		}
		UI_Hint(u->list == L_CB ? "MENU AM   # FM   RX only" : p->flags & LP_RX ? "MENU listen   RX only" : "MENU tune   EXIT back");
	}
}

static void tune(bool fm)
{
	ListsUi *u = &s_ui;
	char b[24];
	uint32_t f;
	uint8_t fl;

	if (!LISTS_Entry(u->list, u->sel, b, &f, &fl))
		return;
	if (fm)
		fl &= (uint8_t)~LP_AM;
	A3_TuneVfo(f, 0, fl & LP_N ? 1 : 0, (uint8_t)((fl & LP_RX ? A3T_RX : 0u) | (fl & LP_AM ? A3T_AM : 0u)));
}

static void lists_key(uint8_t k, bool lng, bool rpt)
{
	ListsUi *u = &s_ui;
	int n = u->list == 0xFF ? L_N : LISTS[u->list].n, d = A3_Digit(k);
	(void)rpt;
	if (d >= 0 && u->list != 0xFF) {         /* a channel number: 1 6 is channel 16 (marine), 9 is WX9 or CB 9 */
		uint32_t now = SYSTEM_Ms();
		char b[24];
		uint32_t f;
		uint8_t fl;
		u->typed = (uint16_t)(now - u->typed_ms < 1200u && u->typed < 10u ? u->typed * 10u + (uint16_t)d : (uint16_t)d);
		u->typed_ms = now;
		for (int i = 0; i < n; i++)
			if (LISTS_Entry(u->list, (uint8_t)i, b, &f, &fl) && LISTS_Number(b) == u->typed) {
				u->sel = (uint8_t)i;
				break;
			}
	} else if (d >= 1 && d <= L_N && u->list == 0xFF) {
		u->sel = (uint8_t)(d - 1);
		k = KEY_MENU;
	}
	switch (k) {
	case KEY_UP:   u->sel = (uint8_t)(u->sel ? u->sel - 1 : n - 1); break;
	case KEY_DOWN: u->sel = (uint8_t)(u->sel + 1 < n ? u->sel + 1 : 0); break;
	case KEY_MENU:
		if (u->list == 0xFF) {
			u->lsel = u->sel;
			u->ltop = u->top;
			u->list = u->sel;
			u->sel = u->top = 0;
			return;
		}
		tune(false);
		return;
	case KEY_HASH:
		if (u->list == L_CB && !lng)
			tune(true);
		return;
	case KEY_EXIT:
		if (u->list == 0xFF)
			UI_Back();
		else {
			u->list = 0xFF;
			u->sel = u->lsel;
			u->top = u->ltop;
		}
		return;
	default:
		break;
	}
	{
		int rows = u->list == 0xFF ? ROWS : PR_ROWS;
		if (u->sel < u->top)
			u->top = u->sel;
		if (u->sel >= u->top + rows)
			u->top = (uint8_t)(u->sel - rows + 1);
	}
}

const A3App A3_LISTS = { SCR_LISTS, 0, 0, 0, 0, lists_draw, lists_key, 0 };
