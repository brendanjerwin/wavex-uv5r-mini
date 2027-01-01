/* WaveX Mini / wavexradio.com: ZONES, the channel menu and the channel editor (zui.h). Our own code; the look is the
 * WaveX lists' (apps.c), the pages and keys follow the WaveX UV-32 9.2's channel menu and editor and the DM-32's ZONES.
 *
 * State: a few bytes here, the bigger things (the open zone's channels, the ticks being made, the zones' counts, what
 * Find found) in the shared scratch block (app/scratch.h) at ZUI_MEM, which only the screen shown uses; the writes
 * (zone.c, wxj.c) use the block below it. */
#include "wavex/zui.h"
#include "wavex/wx.h"
#include "wavex/chrec.h"
#include "wavex/mtap.h"
#include "wavex/wxj.h"
#include "wavex/zone.h"
#include "app/scratch.h"
#include "driver/extflash.h"
#include "driver/keyboard.h"
#include "driver/system.h"
#include "radio/tones.h"
#include "store/channels.h"

#define LX 3
#define LY 31
#define RH 17
#define NR 5
#define HITS 24u

typedef struct {
	uint8_t  zb[ZN_BITS_LEN];            /* the open zone's channels */
	uint8_t  pick[ZN_BITS_LEN];          /* the ticks being made */
	uint16_t live[ZN_MAX + 1];           /* the zones list's counts (0: all the radio's) */
	uint16_t hits[HITS];                 /* what Find found */
	char     name[ZN_NAME_LEN + 1];      /* a new zone's name, until it is saved */
} Zmem;
#define ZUI_MEM 0x2800u                  /* zone.c and wxj.c use 0x0000-0x247F while they write */
_Static_assert(ZUI_MEM >= 0x2480u && ZUI_MEM + sizeof(Zmem) <= SCRATCH_LEN, "the zones' state in the scratch block");
#define M ((Zmem *)(gScratch + ZUI_MEM))

enum { P_ZONES, P_ZONE, P_ZCH, P_PICK, P_MENU, P_EDIT, P_ZPICK, P_NAME, P_FIND };
enum { A_NONE, A_SAVE_EDIT, A_SAVE_PICK, A_DEL_CH, A_DEL_ZONE, A_OUT, A_ERASE_J, A_ERASE_Z };
enum { ED_EXIST, ED_COPY, ED_VFO };
enum { N_CH, N_ZONE, N_NEW };
enum { E_NAME, E_RX, E_TX, E_OFS, E_RXT, E_TXT, E_POW, E_WID, E_SCAN, E_BCL, E_ZONES, E_N };
enum { MN_EDIT, MN_SCAN, MN_COPY, MN_FIND, MN_ZONES, MN_DEL, MN_SHOW, MN_N };
enum { Z_USE, Z_SCAN, Z_CHANS, Z_RENAME, Z_DEL, Z_N };

typedef struct { uint8_t page; int16_t sel, top; } Lvl;
static Lvl      s_lv[6];
static uint8_t  s_d;                     /* s_lv[s_d] is shown */
static bool     s_menu_req;
static int16_t  s_menu_ch;
static uint8_t  s_zone;                  /* the zone its pages are about (1-based) */
static int16_t  s_ch;                    /* the channel the menu and the editor are about; -1: the VFO */
static uint8_t  s_ask, s_ed_mode, s_name_for, s_nhits, s_fn, s_tn;
static bool     s_edit, s_fresh, s_newzone, s_from_menu;
static void   (*s_retry)(void);
static ChFields s_was, s_now;
static uint8_t  s_raw[CR_SIZE];
static uint32_t s_zin, s_zin_was;        /* the editor's Zones row: bit z - 1, in zone z */
static char     s_typed[8], s_find[12];
static Mtap     s_mt;

/* ------------------------------------------------------------------------------------------- small helpers */
static int digit_of(uint8_t k)
{
	static const uint8_t K[10] = { KEY_0, KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9 };
	for (int i = 0; i < 10; i++)
		if (K[i] == k)
			return i;
	return -1;
}

static bool bit(const uint8_t *b, unsigned n) { return b[n >> 3] >> (n & 7u) & 1u; }
static void flip(uint8_t *b, unsigned n) { b[n >> 3] ^= (uint8_t)(1u << (n & 7u)); }
static unsigned ones(uint32_t v) { unsigned n = 0; for (; v; v &= v - 1u) n++; return n; }

static Lvl *lv(void) { return &s_lv[s_d]; }
static uint8_t page(void) { return s_lv[s_d].page; }

static void push(uint8_t p)
{
	if (s_d + 1u < sizeof s_lv / sizeof s_lv[0])
		s_d++;
	s_lv[s_d].page = p;
	s_lv[s_d].sel = s_lv[s_d].top = 0;
	s_edit = false;
	s_tn = 0;
}

static void pop(void)
{
	s_edit = false;
	s_tn = 0;
	if (!s_d)
		UI_Back();
	else
		s_d--;
}

/* 146.520, 462.5625, 446.00625: MHz with three decimals, more when there are */
static void mhz(char *b, uint32_t f)
{
	int n, dot;
	wx_freq(b, f);
	n = wx_strlen(b);
	for (dot = 0; b[dot] && b[dot] != '.'; dot++)
		;
	while (n > dot + 4 && b[n - 1] == '0')
		n--;
	b[n] = 0;
}

static void ch_label(char *b, int ch)               /* "CH 005" */
{
	wx_strcpy(b, "CH ", 8);
	wx_dec(b + 3, (uint32_t)ch + 1u, 3);
}

static void tone_text(char *b, uint16_t t)
{
	if (!t)
		wx_strcpy(b, "Off", 8);
	else
		TONE_Format(b, t);
}

static void title(const char *t)
{
	if (gfx_text_w(&F_TITLE, t) <= 122)
		UI_Title(t);
	else                                            /* a long zone name: whole, smaller */
		gfx_text_c(gfx_text_w(&F_ROW, t) <= 124 ? &F_ROW : &F_SMALLB, 64, 24, t, C_TEXT);
}

static void scrollbar(int n, int top, int rows)
{
	int h = rows * RH, bh, by;
	if (n <= rows)
		return;
	bh = h * rows / n;
	if (bh < 8)
		bh = 8;
	by = LY + (h - bh) * top / (n - rows);
	gfx_rrect(LX + 120, by + 2, 2, bh - 4, 1, C_DIM3);
}

/* a row of a list card (r of rows; prev: the row above is the selected one) */
enum { V_NONE, V_CHEV, V_SW, V_PILL };
static void row(int r, int rows, bool sel, bool prev, int icon, uint16_t icol, const char *label, uint16_t lc,
                const char *val, uint8_t kind, bool on)
{
	int y = LY + r * RH, x = icon >= 0 ? LX + 21 : LX + 7, right = LX + 117, room;
	const WxFont *vf = &F_BODY;

	if (sel)
		gfx_rrect(LX + 1, y + (r == 0 ? 1 : 0), 120, RH - (r == 0 || r == rows - 1 ? 1 : 0), 8, C_SEL);
	else if (r > 0 && !prev)
		gfx_fill(x, y, LX + 119 - x, 1, C_HAIR);
	if (icon >= 0)
		gfx_tile((uint8_t)icon, LX + 4, y + 2, 13, 9, icol);
	if (kind == V_SW) {
		UI_Switch(LX + 97, y + 2, on);
		right = LX + 93;
	} else if (kind == V_CHEV) {
		gfx_icon(IC_CHEV, 8, LX + 111, y + 5, sel ? C_DIM : C_DIM2);
		right = LX + 109;
	}
	if (val && val[0]) {
		int lw = gfx_text_w(&F_BODYB, label), avail = right - 1 - (x + lw + 4);
		if (gfx_text_w(vf, val) + (kind == V_PILL ? 10 : 0) > avail)
			vf = &F_SMALL;
		if (kind == V_PILL) {
			int vw = gfx_text_w(vf, val) + 10;
			gfx_rrect(LX + 119 - vw, y + 2, vw, 13, 6, C_BLUE);
			gfx_text_r(vf, LX + 114, y + 12, val, C_TEXT);
			right = LX + 117 - vw;
		} else if (gfx_text_w(vf, val) <= avail || avail < 20)
			right = gfx_text_r(vf, right - 1, y + 12, val, sel ? C_TEXT : C_DIM) - 4;
		else {                                      /* even small it doesn't fit: cut, the label keeps its room */
			gfx_text_fit(vf, right - avail, y + 12, avail - 1, val, sel ? C_TEXT : C_DIM);
			right -= avail;
		}
	}
	room = right - x;
	gfx_text_fit(gfx_text_w(&F_ROW, label) <= room ? &F_ROW : &F_BODYB, x, y + 12, room, label, lc);
}

