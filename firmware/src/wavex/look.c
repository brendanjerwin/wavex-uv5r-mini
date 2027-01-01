/* WaveX Mini / wavexradio.com: the radio's look (look.h). Our own code. */
#include "wavex/look.h"
#include "driver/extflash.h"

/* the first is WaveX as built; the others keep the greys light enough for this panel, which crushes dark ones */
const LookTheme LOOK_TH[LOOK_THEMES] = {
	{ "WaveX",    0, 0, 0, 0, 0 },
	{ "Ocean",    RGB(0, 190, 255),   RGB(0, 18, 44),    RGB(14, 58, 98),   RGB(240, 250, 255), RGB(160, 206, 230) },
	{ "Sunset",   RGB(255, 96, 64),   RGB(44, 10, 40),   RGB(104, 34, 72),  RGB(255, 244, 232), RGB(246, 186, 170) },
	{ "Forest",   RGB(64, 200, 96),   RGB(4, 28, 16),    RGB(26, 72, 44),   RGB(240, 255, 240), RGB(172, 214, 178) },
	{ "Grape",    RGB(178, 102, 255), RGB(24, 8, 48),    RGB(70, 40, 112),  RGB(250, 242, 255), RGB(206, 182, 236) },
	{ "Cherry",   RGB(255, 60, 100),  RGB(38, 0, 12),    RGB(98, 20, 42),   RGB(255, 240, 244), RGB(242, 172, 188) },
	{ "Amber",    RGB(255, 170, 0),   RGB(22, 12, 0),    RGB(74, 48, 10),   RGB(255, 214, 120), RGB(224, 168, 84) },
	{ "Mint",     RGB(0, 200, 170),   RGB(0, 26, 30),    RGB(12, 72, 74),   RGB(232, 255, 250), RGB(158, 220, 210) },
	{ "Candy",    RGB(255, 90, 180),  RGB(30, 14, 56),   RGB(84, 46, 120),  RGB(255, 236, 250), RGB(236, 176, 224) },
	{ "Night red", RGB(210, 30, 20),  RGB(8, 0, 0),      RGB(58, 8, 6),     RGB(255, 96, 80),   RGB(206, 66, 54) },
	{ "Paper",    RGB(0, 98, 220),    RGB(236, 238, 242), RGB(255, 255, 255), RGB(16, 18, 24),  RGB(80, 86, 98) },
	{ "Sand",     RGB(190, 92, 20),   RGB(240, 228, 206), RGB(255, 247, 232), RGB(48, 30, 14),  RGB(116, 88, 60) },
};

#define BD 16                                   /* home's background: the picture at 16 x 16, spread out smoothly */
static uint16_t s_bd[BD * BD];
static bool     s_have_bd;

/* f parts of 16 of a over b, plain (gfx_mix goes through the theme) */
static uint16_t mix(uint16_t a, uint16_t b, int f)
{
	int r = (b >> 11) * 16 + ((a >> 11) - (b >> 11)) * f;
	int g = (b >> 5 & 63) * 16 + ((a >> 5 & 63) - (b >> 5 & 63)) * f;
	int l = (b & 31) * 16 + ((a & 31) - (b & 31)) * f;
	return (uint16_t)((r + 8) >> 4 << 11 | (g + 8) >> 4 << 5 | (l + 8) >> 4);
}

static bool pic_there(void)                     /* a whole one: its first two pixels are written last (proglink.c) */
{
	uint8_t b[4];
	if (!APP_MemoryOk())
		return false;
	EXTFLASH_Read(PIC_AT, b, sizeof b);
	return (b[0] & b[1] & b[2] & b[3]) != 0xFF;
}

/* (1.0.2) a picture put in with Open UV-5R Mini has the low byte first: shown the other way round it is a jumble.
 * In the right order neighbouring pixels are alike; low byte first only when it is clearly the smoother (twice) and
 * the picture is a photo or drawing with enough in it to tell */
static bool s_low;
static int unlike(uint16_t a, uint16_t b)
{
	int r = (a >> 11) - (b >> 11), g = (a >> 6 & 31) - (b >> 6 & 31), l = (a & 31) - (b & 31);
	return (r < 0 ? -r : r) + (g < 0 ? -g : g) + (l < 0 ? -l : l);
}

static void order_look(void)
{
	uint16_t q[128];
	int hi = 0, lo = 0, n = 0;

	for (int y = 4; y < 128; y += 8) {
		EXTFLASH_Read(PIC_AT + (uint32_t)y * 256u, (uint8_t *)q, sizeof q);
		for (int x = 1; x < 128; x++) {
			lo += unlike(q[x], q[x - 1]);
			n += q[x] != q[x - 1];
			hi += unlike(__builtin_bswap16(q[x]), __builtin_bswap16(q[x - 1]));
		}
	}
	s_low = lo * 2 < hi && n > 300;             /* of 2032; a flat logo says too little: left as it is */
}

