/* WaveX Mini / wavexradio.com: the apps of 0.1.2 on the PC, their logic checked without the radio: TETRIS (tetris.c),
 * 2048 (g2048.c), the kept scores (keep.c, with a made-up external flash), COUNTER's decisions (fcount.c), LISTS' tables
 * (lists.c), CLOCK's stopwatch and timer (clockw.c).
 *
 *     ./build/apps3_host
 */
#include <stdio.h>
#include <string.h>
#include "wavex/clockw.h"
#include "wavex/fcount.h"
#include "wavex/g2048.h"
#include "wavex/keep.h"
#include "wavex/lists.h"
#include "wavex/tetris.h"
#include "wavex/wx.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL "); printf(__VA_ARGS__); printf("\n"); } \
                           else { printf("ok   "); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ------------------------------------------------------------------------------------------- stand-ins */
static uint8_t flash[0x200000];
static int erases, programs, writes_outside;
static bool batt_empty, mem_ok = true, sending;
void EXTFLASH_Read(uint32_t a, uint8_t *b, uint32_t n) { memcpy(b, flash + a, n); }
int EXTFLASH_Erase4K(uint32_t a)
{
	if (a != KEEP_SECTOR)
		writes_outside++;
	memset(flash + a, 0xFF, 4096);
	erases++;
	return 0;
}
int EXTFLASH_Program(uint32_t a, const uint8_t *b, uint32_t n)
{
	if (a < KEEP_SECTOR || a + n > KEEP_SECTOR + 4096u)
		writes_outside++;
	for (uint32_t i = 0; i < n; i++)
		flash[a + i] &= b[i];                    /* a NOR flash only clears bits */
	programs++;
	return 0;
}
bool BATT_Empty(void) { return batt_empty; }
bool APP_MemoryOk(void) { return mem_ok; }
bool APP_Transmitting(void) { return sending; }
/* lists.c's screens (not run here) */
void A3_TuneVfo(uint32_t f, uint16_t t, int n, uint8_t h) { (void)f; (void)t; (void)n; (void)h; }
int A3_Digit(uint8_t k) { (void)k; return -1; }
uint32_t SYSTEM_Ms(void) { return 0; }
void UI_Title(const char *t) { (void)t; }
void UI_Hint(const char *t) { (void)t; }
void UI_Back(void) {}
void ST7735S_SetWindow(uint8_t x, uint8_t y, uint8_t w, uint8_t h) { (void)x; (void)y; (void)w; (void)h; }
void ST7735S_PushPixel(uint16_t c) { (void)c; }
void ST7735S_End(void) {}
bool SPI1_Ok(void) { return false; }
void SPI1_Send(const uint8_t *p, uint32_t n) { (void)p; (void)n; }

/* ------------------------------------------------------------------------------------------- TETRIS */
static int bits(uint16_t m) { int n = 0; while (m) { n += m & 1u; m >>= 1; } return n; }

/* the shape turned a quarter clockwise in its own box (3 x 3 for all but I and O, 4 x 4 for I) */
static uint16_t turned(uint16_t m, int box)
{
	uint16_t o = 0;
	for (int r = 0; r < 4; r++)
		for (int c = 0; c < 4; c++)
			if (m & (0x8000u >> (r * 4 + c))) {
				int nr = c, nc = box - 1 - r;
				o |= (uint16_t)(0x8000u >> (nr * 4 + nc));
			}
	return o;
}

static int filled_row(const Tetris *t, int y) { int n = 0; for (int x = 0; x < TR_W; x++) n += t->cell[y][x] != 0; return n; }

static void tetris(void)
{
	Tetris t;
	int ok = 1;

	for (int k = 0; k < TR_KINDS; k++)
		for (int r = 0; r < 4; r++) {
			uint16_t m = TR_Shape((uint8_t)k, (uint8_t)r);
			if (bits(m) != 4)
				ok = 0;
			if (k != TR_O && turned(m, k == TR_I ? 4 : 3) != TR_Shape((uint8_t)k, (uint8_t)((r + 1) & 3)))
				ok = 0;
		}
	CHECK(ok, "the seven pieces: four cells in every turn, each turn the one before turned clockwise");

	memset(&t, 0, sizeof t);
	TR_Start(&t, 1234u);
	CHECK(t.state == TR_RUN && t.score == 0 && t.lines == 0, "a new game runs, nothing scored");
	{
		int seen[TR_KINDS] = { 0 }, all = 1;
		Tetris u = t;
		/* the bag: every seven pieces, each of the seven once */
		for (int i = 0; i < 7; i++) {
			seen[u.kind]++;
			memset(u.cell, 0, sizeof u.cell);
			TR_Drop(&u);
		}
		for (int k = 0; k < TR_KINDS; k++)
			all &= seen[k] == 1;
		CHECK(all, "the first seven pieces are the seven kinds, once each");
	}
	/* moves stop at the walls */
	{
		int n = 0;
		while (TR_Move(&t, -1))
			n++;
		CHECK(n <= 3 && !TR_Move(&t, -1), "left until the wall (%d moves), then no more", n);
		n = 0;
		while (TR_Move(&t, 1))
			n++;
		CHECK(n >= 5 && n <= 7, "right until the other wall (%d moves)", n);
	}
	/* falling: a piece on the floor takes one more fall to lock (time to slide), a soft drop locks at once */
	memset(&t, 0, sizeof t);
	TR_Start(&t, 77u);
	{
		uint8_t k0 = t.kind;
		int gy = TR_GhostY(&t), falls = 0;
		while (t.y < gy && falls < 40) {
			TR_Fall(&t, false);
			falls++;
		}
		CHECK(t.y == gy && t.kind == k0 && !t.landed, "it falls to where its shadow is (%d falls)", falls);
		TR_Fall(&t, false);
		CHECK(t.landed && t.kind == k0, "landed: not locked yet");
		TR_Fall(&t, false);
		CHECK(t.kind != k0 || t.y < gy, "the next fall locks it and the next piece comes");
		CHECK(filled_row(&t, TR_H - 1) > 0, "the bottom row has its cells");
	}
	/* a full row goes and scores; four at once score 800 x (level + 1) */
	memset(&t, 0, sizeof t);
	TR_Start(&t, 5u);
	for (int y = TR_H - 4; y < TR_H; y++)
		for (int x = 0; x < TR_W; x++)
			t.cell[y][x] = x == 9 ? 0 : 1;           /* four rows, all but the last column */
	t.kind = TR_I;
	t.rot = 1;                                   /* upright: column 2 of its box */
	t.x = 7;
	t.y = -1;
	{
		uint32_t before = t.score;
		int dropped = TR_GhostY(&t) - t.y;
		TR_Drop(&t);
		CHECK(t.lines == 4 && t.score == before + 800u + 2u * (uint32_t)dropped && t.cleared == 4,
		      "an upright I into the gap: four lines, 800 points and 2 a row dropped (%u)", t.score);
		CHECK(filled_row(&t, TR_H - 1) == 0, "the rows are gone, nothing left at the bottom");
	}
	/* a level every ten lines, faster falls */
	t.lines = 19;
	{
		uint16_t slow = TR_StepMs(&t);
		for (int x = 0; x < TR_W; x++)
			t.cell[TR_H - 1][x] = x == 0 ? 0 : 1;
		memset(t.cell, 0, sizeof t.cell[0] * (TR_H - 1));
		t.kind = TR_I;
		t.rot = 1;
		t.x = -2;
		t.y = -1;
		TR_Drop(&t);
		CHECK(t.lines == 20 && t.level == 2 && TR_StepMs(&t) < slow, "20 lines: level 3, falls faster (%u ms)", TR_StepMs(&t));
	}
	/* turning next to the wall moves it off the wall */
	memset(&t, 0, sizeof t);
	TR_Start(&t, 9u);
	t.kind = TR_I;
	t.rot = 1;
	t.x = -2;
	t.y = 4;
	CHECK(TR_Turn(&t) && t.x >= 0 && t.rot == 2, "an upright I at the left wall turns, moved in (x %d)", t.x);
	/* the end: no room for the next piece */
	memset(&t, 0, sizeof t);
	TR_Start(&t, 3u);
	for (int y = 0; y < TR_H; y++)
		for (int x = 0; x < TR_W; x++)
			t.cell[y][x] = (x + y) % 3 ? 1 : 0;      /* a well full of holes, no row whole */
	t.y = 0;
	TR_Drop(&t);
	CHECK(t.state == TR_OVER, "a well with no room: game over");
	CHECK(t.best >= t.score, "the best is at least the score");
	{
		uint32_t best = t.best;
		TR_Start(&t, 4u);
		CHECK(t.best == best && t.score == 0 && t.state == TR_RUN, "a new game keeps the best (%u)", best);
	}
	CHECK(TR_Fall(&(Tetris){ .state = TR_PAUSE }, false) == TR_PAUSE, "paused: nothing falls");
}

/* ------------------------------------------------------------------------------------------- 2048 */
static void set(G2048 *g, const char *rows)    /* 16 exponents as hex digits, row by row ("1100 ...") */
{
	int k = 0;
	for (const char *p = rows; *p && k < 16; p++)
		if (*p != ' ') {
			g->v[k / 4][k % 4] = (uint8_t)(*p >= 'a' ? *p - 'a' + 10 : *p - '0');
			k++;
		}
}

static int same(const G2048 *g, const char *rows, int skip_r, int skip_c)
{
	int k = 0;
	for (const char *p = rows; *p && k < 16; p++)
		if (*p != ' ') {
			int want = *p >= 'a' ? *p - 'a' + 10 : *p - '0', r = k / 4, c = k % 4;
			if (!(r == skip_r && c == skip_c) && g->v[r][c] != want)
				return 0;
			k++;
		}
	return 1;
}

static void g2048(void)
{
	G2048 g;
	int n = 0;

	memset(&g, 0, sizeof g);
	G4_Start(&g, 42u);
	for (int i = 0; i < 16; i++)
		n += g.v[i / 4][i % 4] != 0;
	CHECK(n == 2 && g.state == G4_RUN && g.score == 0, "a new game: two tiles");

	/* 2 2 2 2 left: 4 4 (each tile merges once a move), 8 points; then a new tile somewhere empty */
	memset(&g, 0, sizeof g);
	g.state = G4_RUN;
	set(&g, "1111 0000 0000 0000");
	CHECK(G4_Move(&g, G4_LEFT) && same(&g, "2200 0000 0000 0000", g.nr, g.nc) && g.score == 8,
	      "2 2 2 2 left: 4 4, 8 points");
	CHECK(g.v[g.nr][g.nc] == 1 || g.v[g.nr][g.nc] == 2, "a 2 or a 4 came");
	/* 2 2 4 right: 4 4 (the merged 4 doesn't take the other) */
	memset(&g, 0, sizeof g);
	g.state = G4_RUN;
	set(&g, "0112 0000 0000 0000");
	G4_Move(&g, G4_RIGHT);
	CHECK(same(&g, "0022 0000 0000 0000", g.nr, g.nc) && g.score == 4, "2 2 4 right: 4 4, 4 points");
	/* 4 2 2 up the column: 4 4 */
	memset(&g, 0, sizeof g);
	g.state = G4_RUN;
	set(&g, "2000 1000 1000 0000");
	G4_Move(&g, G4_UP);
	CHECK(same(&g, "2000 2000 0000 0000", g.nr, g.nc), "4 2 2 up: 4 4");
	/* down */
	memset(&g, 0, sizeof g);
	g.state = G4_RUN;
	set(&g, "1000 0000 1000 1000");
	G4_Move(&g, G4_DOWN);
	CHECK(same(&g, "0000 0000 1000 2000", g.nr, g.nc), "2 . 2 2 down: 2 4");
	/* nothing moves: no new tile */
	memset(&g, 0, sizeof g);
	g.state = G4_RUN;
	set(&g, "1200 0000 0000 0000");
	CHECK(!G4_Move(&g, G4_LEFT) && same(&g, "1200 0000 0000 0000", -1, -1), "a slide that moves nothing: no new tile");
	/* stuck: game over */
	memset(&g, 0, sizeof g);
	g.state = G4_RUN;
	set(&g, "1212 2121 1212 2120");
	G4_Move(&g, G4_RIGHT);
	CHECK(g.state == G4_OVER || G4_CanMove(&g), "the last free cell taken: over unless a merge is left");
	memset(&g, 0, sizeof g);
	g.state = G4_RUN;
	set(&g, "1212 2121 1212 2121");
	CHECK(!G4_CanMove(&g), "a full board with no pair: no move left");
	/* 1024 + 1024: 2048, won, the game goes on */
	memset(&g, 0, sizeof g);
	g.state = G4_RUN;
	set(&g, "aa00 0000 0000 0000");
	G4_Move(&g, G4_LEFT);
	CHECK(g.won && g.top == 11 && g.state == G4_RUN && g.score == 2048u, "1024 + 1024: 2048, won, the game goes on");
	CHECK(g.best == 2048u, "the best follows the score");
	G4_Start(&g, 1u);
	CHECK(g.best == 2048u && g.score == 0 && !g.won, "a new game keeps the best");
}

/* ------------------------------------------------------------------------------------------- the kept scores */
static void keep(void)
{
	uint8_t r[KEEP_REC];
	Keep k = { { 0 } }, back;

	memset(flash, 0xFF, sizeof flash);
	k.best[0] = 37;
	k.best[1] = 123456;
	k.best[2] = 0x1234567u;                       /* over three bytes: kept as the most they hold */
	KEEP_Pack(r, &k);
	CHECK(r[0] == 'W' && r[1] == 'G' && KEEP_Unpack(r, &back) && back.best[0] == 37 && back.best[1] == 123456
	      && back.best[2] == 0xFFFFFFu, "a record packs and unpacks (a score over 16 777 215 kept as that)");
	r[9] ^= 1;
	CHECK(!KEEP_Unpack(r, &back), "a record with a bad CRC is not taken");

	/* blank: zeros; a save writes one record in the sector, nowhere else */
	KEEP_Load();
	CHECK(gKeep.best[0] == 0 && KEEP_Ours(), "a blank sector: no scores, and it is ours to use");
	gKeep.best[0] = 12;
	CHECK(KEEP_Save() && programs == 1 && !erases && !writes_outside, "a save programs one record, no erase");
	gKeep.best[1] = 900;
	KEEP_Save();
	gKeep.best[0] = gKeep.best[1] = 0;
	KEEP_Load();
	CHECK(gKeep.best[0] == 12 && gKeep.best[1] == 900, "after a power-off: the newest record (12, 900)");
	/* not now: an empty battery, sending, no memory chip */
	programs = 0;
	batt_empty = true;
	CHECK(!KEEP_Save() && !programs, "an empty battery: nothing written");
	batt_empty = false;
	sending = true;
	CHECK(!KEEP_Save() && !programs, "while sending: nothing written");
	sending = false;
	/* full: erased, and the log starts again */
	for (int i = 0; i < (int)KEEP_SLOTS; i++) {
		gKeep.best[3] = (uint32_t)i;
		KEEP_Save();
	}
	CHECK(erases == 1 && !writes_outside, "a full sector is erased once, then written again");
	gKeep.best[3] = 0;
	KEEP_Load();
	CHECK(gKeep.best[3] == KEEP_SLOTS - 1u && gKeep.best[0] == 12, "the newest after the erase is read (%u)", gKeep.best[3]);
	/* someone else's data in the sector: never written, the scores last until power-off */
	memset(flash + KEEP_SECTOR, 0xFF, 4096);
	flash[KEEP_SECTOR + 5 * KEEP_REC] = 0x42;
	programs = erases = 0;
	KEEP_Load();
	gKeep.best[0] = 99;
	CHECK(!KEEP_Ours() && !KEEP_Save() && !programs && !erases && flash[KEEP_SECTOR] == 0xFF,
	      "another firmware's byte in the sector: it is left alone");
	/* a record cut short by a power-off is ours, and skipped */
	memset(flash + KEEP_SECTOR, 0xFF, 4096);
	k.best[0] = 5;
	KEEP_Pack(r, &k);
	memcpy(flash + KEEP_SECTOR, r, KEEP_REC);
	memcpy(flash + KEEP_SECTOR + KEEP_REC, r, 10);        /* the second one cut after 10 bytes */
	KEEP_Load();
	CHECK(KEEP_Ours() && gKeep.best[0] == 5, "a record cut short: skipped, the one before counts, still ours");
	mem_ok = false;
	KEEP_Load();
	CHECK(!KEEP_Ours(), "no memory chip: nothing used");
	mem_ok = true;
}

/* ------------------------------------------------------------------------------------------- COUNTER */
static void counter(void)
{
	FCount c;
	uint32_t t = 1000;
	uint8_t r = FCR_STAY;
	int swaps = 0;

	CHECK(FC_Snap(14652013u) == 14652000u && FC_Snap(46256210u) == 46256250u && FC_Snap(44600640u) == 44600625u
	      && FC_Snap(14652260u) == 14652250u && FC_Snap(16255000u) == 16255000u,
	      "the grid: 146.52013 -> 146.520, 462.5621 -> 462.5625, 446.0064 -> 446.00625, 146.5226 -> 146.5225");
	CHECK(FC_Valid(1800000u) && FC_Valid(130000000u) && !FC_Valid(70000000u) && !FC_Valid(1700000u) && !FC_Valid(0),
	      "readings outside 18-660 and 840-1300 MHz are not taken");
	FC_Start(&c, t);
	CHECK(!c.uhf && FC_Front(&c) < 30000000u, "it starts on the VHF front end");
	/* nothing near: the other front end every 1.5 s, round and round */
	for (int i = 0; i < 400; i++) {
		t += 10;
		if (FC_Reading(&c, 0, t) == FCR_SWAP)
			swaps++;
	}
	CHECK(swaps == 2 && c.state == FC_LOOK && !c.uhf, "nothing for 4 s: UHF at 1.5 s, VHF again at 3 s (%d)", swaps);
	/* noise: readings that never agree keep it looking (and don't hold it on one front end) */
	swaps = 0;
	for (int i = 0; i < 200; i++) {
		t += 10;
		r = FC_Reading(&c, i % 20 == 0 ? 10000000u + (uint32_t)i * 123457u : 0, t);
		if (r == FCR_SWAP)
			swaps++;
	}
	CHECK(c.state == FC_LOOK && swaps >= 1, "readings that don't agree: still looking, the front ends still change");
	/* three readings within 1 kHz: found, on the grid */
	FC_Start(&c, t);
	FC_Reading(&c, 14652013u, t += 200);
	CHECK(c.state == FC_LOOK && c.hits == 1, "one reading: not yet");
	FC_Reading(&c, 14652075u, t += 200);
	r = FC_Reading(&c, 14651990u, t += 200);
	CHECK(r == FCR_FOUND && c.state == FC_TONE && c.f == 14652000u, "three within 1 kHz: found, 146.520");
	/* two near, one far: it starts counting again */
	FC_Start(&c, t);
	FC_Reading(&c, 14652000u, t += 200);
	FC_Reading(&c, 14652050u, t += 200);
	FC_Reading(&c, 14682000u, t += 200);
	CHECK(c.state == FC_LOOK && c.hits == 1, "a reading 300 kHz away: counted again from it");
	/* the tone: read twice, settled */
	FC_Start(&c, t);
	for (int i = 0; i < 3; i++)
		FC_Reading(&c, 46256250u, t += 200);
	CHECK(FC_Tone(&c, 1413, t += 100) == FCR_STAY, "a tone read once: not yet");
	CHECK(FC_Tone(&c, 0, t += 100) == FCR_STAY && FC_Tone(&c, 1413, t += 100) == FCR_DONE && c.tone == 1413
	      && c.state == FC_DONE, "read twice: 141.3 Hz");
	/* no tone: after 6 s, none */
	FC_Start(&c, t);
	for (int i = 0; i < 3; i++)
		FC_Reading(&c, 14652000u, t += 200);
	r = FCR_STAY;
	for (int i = 0; i < 700 && r == FCR_STAY; i++)
		r = FC_Tone(&c, 0, t += 10);
	CHECK(r == FCR_DONE && !c.tone && t - c.t_tone >= FC_TONE_MS, "no tone heard: none, after %u s", FC_TONE_MS / 1000u);
	CHECK(FC_Reading(&c, 14652000u, t) == FCR_STAY && c.state == FC_DONE, "found stays found until 0 starts again");
	/* 0.2.3: a count of 16/17 (a tester's video: 465.7625 read as 438.365) is put right by where the signal is */
	{
		uint32_t f[FC_CANDS];
		uint16_t rs[FC_CANDS];
		unsigned n;
		FC_Start(&c, t);
		for (int i = 0; i < 3; i++)
			FC_Reading(&c, 43836470u + (uint32_t)i * 20u, t += 200);
		CHECK(c.f == 43836500u, "the count as his: 438.365");
		n = FC_Cands(&c, 14652000u, 14652000u, f);
		CHECK(n == 3u && f[0] == 43836500u && f[1] == 46576250u && f[2] == 14652000u, "checked too: 465.7625, the sides (%u)", n);
		rs[0] = 90; rs[1] = 220; rs[2] = 60;
		CHECK(FC_Pick(&c, f, rs, n) && c.f == 46576250u, "the signal is on 465.7625: that is it");
		c.f = 43836500u;
		rs[0] = 220; rs[1] = 90;
		CHECK(FC_Pick(&c, f, rs, n) && c.f == 43836500u, "a radio that is on 438.365: stays");
		rs[0] = rs[1] = rs[2] = 62;
		CHECK(!FC_Pick(&c, f, rs, n) && c.f == 43836500u, "all alike: not settled, the count stays");
		n = FC_Cands(&c, 46576250u, 43836250u, f);
		CHECK(n == 2u, "the same place isn't checked twice (%u)", n);
	}
}

/* ------------------------------------------------------------------------------------------- LISTS */
static bool find(const char *list, const char *label, uint32_t *f, uint8_t *fl)
{
	char b[24];
	for (uint8_t l = 0; l < LISTS_Count(); l++)
		if (!strcmp(LISTS_Name(l), list))
			for (uint8_t i = 0; LISTS_Entry(l, i, b, f, fl); i++)
				if (!strcmp(b, label))
					return true;
	return false;
}

static void lists(void)
{
	char b[24], c[24], fs[14];
	uint32_t f, g;
	uint8_t fl, fl2;
	int bad = 0, n = 0, dup = 0, rx = 0;

	for (uint8_t l = 0; l < LISTS_Count(); l++)
		for (uint8_t i = 0; LISTS_Entry(l, i, b, &f, &fl); i++) {
			n++;
			if (!FC_Valid(f))
				bad++;
			for (uint8_t k = 0; k < i; k++)
				if (LISTS_Entry(l, k, c, &g, &fl2) && !strcmp(b, c))
					dup++;
			/* receive only: the weather, marine, air, space and CB lists, every entry */
			if ((!strcmp(LISTS_Name(l), "Weather") || !strcmp(LISTS_Name(l), "Marine") || !strcmp(LISTS_Name(l), "Air")
			     || !strcmp(LISTS_Name(l), "Space") || !strcmp(LISTS_Name(l), "CB")) && !(fl & LP_RX))
				rx++;
		}
	CHECK(!bad && !dup && !rx, "%d presets: all inside what the chip receives, no name twice in a list, the receive-only lists all receive only", n);
	/* CB: 40, the plan's order (23 is 27.255, between 26 and 27's neighbours), AM and receive only */
	CHECK(find("CB", "CB 1", &f, &fl) && f == 2696500u && find("CB", "CB 9 Emergency", &f, &fl) && f == 2706500u
	      && find("CB", "CB 19 Highway", &f, &fl) && f == 2718500u && (fl & LP_AM) && (fl & LP_RX)
	      && find("CB", "CB 23", &f, &fl) && f == 2725500u && find("CB", "CB 24", &f, &fl) && f == 2723500u
	      && find("CB", "CB 25", &f, &fl) && f == 2724500u && find("CB", "CB 40", &f, &fl) && f == 2740500u,
	      "CB: 1 26.965, 9 27.065, 19 27.185 (AM, receive only), 23 27.255, 24 27.235, 25 27.245, 40 27.405");
	CHECK(find("FRS / GMRS", "Ch 1", &f, &fl) && f == 46256250u && !(fl & LP_N) && find("FRS / GMRS", "Ch 8", &f, &fl)
	      && f == 46756250u && (fl & LP_N) && find("FRS / GMRS", "Ch 14", &f, &fl) && f == 46771250u
	      && find("FRS / GMRS", "Ch 15", &f, &fl) && f == 46255000u && find("FRS / GMRS", "Ch 22", &f, &fl) && f == 46272500u,
	      "FRS / GMRS: 1 462.5625, 8 467.5625 narrow, 14 467.7125, 15 462.550, 22 462.725");
	CHECK(find("PMR446", "PMR 1", &f, &fl) && f == 44600625u && find("PMR446", "PMR 16", &f, &fl) && f == 44619375u,
	      "PMR446: 1 446.00625, 16 446.19375");
	/* marine: every channel by the plan's rule, ship side: 156.000 + 50 kHz x n (1-28), 156.025 + 50 kHz x (n - 60) */
	{
		int wrong = 0, m = 0;
		for (uint8_t l = 0; l < LISTS_Count(); l++)
			if (!strcmp(LISTS_Name(l), "Marine"))
				for (uint8_t i = 0; LISTS_Entry(l, i, b, &f, &fl); i++) {
					uint16_t ch = LISTS_Number(b);
					uint32_t want = ch <= 28u ? 15600000u + ch * 5000u : 15602500u + (ch - 60u) * 5000u;
					m++;
					if (f != want || !(fl & LP_RX))
						wrong++;
				}
		CHECK(m >= 30 && !wrong, "marine: %d channels, each on its plan frequency, receive only", m);
	}
	CHECK(find("Marine", "16 Distress, calling", &f, &fl) && f == 15680000u && find("Marine", "22A Coast Guard", &f, &fl)
	      && f == 15710000u && find("Weather", "WX1", &f, &fl) && f == 16255000u && find("Air", "Emergency", &f, &fl)
	      && f == 12150000u && find("Space", "ISS voice, SSTV", &f, &fl) && f == 14580000u,
	      "marine 16 156.800, 22A 157.100; WX1 162.550; air emergency 121.500; ISS 145.800");
	CHECK(LISTS_Number("16 Distress") == 16 && LISTS_Number("Ch 7") == 7 && LISTS_Number("WX3") == 3
	      && LISTS_Number("Canada 21B") == 21 && LISTS_Number("Red dot") == 0, "a typed number finds 16, Ch 7, WX3, 21B");
	CHECK(!strcmp(LISTS_Freq(fs, 14652000u), "146.520") && !strcmp(LISTS_Freq(fs, 46256250u), "462.5625")
	      && !strcmp(LISTS_Freq(fs, 44600625u), "446.00625") && !strcmp(LISTS_Freq(fs, 2696500u), "26.965"),
	      "frequencies shown: 146.520, 462.5625, 446.00625, 26.965");
}

/* ------------------------------------------------------------------------------------------- CLOCK */
static void clock(void)
{
	ClockW c;
	char b[20];
	uint32_t t = 0xFFFFF000u;                    /* near the millisecond clock's wrap (49.7 days on) */
	int rings = 0;

	CHECK(!strcmp(CLK_Fmt(b, 0, true), "0:00.00") && !strcmp(CLK_Fmt(b, 83450, true), "1:23.45")
	      && !strcmp(CLK_Fmt(b, 754560, true), "12:34.56") && !strcmp(CLK_Fmt(b, 3723400, true), "1:02:03.4")
	      && !strcmp(CLK_Fmt(b, 600000, false), "10:00") && !strcmp(CLK_Fmt(b, 3600000, false), "60:00")
	      && !strcmp(CLK_Fmt(b, 5999000, false), "99:59"),
	      "shown as 0:00.00, 1:23.45, 12:34.56, 1:02:03.4 (tenths past an hour); the timer 10:00, 60:00, 99:59");
	CHECK(CLK_Typed(CLK_Typed(CLK_Typed(0, 1), 3), 0) == 90 && CLK_Typed(CLK_Typed(0, 4), 5) == 45
	      && CLK_Typed(CLK_Typed(0, 9), 9) == 59 && CLK_Typed(CLK_CD_MAX, 9) == 95u * 60u + 59u,
	      "typed from the right: 1 3 0 is 1:30, 4 5 is 0:45, 9 9 is 0:59; a fifth digit pushes the first out");
	CLK_Init(&c);
	CHECK(!c.sw_run && CLK_SwMs(&c, t) == 0 && c.cd_set == 300 && CLK_CdLeftMs(&c, t) == 300000u,
	      "fresh: the stopwatch at 0, the timer set to 5:00");
	CLK_SwStartStop(&c, t);
	CLK_SwLapReset(&c, t + 5000);                /* laps across the wrap */
	CLK_SwLapReset(&c, t + 12500);
	CHECK(c.laps == 2 && c.lap[0] == 7500 && c.lap[1] == 5000 && CLK_SwMs(&c, t + 13000) == 13000,
	      "laps across the clock's wrap: 5.00, then 7.50 (newest first), 13 s in all");
	CLK_SwStartStop(&c, t + 20000);
	CHECK(!c.sw_run && CLK_SwMs(&c, t + 99999) == 20000, "stopped at 20 s, it stays there");
	CLK_SwStartStop(&c, t + 30000);
	CHECK(CLK_SwMs(&c, t + 31000) == 21000, "started again: it goes on from 20 s");
	CLK_SwStartStop(&c, t + 31000);
	CLK_SwLapReset(&c, t + 31000);
	CHECK(CLK_SwMs(&c, t + 40000) == 0 && c.laps == 0, "stopped, * resets it to 0 with no laps");
	CLK_CdSet(&c, CLK_ID_S, true, true);
	CLK_CdStartStop(&c, t);
	for (uint32_t ms = 0; ms <= 3u * 600000u + 50u; ms += 10u)
		rings += CLK_CdTick(&c, t + ms);
	CHECK(rings == 3 && c.cd_run && c.rings == 3 && CLK_CdLeftMs(&c, t + 1800050u) == 599950u,
	      "the 10-minute ID: rings at 10, 20 and 30 min and goes on, with no drift (%d rings)", rings);
	CLK_CdStartStop(&c, t + 1800050u);
	CHECK(!c.cd_run && CLK_CdLeftMs(&c, t + 9999999u) == 599950u, "paused: what is left stays");
	CLK_CdSet(&c, 90, false, false);
	CLK_CdStartStop(&c, t);
	rings = 0;
	for (uint32_t ms = 0; ms <= 200000u; ms += 10u)
		rings += CLK_CdTick(&c, t + ms);
	CHECK(rings == 1 && !c.cd_run && CLK_CdLeftMs(&c, t + 200000u) == 0, "once: rings at 1:30, then stops at 0");
	CLK_CdStartStop(&c, t + 300000u);
	CHECK(c.cd_run && CLK_CdLeftMs(&c, t + 300000u) == 90000u, "MENU at 0: from the time set again");
	CLK_CdReset(&c);
	CHECK(!c.cd_run && CLK_CdLeftMs(&c, t) == 90000u, "* resets it to the time set");
	CLK_CdSet(&c, 60, true, false);
	CLK_CdStartStop(&c, t);
	CHECK(CLK_CdTick(&c, t + 600000u) && c.cd_run && CLK_CdLeftMs(&c, t + 600000u) == 60000u,
	      "repeating, far behind (the screen was busy): counts from now, not a burst of rings");
}

int main(void)
{
	tetris();
	g2048();
	keep();
	counter();
	lists();
	clock();
	printf("tetris, 2048, kept scores, counter, lists, clock: %d checks, %d failed\n", checks, fails);
	return fails ? 1 : 0;
}