static void card(int rows) { gfx_rrect(LX, LY, 122, rows * RH, 10, C_CARD); }

/* keeps sel in [0, n) and the window over it */
static void clamp(int n)
{
	Lvl *l = lv();
	if (l->sel >= n)
		l->sel = (int16_t)(n ? n - 1 : 0);
	if (l->sel < 0)
		l->sel = 0;
	if (l->sel < l->top)
		l->top = l->sel;
	if (l->sel >= l->top + NR)
		l->top = (int16_t)(l->sel - NR + 1);
}

static void move(int n, int dir)
{
	Lvl *l = lv();
	if (n <= 0)
		return;
	l->sel = (int16_t)((l->sel + dir + n) % n);
	clamp(n);
}

/* ------------------------------------------------------------------------------------------- channel lists
 * The zone's channels (P_ZCH: first a "+ Add channels" row, -1) or all of them (P_PICK); a row is its channel */
static bool listed(int n)
{
	if (page() == P_ZCH && n == -1)
		return true;
	if (n < 0 || n >= (int)ZN_SLOTS)
		return false;
	return (page() != P_ZCH || bit(M->zb, (unsigned)n)) && CHANNEL_Filled((uint16_t)n);
}

static int first_row(void) { return page() == P_ZCH ? -1 : CHANNEL_Next(-1, 1); }

static int lnext(int n, int dir)                    /* the next row, wrapping; n itself if it is the only one */
{
	int lo = page() == P_ZCH ? -1 : 0, span = (int)ZN_SLOTS - lo;
	for (int k = 1; k <= span; k++) {
		int m = ((n - lo + dir * k) % span + span) % span + lo;
		if (listed(m))
			return m;
	}
	return n;
}

static void lcount(int *count, int *before, int top)
{
	*count = *before = 0;
	for (int m = page() == P_ZCH ? -1 : 0; m < (int)ZN_SLOTS; m++)
		if (listed(m)) {
			if (m < top)
				(*before)++;
			(*count)++;
		}
}

static void chlist_draw(void)
{
	Lvl *l = lv();
	int count, before, n, rows;
	char f[16];

	if (!listed(l->sel))
		l->sel = (int16_t)lnext(l->sel, 1);
	if (!listed(l->top) || l->top > l->sel)
		l->top = l->sel;
	lcount(&count, &before, l->top);
	{                                               /* the window: the selection on it, NR rows */
		int k = l->top, r = 0;
		while (k != l->sel && r < NR) {
			k = lnext(k, 1);
			r++;
		}
		if (r >= NR)
			for (int i = 0; i < r - NR + 1; i++)
				l->top = (int16_t)lnext(l->top, 1);
	}
	lcount(&count, &before, l->top);
	if (!count || (page() == P_PICK && !listed(l->sel))) {
		gfx_rrect(LX, LY, 122, 50, 10, C_CARD);
		gfx_text_c(&F_ROW, 64, LY + 22, "No channels", C_TEXT);
		gfx_text_c(&F_SMALL, 64, LY + 37, "Program them first", C_DIM);
		return;
	}
	rows = count < NR ? count : NR;
	card(rows);
	n = l->top;
	for (int r = 0; r < rows; r++) {
		Channel_t c;
		bool sel = n == l->sel, prev = r > 0 && lnext(n, -1) == l->sel;
		int y = LY + r * RH;
		if (n < 0) {
			row(r, rows, sel, prev, -1, 0, "+ Add channels", C_BLUE, 0, V_NONE, false);
		} else if (CHANNEL_Load((uint16_t)n, &c)) {
			int x = LX + 7, fx, room;
			const char *nm = c.name;
			bool cur = gSide[gActive].mode == MODE_CH && gSide[gActive].ch == n;
			row(r, rows, sel, prev, -1, 0, "", C_TEXT, 0, V_NONE, false);
			if (page() == P_PICK) {                 /* the tick box */
				bool on = bit(M->pick, (unsigned)n);
				if (on) {
					gfx_rrect(LX + 5, y + 3, 11, 11, 3, C_BLUE);
					gfx_icon(IC_CHECK, 9, LX + 6, y + 4, C_TEXT);
				} else
					gfx_rframe(LX + 5, y + 3, 11, 11, 3, 1, C_DIM2);
				x = LX + 21;
			}
			mhz(f, c.rx);
			f[7] = 0;                               /* 146.520 */
			fx = gfx_text_r(&F_BODY, LX + 117, y + 12, f, sel ? C_TEXT : C_DIM);
			room = fx - 5 - x;
			if (!nm[0]) {
				ch_label(f, n);
				gfx_text(&F_ROW, x, y + 12, f, cur ? C_BLUE : C_DIM);
			} else
				gfx_text_fit(gfx_text_w(&F_ROW, nm) <= room ? &F_ROW : &F_BODYB, x, y + 12, room, nm,
				             cur ? C_BLUE : C_TEXT);
		}
		n = lnext(n, 1);
		if (n == l->top)
			break;
	}
	scrollbar(count, before, NR);
}

/* ------------------------------------------------------------------------------------------- the ask sheet */
static void ask(uint8_t a) { s_ask = a; }

static void ask_draw(void)
{
	static const char *const T[] = { "", "Save changes?", "Save the zone?", "Delete channel?", "Delete zone?",
	                                 "Take it out?", "Journal area", "Zone area" };
	const char *l1 = "", *l2 = "", *yes = "save", *no = "discard";
	char b[24];

	switch (s_ask) {
	case A_SAVE_EDIT:
		if (s_ed_mode != ED_EXIST)
			l1 = "A new channel";
		break;
	case A_SAVE_PICK:
		l1 = s_newzone ? "A new zone" : "Its channels changed";
		break;
	case A_DEL_CH:
		ch_label(b, s_ch);
		l1 = b;
		l2 = "and out of its zones";
		yes = "delete";
		no = "keep";
		break;
	case A_DEL_ZONE:
		l1 = "Its channels stay";
		yes = "delete";
		no = "keep";
		break;
	case A_OUT:
		l1 = "Of this zone only";
		yes = "out";
		no = "keep";
		break;
	default:                                        /* A_ERASE_J, A_ERASE_Z */
		l1 = "holds data WaveX";
		l2 = "doesn't know";
		yes = "erase";
		no = "keep";
		break;
	}
	gfx_blend(0, 12, 128, 116, C_BG, 10);
	gfx_rrect(6, 34, 116, 74, 12, C_CARD2);
	gfx_text_c(&F_ROW, 64, 50, T[s_ask], s_ask >= A_ERASE_J ? C_ORANGE : C_TEXT);
	gfx_text_c(&F_SMALL, 64, 63, l1, C_DIM);
	gfx_text_c(&F_SMALL, 64, 74, l2, C_DIM);
	wx_strcpy(b, "MENU ", sizeof b);
	wx_cat(b, yes);
	gfx_text_c(&F_SMALLB, 64, 89, b, s_ask >= A_DEL_CH ? C_RED : C_BLUE);
	wx_strcpy(b, "EXIT ", sizeof b);
	wx_cat(b, no);
	gfx_text_c(&F_SMALLB, 64, 101, b, C_DIM);
}