/* each square the mean of 8 of its 64 pixels: 16 x 128 bytes read, once */
static void backdrop_load(void)
{
	uint8_t row[256];

	s_have_bd = false;
	if (gX.wallpaper != 2 || !pic_there())
		return;
	order_look();
	for (int y = 0; y < BD; y++) {
		uint16_t r[BD] = { 0 }, g[BD] = { 0 }, l[BD] = { 0 };
		for (int k = 0; k < 2; k++) {
			EXTFLASH_Read(PIC_AT + (uint32_t)(y * 8 + 2 + k * 4) * 256u, row, sizeof row);
			for (int x = 0; x < BD; x++)
				for (int i = 0; i < 4; i++) {
					const uint8_t *q = &row[(x * 8 + 1 + i * 2) * 2];
					uint16_t c = s_low ? (uint16_t)(q[1] << 8 | q[0]) : (uint16_t)(q[0] << 8 | q[1]);
					r[x] = (uint16_t)(r[x] + (c >> 11));
					g[x] = (uint16_t)(g[x] + (c >> 5 & 63));
					l[x] = (uint16_t)(l[x] + (c & 31));
				}
		}
		for (int x = 0; x < BD; x++)
			s_bd[y * BD + x] = (uint16_t)(r[x] / 8u << 11 | g[x] / 8u << 5 | l[x] / 8u);
	}
	s_have_bd = true;
}

void LOOK_Apply(void)
{
	static const uint16_t FROM[] = { C_BG, C_CARD, C_CARD2, C_SEL, C_HAIR, C_TEXT, C_DIM, C_DIM2, C_BLUE, C_NAVY };
	uint16_t to[GFX_TH_N];
	uint16_t bg = gX.th_bg ? gX.th_bg : C_BG, card = gX.th_card ? gX.th_card : C_CARD;
	uint16_t tx = gX.th_text ? gX.th_text : C_TEXT, dim = gX.th_dim ? gX.th_dim : C_DIM, ac = gX.th_accent ? gX.th_accent : C_BLUE;

	backdrop_load();
	if (!gX.th_bg && !gX.th_card && !gX.th_text && !gX.th_dim && !gX.th_accent) {
		gfx_theme(FROM, FROM, 0);
		return;
	}
	to[0] = bg;
	to[1] = card;
	to[2] = mix(tx, card, 2);
	to[3] = mix(ac, card, 6);                   /* the chosen row: the accent showing through */
	to[4] = mix(tx, card, 3);
	to[5] = tx;
	to[6] = dim;
	to[7] = mix(dim, card, 13);
	to[8] = ac;
	to[9] = mix(ac, bg, 5);
	gfx_theme(FROM, to, sizeof FROM / sizeof FROM[0]);
}

int LOOK_Theme(void)
{
	for (unsigned i = 0; i < LOOK_THEMES; i++) {
		const LookTheme *t = &LOOK_TH[i];
		if (gX.th_accent == t->accent && gX.th_bg == t->bg && gX.th_card == t->card && gX.th_text == t->text && gX.th_dim == t->dim)
			return (int)i;
	}
	return -1;
}

void LOOK_SetTheme(unsigned i)
{
	const LookTheme *t = &LOOK_TH[i % LOOK_THEMES];
	if (LOOK_Theme() < 0) {                      /* (0.2.5) the user's own is kept (a tester: it was gone for good) */
		gX.my_theme[0] = gX.th_accent;
		gX.my_theme[1] = gX.th_bg;
		gX.my_theme[2] = gX.th_card;
		gX.my_theme[3] = gX.th_text;
		gX.my_theme[4] = gX.th_dim;
	}
	gX.th_accent = t->accent;
	gX.th_bg = t->bg;
	gX.th_card = t->card;
	gX.th_text = t->text;
	gX.th_dim = t->dim;
	LOOK_Apply();
	EXT_SaveSoon();
}

void LOOK_StepTheme(int dir)
{
	bool own = false;
	int t = LOOK_Theme(), n;

	for (int i = 0; i < 5; i++)
		own |= gX.my_theme[i] != 0;
	if (t < 0) {                                 /* on the user's own: it is the last in the round */
		LOOK_SetTheme(dir > 0 ? 0 : LOOK_THEMES - 1u);
		return;
	}
	n = t + (dir > 0 ? 1 : -1);
	if (own && (n < 0 || n >= (int)LOOK_THEMES)) {
		gX.th_accent = gX.my_theme[0];
		gX.th_bg = gX.my_theme[1];
		gX.th_card = gX.my_theme[2];
		gX.th_text = gX.my_theme[3];
		gX.th_dim = gX.my_theme[4];
		LOOK_Apply();
		EXT_SaveSoon();
	} else
		LOOK_SetTheme((unsigned)(n + (int)LOOK_THEMES));
}