/* a write's answer: done, or why not (another firmware's data: the user is asked, then it is tried again) */
static bool written(int r, void (*again)(void))
{
	if (r == XJ_OK)
		return true;
	s_retry = again;
	if (r == XJ_FOREIGN)
		ask(A_ERASE_J);
	else if (r == ZN_ERR_FOREIGN)
		ask(A_ERASE_Z);
	else
		UI_Note(ZN_Why(r), C_RED);
	return false;
}

/* ------------------------------------------------------------------------------------------- the zones list */
static void live_counts(void)
{
	for (uint8_t z = 0; z <= ZN_Count(); z++)
		M->live[z] = ZN_Live(z);
}

static int zones_rows(void) { return 1 + ZN_Count() + (ZN_Count() < ZN_MAX ? 1 : 0); }

static void go_home(void)
{
	UI_Go(SCR_MAIN);
}

static void use_zone(uint8_t z, bool scan)
{
	if (!ZN_Use(gActive, z)) {
		UI_Note(z ? "No channels in it" : "No channels", C_ORANGE);
		return;
	}
	go_home();
	if (scan)
		SCAN_Start(gActive);
}

static void zones_draw(void)
{
	Lvl *l = lv();
	int n = zones_rows(), rows;
	char b[ZN_NAME_LEN + 1], v[8];

	title("Zones");
	clamp(n);
	rows = n < NR ? n : NR;
	card(rows);
	for (int r = 0; r < rows; r++) {
		int i = l->top + r;
		bool sel = i == l->sel, prev = r > 0 && i - 1 == l->sel;
		uint16_t col = i <= ZN_Count() && gZone[gActive] == i && gSide[gActive].mode == MODE_CH ? C_BLUE : C_TEXT;
		if (i > ZN_Count()) {
			row(r, rows, sel, prev, -1, 0, "+ New zone", C_BLUE, 0, V_NONE, false);
			continue;
		}
		wx_dec(v, M->live[i], 0);
		if (i)
			ZN_Name((uint8_t)i, b);
		row(r, rows, sel, prev, -1, 0, i ? b : "All channels", col, v, i ? V_CHEV : V_NONE, false);
	}
	scrollbar(n, l->top, NR);
	if (ZN_State() == ZS_FOREIGN)
		gfx_text_c(&F_SMALL, 64, LY + rows * RH + 11, "Zone area: other data", C_ORANGE);
	else if (ZN_State() == ZS_NOCHIP)
		gfx_text_c(&F_SMALL, 64, LY + rows * RH + 11, "No memory chip", C_RED);
	else if (!ZN_Count() && rows < 4) {
		gfx_text_c(&F_SMALL, 64, LY + rows * RH + 11, "A zone is a list of channels", C_DIM);
		gfx_text_c(&F_SMALL, 64, LY + rows * RH + 22, "for Up / Down and scan", C_DIM);
	}
	UI_Hint(l->sel > ZN_Count() ? "MENU make one   EXIT back" : l->sel ? "MENU use  # open  * scan" : "MENU use   * scan");
}

static void name_open(uint8_t purpose, const char *start);

static void zones_key(uint8_t k)
{
	Lvl *l = lv();
	int i = l->sel;

	switch (k) {
	case KEY_UP:
	case KEY_DOWN:
		move(zones_rows(), k == KEY_UP ? -1 : 1);
		break;
	case KEY_MENU:
		if (i > ZN_Count())
			name_open(N_NEW, "");
		else
			use_zone((uint8_t)i, false);
		break;
	case KEY_HASH:
		if (i >= 1 && i <= ZN_Count()) {
			s_zone = (uint8_t)i;
			push(P_ZONE);
		}
		break;
	case KEY_STAR:
		if (i <= ZN_Count())
			use_zone((uint8_t)i, true);
		break;
	case KEY_EXIT:
		pop();
		break;
	default:
		break;
	}
}

/* ------------------------------------------------------------------------------------------- one zone */
static void zone_page_draw(void)
{
	static const struct { int8_t icon; uint16_t col; const char *label; } R[Z_N] = {
		{ IC_PLAY, C_GREEN, "Use zone" }, { IC_SCAN, C_RED, "Scan zone" }, { IC_LIST, C_BLUE, "Channels" },
		{ IC_LIST, C_GRAY, "Rename" }, { IC_LIST, C_RED, "Delete zone" },
	};
	Lvl *l = lv();
	char b[ZN_NAME_LEN + 1], v[8];

	ZN_Name(s_zone, b);
	title(b);
	clamp(Z_N);
	card(Z_N);
	for (int r = 0; r < Z_N; r++) {
		v[0] = 0;
		if (r == Z_USE)
			wx_strcpy(v, gActive ? "Side B" : "Side A", sizeof v);
		else if (r == Z_CHANS)
			wx_dec(v, M->live[s_zone], 0);
		row(r, Z_N, r == l->sel, r > 0 && r - 1 == l->sel, R[r].icon, R[r].col, R[r].label,
		    r == Z_DEL ? C_RED : C_TEXT, v, r >= Z_CHANS ? V_CHEV : V_NONE, false);
	}
	UI_Hint("MENU choose   EXIT back");
}

static void zone_delete(void)
{
	ZnEdit e = { ZE_DELETE, s_zone, s_fresh, 0, 0, 0, 0, 0 };
	if (written(ZN_Edit(&e), zone_delete)) {
		UI_Note("Zone deleted", C_GREEN);
		live_counts();
		while (s_d && page() != P_ZONES)           /* back to the zones list */
			s_d--;
		lv()->page = P_ZONES;
		lv()->sel = lv()->top = 0;
	}
}

static void zone_page_key(uint8_t k)
{
	char b[ZN_NAME_LEN + 1];

	switch (k) {
	case KEY_UP:
	case KEY_DOWN:
		move(Z_N, k == KEY_UP ? -1 : 1);
		break;
	case KEY_MENU:
		switch (lv()->sel) {
		case Z_USE:   use_zone(s_zone, false); break;
		case Z_SCAN:  use_zone(s_zone, true); break;
		case Z_CHANS:
			ZN_Bits(s_zone, M->zb);
			push(P_ZCH);
			lv()->sel = lv()->top = -1;
			break;
		case Z_RENAME:
			ZN_Name(s_zone, b);
			name_open(N_ZONE, b);
			break;
		default:      ask(A_DEL_ZONE); break;
		}
		break;
	case KEY_EXIT:
		pop();
		break;
	default:
		break;
	}
}

/* ------------------------------------------------------------------------------------------- a zone's channels */
static void ed_open(uint8_t mode);

static void zch_draw(void)
{
	char b[ZN_NAME_LEN + 1];
	ZN_Name(s_zone, b);
	title(b);
	chlist_draw();
	UI_Hint(lv()->sel < 0 ? "MENU add   EXIT back" : "MENU use  # edit  * out");
}

static void ch_out(void)
{
	ZnEdit e = { ZE_CHANNEL, 0, s_fresh, 0, 0, (uint16_t)s_ch, 0, 1u << (s_zone - 1u) };
	if (written(ZN_Edit(&e), ch_out)) {
		UI_Note("Taken out", C_GREEN);
		ZN_Bits(s_zone, M->zb);
		live_counts();
	}
}

static void zch_key(uint8_t k)
{
	Lvl *l = lv();

	switch (k) {
	case KEY_UP:
	case KEY_DOWN:
		l->sel = (int16_t)lnext(l->sel, k == KEY_UP ? -1 : 1);
		break;
	case KEY_MENU:
		if (l->sel < 0) {
			for (unsigned i = 0; i < ZN_BITS_LEN; i++)
				M->pick[i] = M->zb[i];
			s_newzone = false;
			push(P_PICK);
			lv()->sel = lv()->top = (int16_t)first_row();
		} else if (listed(l->sel)) {                /* listen: the shown side in this zone, on this channel */
			gZone[gActive] = s_zone;
			gSide[gActive].mode = MODE_CH;
			gSide[gActive].ch = (uint16_t)l->sel;
			APP_SideChanged(gActive);
			go_home();
		}
		break;
	case KEY_HASH:
		if (l->sel >= 0) {
			s_ch = l->sel;
			s_from_menu = false;
			ed_open(ED_EXIST);
		}
		break;
	case KEY_STAR:
		if (l->sel >= 0) {
			s_ch = l->sel;
			ask(A_OUT);
		}
		break;
	case KEY_EXIT:
		pop();
		break;
	default:
		break;
	}
}

/* ------------------------------------------------------------------------------------------- ticking channels */
static void pick_draw(void)
{
	char b[ZN_NAME_LEN + 1];

	if (s_newzone)
		wx_strcpy(b, M->name, sizeof b);
	else
		ZN_Name(s_zone, b);
	title(b);
	chlist_draw();
	UI_Hint("MENU tick   EXIT done");
}

static bool pick_changed(void)
{
	for (unsigned i = 0; i < ZN_BITS_LEN; i++)
		if (M->pick[i] != (s_newzone ? 0 : M->zb[i]))
			return true;
	return s_newzone;
}

static void pick_save(void)
{
	ZnEdit e = { s_newzone ? ZE_NEW : ZE_MEMBERS, s_zone, s_fresh, M->name, M->pick, 0, 0, 0 };
	if (written(ZN_Edit(&e), pick_save)) {
		s_fresh = false;
		UI_Note(s_newzone ? "Zone made" : "Zone saved", C_GREEN);
		if (s_newzone)
			s_zone = ZN_Count();
		s_newzone = false;
		ZN_Bits(s_zone, M->zb);
		live_counts();
		pop();
	}
}

static void pick_key(uint8_t k)
{
	Lvl *l = lv();

	switch (k) {
	case KEY_UP:
	case KEY_DOWN:
		l->sel = (int16_t)lnext(l->sel, k == KEY_UP ? -1 : 1);
		break;
	case KEY_MENU:
		if (listed(l->sel))
			flip(M->pick, (unsigned)l->sel);
		break;
	case KEY_EXIT:
		if (pick_changed())
			ask(A_SAVE_PICK);
		else
			pop();
		break;
	default:
		break;
	}
}

/* ------------------------------------------------------------------------------------------- the channel menu */
static bool on_vfo(void) { return s_ch < 0; }
static bool ch_only(int i) { return i == MN_SCAN || i == MN_COPY || i == MN_DEL; }   /* the rows a VFO doesn't have */

/* (0.2.5) the channel in or out of the scan at one press (a tester: "it might be buried somewhere"): its own scan
 * mark, as the editor's Scan; every other byte stays */
static void ch_scan(void)
{
	uint8_t raw[CR_SIZE], rec[CR_SIZE];
	ChFields was, now;

	EXTFLASH_Read((uint32_t)s_ch * CR_SIZE, raw, CR_SIZE);
	if (!CR_Read(raw, &was)) {
		UI_Note("Empty channel", C_ORANGE);
		return;
	}
	now = was;
	now.scan = !was.scan;
	CR_Write(rec, raw, &was, &now, false);
	if (!written(XJ_PutRecord((uint16_t)s_ch, rec), ch_scan))
		return;
	for (uint8_t s = 0; s < 2; s++)
		if (gSide[s].mode == MODE_CH && gSide[s].ch == s_ch)
			APP_SideChanged(s);
	if (!now.scan && ZN_InScan(gActive, (uint16_t)s_ch))
		UI_Note("Its zone scans it", C_ORANGE);      /* the zone has a scan set of its own (Codeplug Studio, the CPS) */
	else
		UI_Note(now.scan ? "In the scan" : "Not scanned", C_TEAL);
}

static void menu_draw(void)
{
	static const struct { int8_t icon; uint16_t col; const char *label; } R[MN_N] = {
		{ IC_LIST, C_BLUE, "Edit channel" }, { IC_SCAN, C_RED, "In scan list" }, { IC_LIST, C_GREEN, "Copy as new" }, { IC_SEARCH, C_GRAY, "Find by name" },
		{ IC_PIN, C_INDIGO, "Zones" }, { IC_LIST, C_RED, "Delete channel" }, { IC_PIN, C_TEAL, "Show zone" },
	};
	Lvl *l = lv();
	char t[16];
	Channel_t c;
	bool scan = false;

	if (!on_vfo() && CHANNEL_Load((uint16_t)s_ch, &c))
		scan = c.scan;
	if (on_vfo())
		wx_strcpy(t, gActive ? "VFO B" : "VFO A", sizeof t);
	else if (CHANNEL_Load((uint16_t)s_ch, &c) && c.name[0])
		wx_strcpy(t, c.name, sizeof t);
	else
		ch_label(t, s_ch);
	title(t);
	clamp(MN_N);
	card(NR);
	for (int r = 0; r < NR; r++) {
		int i = l->top + r;
		bool dim = on_vfo() && ch_only(i), sw = i == MN_SHOW || (i == MN_SCAN && !dim);
		const char *label = i == MN_EDIT && on_vfo() ? "Save as channel" : R[i].label;
		row(r, NR, i == l->sel, r > 0 && i - 1 == l->sel, R[i].icon, dim ? C_DIM3 : R[i].col, label,
		    dim ? C_DIM3 : i == MN_DEL ? C_RED : C_TEXT, 0, sw ? V_SW : i == MN_DEL ? V_NONE : V_CHEV,
		    i == MN_SCAN ? scan : ZN_Show());
	}
	scrollbar(MN_N, l->top, NR);
	UI_Hint(l->sel == MN_SHOW || l->sel == MN_SCAN ? "MENU on / off   EXIT back" : "MENU choose   EXIT back");
}

static void find_open(void);

static void menu_key(uint8_t k)
{
	Lvl *l = lv();

	switch (k) {
	case KEY_UP:
	case KEY_DOWN:
		do
			move(MN_N, k == KEY_UP ? -1 : 1);
		while (on_vfo() && ch_only(l->sel));
		break;
	case KEY_MENU:
		s_from_menu = true;
		switch (l->sel) {
		case MN_EDIT:  ed_open(on_vfo() ? ED_VFO : ED_EXIST); break;
		case MN_SCAN:  ch_scan(); break;
		case MN_COPY:  ed_open(ED_COPY); break;
		case MN_FIND:  find_open(); break;
		case MN_ZONES:
			live_counts();
			push(P_ZONES);
			break;
		case MN_DEL:   ask(A_DEL_CH); break;
		default:       ZN_SetShow(!ZN_Show()); break;
		}
		break;
	case KEY_EXIT:
		pop();
		break;
	default:
		break;
	}
}