bool LOOK_Boot(void)
{
	uint16_t row[128];

	if (!gX.wallpaper || !pic_there())
		return false;
	order_look();
	for (int y = 0; y < 128; y++) {
		EXTFLASH_Read(PIC_AT + (uint32_t)y * 256u, (uint8_t *)row, sizeof row);
		for (int x = 0; s_low && x < 128; x++)
			row[x] = __builtin_bswap16(row[x]);
		gfx_row(y, row);
	}
	if (gX.boot_text[0]) {
		char b[sizeof gX.boot_text + 1];
		bool was = gfx_raw(true);
		int w;
		for (unsigned i = 0; i < sizeof gX.boot_text; i++)
			b[i] = gX.boot_text[i];
		b[sizeof gX.boot_text] = 0;
		w = gfx_text_w(&F_ROW, b) + 16;
		gfx_rrect(64 - w / 2, 106, w, 17, 8, RGB(20, 20, 24));
		gfx_text_c(&F_ROW, 64, 119, b, C_TEXT);
		gfx_raw(was);
	}
	return true;
}

/* the 16 x 16 colours spread over the screen (between the squares' middles), a third as bright: text stays readable */
bool LOOK_Backdrop(int y0, int y1)
{
	uint16_t row[128];

	if (!s_have_bd)
		return false;
	for (int y = y0; y < y1; y++) {
		int v = y < 4 ? 0 : y - 4, j = v >> 3, fy = v & 7, j1 = j < BD - 1 ? j + 1 : j;
		int lr = 0, lg = 0, lb = 0, rr = 0, rg = 0, rb = 0, last = -1;
		for (int x = 0; x < 128; x++) {
			int u = x < 4 ? 0 : x - 4, i = u >> 3, fx = u & 7, i1 = i < BD - 1 ? i + 1 : i;
			if (i != last) {                    /* the two columns this square lies between, at this height (in 1/8) */
				uint16_t a = s_bd[j * BD + i], b = s_bd[j1 * BD + i], c = s_bd[j * BD + i1], d = s_bd[j1 * BD + i1];
				lr = (a >> 11) * (8 - fy) + (b >> 11) * fy;
				lg = (a >> 5 & 63) * (8 - fy) + (b >> 5 & 63) * fy;
				lb = (a & 31) * (8 - fy) + (b & 31) * fy;
				rr = (c >> 11) * (8 - fy) + (d >> 11) * fy;
				rg = (c >> 5 & 63) * (8 - fy) + (d >> 5 & 63) * fy;
				rb = (c & 31) * (8 - fy) + (d & 31) * fy;
				last = i;
			}
			/* 1/64, then 7/16 of it: 112 / 256 of the mean, with a 2 x 2 pattern so the steps don't show */
			int e = ((x ^ y) & 1) * 128 + (y & 1) * 64;
			uint16_t p = (uint16_t)(((lr * (8 - fx) + rr * fx) * 7 + e * 2) >> 10 << 11 | ((lg * (8 - fx) + rg * fx) * 7 + e * 2) >> 10 << 5
			                        | ((lb * (8 - fx) + rb * fx) * 7 + e * 2) >> 10);
			row[x] = (uint16_t)(p << 8 | p >> 8);
		}
		gfx_row(y, row);
	}
	return true;
}

uint8_t LOOK_Home(void) { return gX.home_style; }
bool    LOOK_Hides(unsigned bit) { return gX.home_items >> bit & 1u; }

unsigned LOOK_Grid(uint8_t *ids, const uint8_t *built, unsigned n)
{
	uint32_t had = 0;
	unsigned k = 0;
	bool order = false;

	for (unsigned i = 0; i < sizeof gX.apps_order; i++)
		order |= gX.apps_order[i] != 0;
	for (int pass = order ? 0 : 1; pass < 2; pass++)
		for (unsigned i = 0; i < (pass ? n : sizeof gX.apps_order); i++) {
			uint8_t id = pass ? built[i] : gX.apps_order[i];
			if (id == 0xFF)
				break;
			if (id >= AP_COUNT || had >> id & 1u)
				continue;
			had |= 1u << id;
			if (id != AP_TOOLS && gX.apps_off[id >> 3] >> (id & 7u) & 1u)
				continue;
			ids[k++] = id;
		}
	return k;
}