static void ch_delete(void)
{
	static const uint8_t EMPTY[CR_SIZE] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
		0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
		0xFF, 0xFF, 0xFF };
	uint32_t in = 0;

	if (!written(XJ_PutRecord((uint16_t)s_ch, EMPTY), ch_delete))   /* emptied as stock and CHIRP leave a slot */
		return;
	for (uint8_t z = 1; z <= ZN_Count(); z++)
		if (ZN_Has(z, (uint16_t)s_ch))
			in |= 1u << (z - 1u);
	if (in) {                                       /* out of its zones, so a channel made there later isn't in them */
		ZnEdit e = { ZE_CHANNEL, 0, false, 0, 0, (uint16_t)s_ch, 0, in };
		int r = ZN_Edit(&e);
		if (r)
			UI_Note(ZN_Why(r), C_ORANGE);
	}
	for (uint8_t s = 0; s < 2; s++)                 /* a side on it: on to its zone's next channel, or its VFO */
		if (gSide[s].mode == MODE_CH && gSide[s].ch == s_ch) {
			int n = ZN_Next(s, s_ch, 1);
			if (n >= 0 && n != s_ch)
				gSide[s].ch = (uint16_t)n;
			else
				gSide[s].mode = MODE_VFO;
			APP_SideChanged(s);
		}
	UI_Note("Channel deleted", C_GREEN);
	if (page() == P_MENU)
		UI_Back();
	else {
		ZN_Bits(s_zone, M->zb);
		live_counts();
	}
}

/* ------------------------------------------------------------------------------------------- the editor */
static bool ed_changed(void)
{
	return s_ed_mode != ED_EXIST || !CR_Same(&s_was, &s_now) || s_zin != s_zin_was;
}

static uint32_t zones_of(int ch)
{
	uint32_t in = 0;
	for (uint8_t z = 1; z <= ZN_Count(); z++)
		if (ZN_Has(z, (uint16_t)ch))
			in |= 1u << (z - 1u);
	return in;
}

static void ed_open(uint8_t mode)
{
	const WxSide *d = &gSide[gActive];

	APP_ToneFlush();                                /* (0.1.7) a tone just set on the CTCSS / DCS page is in the record */
	s_ed_mode = mode;
	if (mode == ED_VFO) {                           /* the VFO as a new channel */
		int8_t dir = d->shift > 0 ? 1 : d->shift < 0 ? -1 : 0;
		for (unsigned i = 0; i < CR_SIZE; i++)
			s_raw[i] = 0;
		s_now.rx = d->freq;
		s_now.tx = CR_TxFrom(d->freq, dir, d->offset);
		s_now.rx_tone = d->rx_tone;
		s_now.tx_tone = d->tx_tone;
		if (d->freq >= 10800000u && d->freq < 13600000u)
			s_now.rx_tone = s_now.tx_tone = 0;      /* (0.2.4) the airband has none */
		s_now.low = d->power != 0;
		s_now.narrow = d->narrow;
		s_now.scan = true;
		s_now.bcl = false;
		s_now.name[0] = 0;
		s_was = s_now;
	} else {
		EXTFLASH_Read((uint32_t)s_ch * CR_SIZE, s_raw, CR_SIZE);
		if (!CR_Read(s_raw, &s_was)) {
			UI_Note("Empty channel", C_ORANGE);
			return;
		}
		s_now = s_was;
	}
	s_zin_was = mode == ED_EXIST ? zones_of(s_ch) : 0;
	s_zin = mode == ED_EXIST ? s_zin_was
	      : gZone[gActive] && gZone[gActive] <= ZN_Count() ? 1u << (gZone[gActive] - 1u) : 0;   /* a new one: the zone shown */
	push(P_EDIT);
}

static int first_empty(void)
{
	for (uint16_t n = 0; n < CHANNEL_COUNT; n++)
		if (!CHANNEL_Filled(n))
			return n;
	return -1;
}

static void ed_save(void)
{
	uint8_t rec[CR_SIZE];
	const char *why = CR_Problem(&s_now);
	int slot = s_ed_mode == ED_EXIST ? s_ch : first_empty();
	uint32_t mask = s_zin ^ s_zin_was;
	char b[20];

	if (why) {
		UI_Note(why, C_ORANGE);
		return;
	}
	if (slot < 0) {
		UI_Note("No free channel", C_ORANGE);
		return;
	}
	if (s_ed_mode == ED_VFO)
		CR_New(rec, &s_now);
	else
		CR_Write(rec, s_raw, &s_was, &s_now, false);   /* a copy keeps every byte of its original not edited */
	if (s_ed_mode != ED_EXIST)                     /* a new one: out of any zone its slot was left in, into those ticked */
		mask = ZN_Count() ? (ZN_Count() >= 32u ? 0xFFFFFFFFu : (1u << ZN_Count()) - 1u) : 0;
	if (!written(XJ_PutRecord((uint16_t)slot, rec), ed_save))
		return;
	if (mask && ZN_State() == ZS_TABLE) {
		ZnEdit e = { ZE_CHANNEL, 0, false, 0, 0, (uint16_t)slot, s_zin, mask };
		int r = ZN_Edit(&e);
		if (r)
			UI_Note(ZN_Why(r), C_ORANGE);
	}
	for (uint8_t s = 0; s < 2; s++)
		if (gSide[s].mode == MODE_CH && gSide[s].ch == slot)
			APP_SideChanged(s);                     /* a side on it: as saved, now */
	if (s_ed_mode != ED_EXIST) {                   /* a new channel: the shown side goes to it */
		gSide[gActive].mode = MODE_CH;
		gSide[gActive].ch = (uint16_t)slot;
		APP_SideChanged(gActive);
		wx_strcpy(b, "Saved as ", sizeof b);
		ch_label(b + 9, slot);
		UI_Note(b, C_GREEN);
	} else
		UI_Note("Saved", C_GREEN);
	if (s_from_menu)
		go_home();
	else {
		pop();
		if (page() == P_ZCH) {
			ZN_Bits(s_zone, M->zb);
			live_counts();
		}
	}
}

static void ed_value(int i, char *b)
{
	const ChFields *f = &s_now;
	uint32_t off;
	int8_t dir;

	b[0] = 0;
	switch (i) {
	case E_NAME:
		wx_strcpy(b, f->name[0] ? f->name : "None", 16);
		break;
	case E_RX:
		mhz(b, f->rx);
		break;
	case E_TX:
		if (f->tx)
			mhz(b, f->tx);
		else
			wx_strcpy(b, "RX only", 16);
		break;
	case E_OFS:
		dir = CR_OffsetDir(f, &off);
		if (dir == 2 || dir == 0)
			wx_strcpy(b, dir ? "RX only" : "Simplex", 16);
		else {
			b[0] = dir > 0 ? '+' : '-';
			mhz(b + 1, off);
		}
		break;
	case E_RXT: tone_text(b, f->rx_tone); break;
	case E_TXT: tone_text(b, f->tx_tone); break;
	case E_POW: wx_strcpy(b, f->low ? "Low" : "High", 16); break;
	case E_WID: wx_strcpy(b, f->narrow ? "Narrow" : "Wide", 16); break;
	case E_ZONES:
		if (!s_zin)
			wx_strcpy(b, "None", 16);
		else if (ones(s_zin) == 1) {
			uint8_t z = 1;
			while (!(s_zin >> (z - 1u) & 1u))
				z++;
			ZN_Name(z, b);
		} else {
			wx_dec(b, ones(s_zin), 0);
			wx_cat(b, " zones");
		}
		break;
	default:
		break;
	}
}

static void typed_text(int i, char *b)             /* the digits being typed, as the row will take them */
{
	int n = 0;
	for (int k = 0; k < s_tn; k++) {
		if ((i == E_RX || i == E_TX) && k == 3)
			b[n++] = '.';
		b[n++] = s_typed[k];
	}
	b[n] = 0;
	if (i == E_OFS)
		wx_cat(b, " kHz");
}

static void ed_draw(void)
{
	static const struct { int8_t icon; uint16_t col; const char *label; } R[E_N] = {
		{ IC_LIST, C_BLUE, "Name" }, { IC_ANTENNA, C_GREEN, "Receive" }, { IC_ANTENNA, C_RED, "Transmit" },
		{ IC_LR, C_ORANGE, "Offset" }, { IC_NOTE, C_PINK, "RX tone" }, { IC_NOTE, C_PURPLE, "TX tone" },
		{ IC_BOLT, C_ORANGE, "Power" }, { IC_WIDTH, C_TEAL, "Width" }, { IC_SCAN, C_RED, "Scan" },
		{ IC_BUSY, C_ORANGE, "Busy lock" }, { IC_PIN, C_INDIGO, "Zones" },
	};
	Lvl *l = lv();
	char t[20], v[20];
	const char *h;

	if (s_ed_mode != ED_EXIST)
		wx_strcpy(t, "New channel", sizeof t);
	else {
		wx_strcpy(t, "Edit ", sizeof t);
		wx_dec(t + 5, (uint32_t)s_ch + 1u, 3);
	}
	title(t);
	clamp(E_N);
	card(NR);
	for (int r = 0; r < NR; r++) {
		int i = l->top + r;
		bool sel = i == l->sel, pill = sel && s_edit;
		if (pill && s_tn)
			typed_text(i, v);
		else
			ed_value(i, v);
		row(r, NR, sel, r > 0 && i - 1 == l->sel, R[i].icon, R[i].col, R[i].label, C_TEXT,
		    i == E_SCAN || i == E_BCL ? 0 : v, pill ? V_PILL : i == E_SCAN || i == E_BCL ? V_SW
		    : i == E_NAME || i == E_ZONES ? V_CHEV : V_NONE, i == E_SCAN ? s_now.scan : s_now.bcl);
	}
	scrollbar(E_N, l->top, NR);
	if (s_edit)
		h = s_tn ? "# done   EXIT delete"
		  : l->sel == E_OFS ? WX_UP WX_DOWN " +/-  0-9 kHz  * sign"
		  : l->sel >= E_RXT ? WX_UP WX_DOWN " step  0-9  * N/I  #"
		  : WX_UP WX_DOWN " step  0-9 type  # done";
	else
		h = l->sel == E_NAME ? "MENU type   EXIT leave"
		  : l->sel <= E_TXT ? "MENU or 0-9   EXIT leave"
		  : l->sel == E_ZONES ? "MENU choose   EXIT leave" : "MENU change   EXIT leave";
	UI_Hint(h);
}

/* a value typed or stepped into a row; false (and a note) if the row can't take it */
static bool ed_put(int i, uint32_t v)
{
	ChFields *f = &s_now;
	uint32_t off;
	int8_t dir = CR_OffsetDir(f, &off);

	switch (i) {
	case E_RX:
		if (!CR_RxOk(v))
			break;
		if (dir != 2) {                             /* the offset goes with it */
			uint32_t tx = CR_TxFrom(v, dir, off);
			if (!tx)
				break;
			f->tx = tx;
		}
		f->rx = v;
		return true;
	case E_TX:
		if (!CR_TxOk(v))
			break;
		f->tx = v;
		return true;
	case E_OFS:                                     /* v: how far, the sign as it was (+ from simplex) */
		if (!v) {
			f->tx = f->rx;
			return true;
		}
		v = CR_TxFrom(f->rx, dir == -1 ? -1 : 1, v);
		if (!v)
			break;
		f->tx = v;
		return true;
	case E_RXT:
	case E_TXT:
		if (v == 0xFFFFu) {
			UI_Note("No such tone", C_ORANGE);
			return false;
		}
		if (i == E_RXT)
			f->rx_tone = (uint16_t)v;
		else
			f->tx_tone = (uint16_t)v;
		return true;
	default:
		return false;
	}
	UI_Note("Out of range", C_ORANGE);
	return false;
}

static void ed_commit(void)                        /* the digits typed */
{
	int i = lv()->sel;
	if (!s_tn)
		return;
	if (i == E_RX || i == E_TX)
		ed_put(i, CR_TypedFreq(s_typed, s_tn));
	else if (i == E_OFS)
		ed_put(i, CR_TypedOffset(s_typed, s_tn));
	else
		ed_put(i, CR_TypedTone(s_typed, s_tn));
	s_tn = 0;
}

static void ed_step(int i, int dir)
{
	ChFields *f = &s_now;
	uint32_t off, st = APP_Step(gActive);
	int8_t od;

	switch (i) {
	case E_RX:
		ed_put(i, dir > 0 ? f->rx + st : f->rx > st ? f->rx - st : 0);
		break;
	case E_TX:
		ed_put(i, dir > 0 ? (f->tx ? f->tx : f->rx) + st : (f->tx ? f->tx : f->rx) - st);
		break;
	case E_OFS: {                                   /* Simplex, +, -, RX only, round; + and - the band's usual */
		static const int8_t ORDER[4] = { 0, 1, -1, 2 };
		int k = 0;
		od = CR_OffsetDir(f, &off);
		while (ORDER[k] != od)
			k++;
		od = ORDER[(k + (dir > 0 ? 1 : 3)) % 4];
		if (!off)
			off = CR_StdOffset(f->rx);
		f->tx = od == 2 ? 0 : CR_TxFrom(f->rx, od, off);
		if (od != 2 && !f->tx)
			f->tx = f->rx;
		break;
	}
	case E_RXT:
		f->rx_tone = TONE_Step(f->rx_tone, dir);
		break;
	case E_TXT:
		f->tx_tone = TONE_Step(f->tx_tone, dir);
		break;
	default:
		break;
	}
}

static void zpick_open(void);

static void ed_key(uint8_t k, bool lng)
{
	Lvl *l = lv();
	int i = l->sel, d = digit_of(k);
	bool typable = i >= E_RX && i <= E_TXT;
	uint8_t max = i == E_OFS ? 6 : i >= E_RXT ? 4 : 7;

	(void)lng;
	if (typable && d >= 0) {                        /* digits type into the row (and open it) */
		s_edit = true;
		if (s_tn < max)
			s_typed[s_tn++] = (char)('0' + d);
		if ((i == E_RX || i == E_TX) && s_tn == 7) {   /* the seventh digit ends it, as on home */
			ed_commit();
			s_edit = false;
		}
		return;
	}
	if (s_edit) {
		switch (k) {
		case KEY_UP:
		case KEY_DOWN:
			if (!s_tn)
				ed_step(i, k == KEY_UP ? 1 : -1);
			break;
		case KEY_STAR:
			if (i == E_OFS && s_now.tx && s_now.tx != s_now.rx) {   /* the other direction, the same offset */
				uint32_t off;
				int8_t dir = CR_OffsetDir(&s_now, &off);
				uint32_t tx = CR_TxFrom(s_now.rx, (int8_t)-dir, off);
				if (tx)
					s_now.tx = tx;
				else
					UI_Note("Out of range", C_ORANGE);
			} else if (i == E_RXT)
				s_now.rx_tone = CR_ToneFlip(s_now.rx_tone);
			else if (i == E_TXT)
				s_now.tx_tone = CR_ToneFlip(s_now.tx_tone);
			break;
		case KEY_HASH:
		case KEY_MENU:
			ed_commit();
			s_edit = false;
			break;
		case KEY_EXIT:
			if (s_tn)
				s_tn--;
			else
				s_edit = false;
			break;
		default:
			break;
		}
		return;
	}
	switch (k) {
	case KEY_UP:
	case KEY_DOWN:
		move(E_N, k == KEY_UP ? -1 : 1);
		break;
	case KEY_MENU:
		switch (i) {
		case E_NAME:  name_open(N_CH, s_now.name); break;
		case E_POW:   s_now.low = !s_now.low; break;
		case E_WID:   s_now.narrow = !s_now.narrow; break;
		case E_SCAN:  s_now.scan = !s_now.scan; break;
		case E_BCL:   s_now.bcl = !s_now.bcl; break;
		case E_ZONES: zpick_open(); break;
		default:      s_edit = true; s_tn = 0; break;
		}
		break;
	case KEY_EXIT:
		if (ed_changed())
			ask(A_SAVE_EDIT);
		else
			pop();
		break;
	default:
		break;
	}
}

/* ------------------------------------------------------------------------------------------- the editor's zones */
static void zpick_open(void)
{
	if (ZN_State() == ZS_FOREIGN) {
		UI_Note("Zone area in use", C_ORANGE);
		return;
	}
	push(P_ZPICK);
}

static void zpick_draw(void)
{
	Lvl *l = lv();
	int n = ZN_Count(), rows = n < NR ? n : NR;
	char b[ZN_NAME_LEN + 1];

	title("Its zones");
	if (!n) {
		gfx_rrect(LX, LY, 122, 50, 10, C_CARD);
		gfx_text_c(&F_ROW, 64, LY + 22, "No zones yet", C_TEXT);
		gfx_text_c(&F_SMALL, 64, LY + 37, "Make one in Zones", C_DIM);
		UI_Hint("EXIT back");
		return;
	}
	clamp(n);
	card(rows);
	for (int r = 0; r < rows; r++) {
		int i = l->top + r, y = LY + r * RH;
		bool on = s_zin >> i & 1u;
		ZN_Name((uint8_t)(i + 1), b);
		row(r, rows, i == l->sel, r > 0 && i - 1 == l->sel, -1, 0, "", C_TEXT, 0, V_NONE, false);
		if (on) {
			gfx_rrect(LX + 5, y + 3, 11, 11, 3, C_BLUE);
			gfx_icon(IC_CHECK, 9, LX + 6, y + 4, C_TEXT);
		} else
			gfx_rframe(LX + 5, y + 3, 11, 11, 3, 1, C_DIM2);
		gfx_text_fit(gfx_text_w(&F_ROW, b) <= 92 ? &F_ROW : &F_BODYB, LX + 21, y + 12, 92, b, C_TEXT);
	}
	scrollbar(n, l->top, NR);
	UI_Hint("MENU tick   EXIT done");
}

static void zpick_key(uint8_t k)
{
	switch (k) {
	case KEY_UP:
	case KEY_DOWN:
		move(ZN_Count(), k == KEY_UP ? -1 : 1);
		break;
	case KEY_MENU:
		if (ZN_Count())
			s_zin ^= 1u << lv()->sel;
		break;
	case KEY_EXIT:
		pop();
		break;
	default:
		break;
	}
}

/* ------------------------------------------------------------------------------------------- typing a name */
static void name_open(uint8_t purpose, const char *start)
{
	s_name_for = purpose;
	MTAP_Init(&s_mt);
	MTAP_Set(&s_mt, start);
	push(P_NAME);
}

static void zone_rename(void)
{
	ZnEdit e = { ZE_RENAME, s_zone, s_fresh, M->name, 0, 0, 0, 0 };
	if (written(ZN_Edit(&e), zone_rename)) {
		UI_Note("Renamed", C_GREEN);
		pop();
	}
}

static void name_draw(void)
{
	static const char *const T[] = { "Name", "Zone name", "New zone" };
	char b[12];
	int end;

	title(T[s_name_for]);
	gfx_rrect(LX, 38, 122, 24, 10, C_CARD);
	end = gfx_text_fit(&F_ROW, LX + 7, 54, 104, s_mt.n ? s_mt.s : "", C_TEXT);
	if (MTAP_Choosing(&s_mt)) {
		char one[2] = { s_mt.s[s_mt.n - 1], 0 };
		int a = gfx_text_w(&F_ROW, one);
		gfx_fill(end - a, 57, a, 2, C_BLUE);
	} else
		gfx_fill(end + 1, 44, 1, 13, C_BLUE);
	wx_dec(b, s_mt.n, 0);
	wx_cat(b, "/12");
	gfx_text_r(&F_TINY, LX + 118, 59, b, C_DIM2);
	gfx_text(&F_SMALL, LX + 4, 77, s_name_for == N_CH ? "The channel's name" : "1 to 12 letters", C_DIM);
	gfx_text(&F_SMALL, LX + 4, 100, "2-9 letters  1 . / ?  0 space", C_DIM2);
	gfx_text(&F_SMALL, LX + 4, 111, s_mt.mode == MTAP_123 ? "* delete  # letters" : "* delete  # digits", C_DIM2);
	UI_Hint("MENU done   EXIT cancel");
}

static void name_key(uint8_t k, bool lng)
{
	int d = digit_of(k);
	char b[ZN_NAME_LEN + 1];
	int n;

	if (d >= 0) {
		MTAP_Key(&s_mt, (uint8_t)d, SYSTEM_Ms());
		if (s_mt.n > ZN_NAME_LEN)
			MTAP_Del(&s_mt);
		return;
	}
	switch (k) {
	case KEY_STAR:
		if (lng)
			MTAP_Clear(&s_mt);
		else
			MTAP_Del(&s_mt);
		break;
	case KEY_HASH:
		if (!lng)
			MTAP_Mode(&s_mt, s_mt.mode == MTAP_ABC ? MTAP_123 : MTAP_ABC);
		break;
	case KEY_MENU:
		MTAP_Commit(&s_mt);
		wx_strcpy(b, s_mt.s, sizeof b);
		for (n = wx_strlen(b); n && b[n - 1] == ' '; n--)
			b[n - 1] = 0;                           /* no spaces at the end */
		if (s_name_for == N_CH) {
			wx_strcpy(s_now.name, b, sizeof s_now.name);
			pop();
			break;
		}
		if (!b[0]) {
			UI_Note("Give it a name", C_ORANGE);
			break;
		}
		wx_strcpy(M->name, b, sizeof M->name);
		if (s_name_for == N_ZONE)
			zone_rename();
		else {                                      /* a new zone: its channels next, saved together */
			for (unsigned i = 0; i < ZN_BITS_LEN; i++)
				M->pick[i] = 0;
			s_newzone = true;
			lv()->page = P_PICK;
			lv()->sel = lv()->top = (int16_t)CHANNEL_Next(-1, 1);
		}
		break;
	case KEY_EXIT:
		pop();
		break;
	default:
		break;
	}
}

/* ------------------------------------------------------------------------------------------- find by name
 * Letters as on a phone's keypad, one press each (4 6 7 finds GMRS): every channel whose name holds the keys typed */
static uint8_t key_of(char c)
{
	static const char K[] = "22233344455566677778889999";
	if (c >= 'a' && c <= 'z')
		c = (char)(c - 32);
	if (c >= '0' && c <= '9')
		return (uint8_t)(c - '0');
	if (c >= 'A' && c <= 'Z')
		return (uint8_t)(K[c - 'A'] - '0');
	return c == ' ' ? 0 : 1;
}

static void find_run(void)
{
	Channel_t c;

	s_nhits = 0;
	if (!s_fn)
		return;
	for (uint16_t n = 0; n < CHANNEL_COUNT && s_nhits < HITS; n++) {
		int len;
		if (!CHANNEL_Load(n, &c) || !c.name[0])
			continue;
		len = wx_strlen(c.name);
		for (int at = 0; at + s_fn <= len; at++) {
			int k = 0;
			while (k < s_fn && key_of(c.name[at + k]) == (uint8_t)(s_find[k] - '0'))
				k++;
			if (k == s_fn) {
				M->hits[s_nhits++] = n;
				break;
			}
		}
	}
}

static void find_open(void)
{
	s_fn = 0;
	s_nhits = 0;
	push(P_FIND);
}

static void find_draw(void)
{
	Lvl *l = lv();
	char b[16];
	int rows = s_nhits < 3 ? s_nhits : 3, y0 = 58;

	title("Find");
	gfx_rrect(LX, 33, 122, 21, 9, C_CARD);
	if (s_fn) {
		s_find[s_fn] = 0;
		gfx_text(&F_ROW, LX + 7, 48, s_find, C_TEXT);
	} else
		gfx_text(&F_BODY, LX + 7, 48, "Type: 2 = A B C ...", C_DIM2);
	if (l->sel >= s_nhits)
		l->sel = (int16_t)(s_nhits ? s_nhits - 1 : 0);
	if (l->sel < l->top)
		l->top = l->sel;
	if (l->sel >= l->top + 3)
		l->top = (int16_t)(l->sel - 2);
	if (s_fn && !s_nhits)
		gfx_text_c(&F_BODY, 64, y0 + 14, "No channel found", C_DIM);
	if (rows)
		gfx_rrect(LX, y0, 122, rows * RH, 10, C_CARD);
	for (int r = 0; r < rows; r++) {
		int i = l->top + r, y = y0 + r * RH;
		Channel_t c;
		if (i >= s_nhits || !CHANNEL_Load(M->hits[i], &c))
			break;
		if (i == l->sel)
			gfx_rrect(LX + 1, y + (r == 0 ? 1 : 0), 120, RH - (r == 0 || r == rows - 1 ? 1 : 0), 8, C_SEL);
		mhz(b, c.rx);
		b[7] = 0;
		{
			int fx = gfx_text_r(&F_BODY, LX + 117, y + 12, b, i == l->sel ? C_TEXT : C_DIM);
			gfx_text_fit(gfx_text_w(&F_ROW, c.name) <= fx - 5 - (LX + 7) ? &F_ROW : &F_BODYB, LX + 7, y + 12,
			             fx - 5 - (LX + 7), c.name, C_TEXT);
		}
	}
	if (s_nhits > 3) {
		wx_dec(b, s_nhits, 0);
		wx_cat(b, s_nhits >= HITS ? "+ found" : " found");
		gfx_text_c(&F_SMALL, 64, y0 + 3 * RH + 10, b, C_DIM2);
	}
	UI_Hint(s_nhits ? "MENU go  EXIT delete" : "EXIT delete / back");
}

static void find_key(uint8_t k)
{
	Lvl *l = lv();
	int d = digit_of(k);

	if (d >= 0) {
		if (s_fn < sizeof s_find - 1u) {
			s_find[s_fn++] = (char)('0' + d);
			find_run();
		}
		return;
	}
	switch (k) {
	case KEY_UP:
	case KEY_DOWN:
		if (s_nhits)
			l->sel = (int16_t)((l->sel + (k == KEY_UP ? s_nhits - 1 : 1)) % s_nhits);
		break;
	case KEY_MENU:
		if (s_nhits) {                              /* the shown side to it; out of its zone if it isn't in it */
			uint16_t n = M->hits[l->sel];
			if (gZone[gActive] && !ZN_Has(gZone[gActive], n))
				gZone[gActive] = 0;
			gSide[gActive].mode = MODE_CH;
			gSide[gActive].ch = n;
			APP_SideChanged(gActive);
			go_home();
		}
		break;
	case KEY_EXIT:
		if (s_fn) {
			s_fn--;
			find_run();
		} else
			pop();
		break;
	default:
		break;
	}
}

/* ------------------------------------------------------------------------------------------- the screen */
void ZUI_Menu(int ch)
{
	s_menu_req = true;
	s_menu_ch = (int16_t)ch;
	UI_Open(SCR_ZONES);
}

void ZUI_Open(void)
{
	s_d = 0;
	s_ask = A_NONE;
	s_edit = s_fresh = s_newzone = false;
	s_tn = 0;
	s_lv[0].sel = s_lv[0].top = 0;
	ZN_Check();
	live_counts();
	if (s_menu_req) {
		const WxSide *d = &gSide[gActive];
		s_menu_req = false;
		s_ch = s_menu_ch >= 0 ? s_menu_ch : d->mode == MODE_CH && d->ch_ok ? (int16_t)d->ch : -1;
		if (s_ch >= 0 && !CHANNEL_Filled((uint16_t)s_ch))
			s_ch = -1;
		s_lv[0].page = P_MENU;
	} else {
		s_lv[0].page = P_ZONES;
		s_lv[0].sel = gSide[gActive].mode == MODE_CH ? gZone[gActive] : 0;   /* the side's zone chosen */
	}
}

void ZUI_Close(void)
{
	MTAP_Commit(&s_mt);
	s_ask = A_NONE;
}

void ZUI_Draw(void)
{
	switch (page()) {
	case P_ZONES: zones_draw(); break;
	case P_ZONE:  zone_page_draw(); break;
	case P_ZCH:   zch_draw(); break;
	case P_PICK:  pick_draw(); break;
	case P_MENU:  menu_draw(); break;
	case P_EDIT:  ed_draw(); break;
	case P_ZPICK: zpick_draw(); break;
	case P_NAME:  name_draw(); break;
	default:      find_draw(); break;
	}
	if (s_ask)
		ask_draw();
}

static void ask_key(uint8_t k)
{
	uint8_t a = s_ask;

	if (k != KEY_MENU && k != KEY_EXIT)
		return;
	s_ask = A_NONE;
	if (k == KEY_EXIT) {
		if (a == A_SAVE_EDIT)
			pop();                                  /* discard */
		else if (a == A_SAVE_PICK) {
			s_newzone = false;
			pop();
		}
		return;                                     /* keep: nothing written */
	}
	switch (a) {
	case A_SAVE_EDIT: ed_save(); break;
	case A_SAVE_PICK: pick_save(); break;
	case A_DEL_CH:    ch_delete(); break;
	case A_DEL_ZONE:  zone_delete(); break;
	case A_OUT:       ch_out(); break;
	case A_ERASE_J:                                 /* the user said erase: the journal's sectors, then again */
		if (written(XJ_Take(), 0) && s_retry)
			s_retry();
		break;
	case A_ERASE_Z:
		s_fresh = true;
		if (s_retry)
			s_retry();
		break;
	default:
		break;
	}
}

void ZUI_Key(uint8_t k, bool lng, bool rpt)
{
	(void)rpt;
	if (s_ask) {
		ask_key(k);
		return;
	}
	switch (page()) {
	case P_ZONES: zones_key(k); break;
	case P_ZONE:  zone_page_key(k); break;
	case P_ZCH:   zch_key(k); break;
	case P_PICK:  pick_key(k); break;
	case P_MENU:  menu_key(k); break;
	case P_EDIT:  ed_key(k, lng); break;
	case P_ZPICK: zpick_key(k); break;
	case P_NAME:  name_key(k, lng); break;
	default:      find_key(k); break;
	}
}

void ZUI_Tick(void)
{
	if (page() == P_NAME)
		MTAP_Tick(&s_mt, SYSTEM_Ms());
}

uint16_t ZUI_Every(void) { return page() == P_NAME ? 100 : 500; }

bool ZUI_Busy(void)
{
	uint8_t p = page();
	return s_ask || p == P_EDIT || p == P_NAME || p == P_PICK || p == P_ZPICK || p == P_FIND;
}

uint32_t ZUI_Where(void)
{
	return (uint32_t)(page() & 15u) | (uint32_t)((lv()->sel + 1) & 0xFFF) << 4 | (uint32_t)(s_zone & 31u) << 16
	       | (uint32_t)(s_ask & 7u) << 21 | (uint32_t)(gZone[gActive] & 31u) << 24 | (uint32_t)(s_edit ? 1u : 0u) << 29;
}
