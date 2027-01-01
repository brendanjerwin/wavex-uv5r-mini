/* WaveX Mini / wavexradio.com: FAST UPDATE's updater on a PC, its own source, with models of the two flash chips, the
 * screen's bus, and the core's look at the system at power-on; the power cut at every erase and every program.
 *   fup_host OLD.app|- NEW.app NEW.fup [step]    every step-th cut point (1: all) */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
#include <string>
typedef std::vector<uint8_t> Bytes;
extern uint8_t ram[0x30000];
#define BLOB_HOST
#define OLD(a) (ram + (a))
#define SPI0_CON  REG32(0x001E1C00u)
#define SPI0_BAUD REG32(0x001E1C04u)
#define SPI0_BUF  REG32(0x001E1C08u)
#define SFC_CON   REG32(0x001F0200u)
#define SFC_BUSY  REG32(0x00101000u)
#define SPI1_CON  REG32(SPI1_BASE + 0x00u)
#define SPI1_BUF  REG32(SPI1_BASE + 0x08u)
#define UART_CON0 REG32(0x001E2100u)
#define UART_CON1 REG32(0x001E2104u)
#include "../../src/wavex/fup/blob.c"

uint8_t ram[0x30000];
struct Cut {}; struct Restart {};
#define CHECK(c, ...) do { if (!(c)) { printf("FAILED line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); exit(1); } } while (0)

static uint32_t rnd_s = 1;
static uint32_t rnd() { rnd_s ^= rnd_s << 13; rnd_s ^= rnd_s >> 17; rnd_s ^= rnd_s << 5; return rnd_s; }

struct Nor {                             /* a SPI NOR chip */
	Bytes m; bool inside; bool sel = false, wel = false; int busy = 0; Bytes c; uint32_t at = 0; uint8_t sr1 = 0, sr2 = 0;
	long events = 0, cut = -1, erases = 0; int bad_prog = -1;
	void cs(bool low)
	{
		if (low && !sel) { sel = true; c.clear(); }
		else if (!low && sel) { sel = false; end(); }
	}
	void touch(uint32_t a, uint32_t n)
	{
		CHECK(inside, "the external flash was written");
		CHECK(wel, "a write without write enable");
		CHECK(!(sr1 & 0x7C) && !(sr2 & 0x40), "a write into protected blocks");
		CHECK(a >= 0xA000 - 0x100 + 0x100 && a + n <= 0x7B000, "a write outside the system: %X", a);
		wel = false; busy = 3;
	}
	void end()
	{
		if (c.empty()) return;
		if (c[0] == 0x06 && !busy) wel = true;
		if (c[0] == 0x01 && c.size() == 3) { CHECK(inside, "status"); sr1 = c[1]; sr2 = c[2]; busy = 2; }
		if (c[0] == 0x20 && c.size() == 4) {
			uint32_t a = c[1] << 16 | c[2] << 8 | c[3];
			CHECK(!busy, "an erase while busy"); touch(a & ~0xFFFu, 0x1000);
			erases++;
			if (events++ == cut) {               /* half erased: any bits */
				uint32_t how = rnd() & 3;
				for (uint32_t i = 0; i < 0x1000; i++) m[(a & ~0xFFFu) + i] |= how == 0 ? 0 : how == 1 ? 0xFF : (uint8_t)rnd();
				throw Cut();
			}
			memset(&m[a & ~0xFFFu], 0xFF, 0x1000);
		}
		if (c[0] == 0x02 && c.size() > 4) {
			uint32_t a = c[1] << 16 | c[2] << 8 | c[3], n = c.size() - 4;
			CHECK(!busy, "a program while busy"); CHECK((a & 0xFF) + n <= 0x100, "a program over a page's end"); touch(a, n);
			bool now = events++ == cut;
			uint32_t to = now ? rnd() % (n + 1) : n;
			for (uint32_t i = 0; i < to; i++) m[a + i] &= c[4 + i];
			if (now) { if (to < n) m[a + to] &= c[4 + to] | (uint8_t)rnd(); throw Cut(); }
			if (bad_prog >= 0 && events == bad_prog) m[a] ^= 1;
		}
	}
	void tx(uint8_t b)
	{
		c.push_back(b);
		if (c.size() == 4) at = c[1] << 16 | c[2] << 8 | c[3];
	}
	uint8_t rx()
	{
		if (c[0] == 0x05) { if (busy) { busy--; return sr1 | 1 | (wel ? 2 : 0); } return sr1; }
		if (c[0] == 0x35) return sr2;
		if (c[0] == 0x03 && c.size() >= 4) { CHECK(!busy, "a read while busy"); return m[at++ % m.size()]; }
		return 0xFF;
	}
};
static Nor in, ex;
static uint32_t regs[0x200000 / 4 + 1];
static uint8_t p33[0x10000];
static long lcd_bytes;
static bool sfc_on = true, bitbang;
static uint32_t wdt_ops, ops_since;

uint32_t hw_get(uint32_t a)
{
	ops_since++;
	if (a == 0x101000) return 0x20;
	if (a == 0x1E5044) return regs[a / 4];
	return regs[a / 4];
}
void hw_put(uint32_t a, uint32_t v)
{
	uint32_t old = regs[a / 4];
	ops_since++;
	regs[a / 4] = v;
	if (a == 0x1F0200) sfc_on = v & 1;
	if (a == 0x1E5000) { ex.cs(!(v & 8)); in.cs(!(v & 0x2000)); }
	if (a == 0x1E5040 && bitbang) {
		static uint32_t sh, n, out;
		bool lcd = !(v & 0x20);
		if (!ex.sel && !lcd) n = 0;
		if ((v & 1) && !(old & 1)) {
			sh = sh << 1 | (v >> 1 & 1);
			if (!n) out = ex.sel && ex.c.size() >= 1 && (ex.c[0] == 3 ? ex.c.size() >= 4 : false) ? ex.rx() : 0xFF;
			regs[0x1E5044 / 4] = (out >> (7 - n) & 1) << 2;
			if (++n == 8) { n = 0; if (lcd) lcd_bytes++; else if (ex.sel && ex.c.size() < 4) ex.tx(sh & 0xFF); sh = 0; }
		}
	}
	if (a == 0x1E1C00 && (v & 0x4000)) regs[a / 4] = v & ~0xC000u;
	if (a == 0x1E1D00 && (v & 0x4000)) regs[a / 4] = v & ~0xC000u;
	if (a == 0x1E1C08) {
		uint32_t c = regs[0x1E1C00 / 4];
		CHECK(!sfc_on, "SPI0 used while the flash controller has it");
		CHECK((c & 9) == 9, "SPI0 not set up");
		if (in.sel) { if (c & 0x1000) regs[a / 4] = in.rx(); else in.tx((uint8_t)v); }
		regs[0x1E1C00 / 4] |= 0x8000;
	}
	if (a == 0x1E1D08) {
		uint32_t c = regs[0x1E1D00 / 4];
		bool lcd = !(regs[0x1E5040 / 4] & 0x20);
		CHECK(!(lcd && ex.sel), "the screen and the flash both listen");
		if (ex.sel) { if (c & 0x1000) regs[a / 4] = ex.rx(); else ex.tx((uint8_t)v); }
		else if (lcd) lcd_bytes++;
		regs[0x1E1D00 / 4] |= 0x8000;
	}
}
uint8_t P33_Read(uint16_t r) { return p33[r]; }
static uint32_t longest;
void P33_Write(uint16_t r, uint8_t v)
{
	p33[r] = v;
	if (r == 0x80) { if (ops_since > longest) longest = ops_since; ops_since = 0; }
	if (r == 0xA0 && v == 0x10) throw Restart();
}

static Bytes file(const char *p) { FILE *f = fopen(p, "rb"); CHECK(f, "%s", p); Bytes b; int c; while ((c = fgetc(f)) != EOF) b.push_back(c); fclose(f); return b; }
static void put(uint32_t off, const Bytes &b) { for (size_t i = 0; i < b.size(); i++) ex.m[FUP_At(off + i)] = b[i]; }
static Bytes stored(const Bytes &app)    /* the flash chip with an app in it, the rest erased */
{
	Bytes f(0x100000, 0xFF), x(0x71000 + 0x6000, 0xFF);
	memcpy(&x[0x100], &app[0], app.size());
	crypt(0x4000, &x[0], (0x100 + app.size() + 0xFFF) & ~0xFFF);
	memcpy(&f[0x4000], &x[0], (0x100 + app.size() + 0xFFF) & ~0xFFF);
	for (uint32_t i = 0; i < 0x4000; i++) f[i] = (uint8_t)(i * 7);          /* the loader's and JieLi's own */
	for (uint32_t i = 0x7B000; i < 0x100000; i++) f[i] = (uint8_t)(i * 13);
	return f;
}
static uint32_t rd(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static Bytes old_app, new_app, blob, old_f, new_f;
static uint32_t len, crc;

static void power_on() { memset(regs, 0, sizeof regs); regs[0x1E5000 / 4] = regs[0x1E5040 / 4] = 0xFFFF; in.sel = ex.sel = false; in.wel = false; in.busy = 0;
	regs[0x1E1C00 / 4] = 1; regs[0x1E1C04 / 4] = 1; regs[0x1F0200 / 4] = 1; sfc_on = true; regs[0x1E1D00 / 4] = bitbang ? 0 : 1; memset(ram, 0xA5, sizeof ram); ops_since = 0; }

enum { SYS_OLD, SYS_NEW, SYS_NONE, SYS_CUT, SYS_WRONG };
static int core()                        /* what the core does at power-on (core.c CORE_Main) */
{
	for (int turns = 0; turns < 6; turns++) {
		Bytes s(in.m.begin() + 0xA000, in.m.begin() + 0xB000);
		power_on();
		crypt(0xA000, &s[0], 0x1000);
		if (rd(&s[0]) != 0x3153554F || rd(&s[4]) != 4 || rd(&s[8]) != 2 || rd(&s[12]) < 0x1E06000 || rd(&s[12]) >= 0x1E52000 || rd(&s[16]) > 0x1E52000)
			return SYS_NONE;
		if (rd(&s[12]) != 0x1E06080 || memcmp(&s[0x18], "WaveX update", 12)) {
			if (in.m == new_f) return SYS_NEW;
			return in.m == old_f ? SYS_OLD : SYS_WRONG;
		}
		memcpy(ram + 0x1000, &s[0], 0x1000);             /* blob.S _start */
		try { BLOB_Main(1); } catch (Restart &) { continue; } catch (Cut &) { return SYS_CUT; }
	}
	return SYS_WRONG;
}
static void job(uint32_t l, uint32_t c) { FupJob j = { FUP_JOB, l, c, FUP_JOB ^ l ^ c ^ FUP_JOB_KEY }; memcpy(ram + 0x1000, &blob[0], 0x1000); memcpy(ram + 0x1040, &j, 16); }
static bool start()                      /* as FUP_Go; true: cut */
{
	power_on();
	job(len, crc);
	try { BLOB_Main(0); } catch (Restart &) { return false; } catch (Cut &) { return true; }
	return false;
}

int main(int argc, char **argv)
{
	CHECK(argc > 3, "files");
	new_app = file(argv[2]); blob = file(argv[3]);
	if (strcmp(argv[1], "-")) old_app = file(argv[1]);
	else {                               /* made up: every sector another, and shorter */
		old_app = new_app; old_app.resize(new_app.size() - 5000);
		for (size_t i = 0x5F00 + 100; i < old_app.size(); i += 0x1000) old_app[i] ^= 0xFF;
	}
	int step = argc > 4 ? atoi(argv[4]) : 1, part = argc > 5 ? atoi(argv[5]) : 0;
	Bytes sys(new_app.begin() + 0x5F00, new_app.end());
	while (sys.size() & 31) sys.push_back(0xFF);
	len = sys.size(); crc = ~crc32(0xFFFFFFFF, &sys[0], len);
	Bytes mix = old_app; mix.resize(0x5F00); mix.insert(mix.end(), sys.begin(), sys.end());
	old_f = stored(old_app); new_f = stored(mix);
	in.inside = true; ex.inside = false; ex.m.assign(0x200000, 0x5A);
	put(0, sys);
	in.m = old_f;
	CHECK(core() == SYS_OLD, "the old one doesn't start");
	for (int bb = 0; bb < 2; bb++) {
		bitbang = bb; in.m = old_f; in.events = in.erases = 0; in.sr1 = 0x1C; in.sr2 = 0x40; longest = 0;
		CHECK(!start(), "cut"); CHECK(core() == SYS_NEW, "not the new one (%d)", core());
		printf("installed (%s): %ld erases and programs, %ld erases, %ld bytes to the screen, longest without the watchdog %u register accesses\n",
		       bb ? "pins" : "SPI1", in.events, in.erases, lcd_bytes, longest);
	}
	bitbang = false;
	long all = in.events, none = 0, olds = 0, news = 0;
	if (!part) {
		/* a system already there: only the first sector moves */
		in.m = new_f; in.events = 0; CHECK(!start() && core() == SYS_NEW, "again");
		/* what waits is wrong: nothing changes */
		for (int k = 0; k < 40; k++) {
			uint32_t o = FUP_At(rnd() % len); in.m = old_f; in.events = 0; ex.m[o] ^= 1 << (k & 7);
			CHECK(!start() && in.events == 0 && core() == SYS_OLD, "a wrong byte went in"); ex.m[o] ^= 1 << (k & 7);
		}
		/* wrong while half done (the external flash changed between two power-ons): the cable update mode, never a half system */
		in.m = old_f; in.events = 0; in.cut = all / 2; CHECK(start(), "no cut"); in.cut = -1; ex.m[FUP_At(1000)] ^= 1;
		CHECK(core() == SYS_NONE, "a half system"); ex.m[FUP_At(1000)] ^= 1;
		/* a page that goes wrong once is written again */
		for (int k = 1; k < all; k += 97) { in.m = old_f; in.events = 0; in.bad_prog = k; CHECK(!start() && core() == SYS_NEW, "retry %d", k); }
		in.bad_prog = -1;
	}
	for (long c = part; c < all; c += step) {
		int r, again = 0;
		in.m = old_f; in.events = 0; in.cut = c;
		CHECK(start(), "no cut at %ld", c);
		in.cut = -1;
		if (c % 3 == 0) { in.events = 0; in.cut = rnd() % all; again = 1; }      /* and cut once more on the way */
		r = core();
		if (r == SYS_CUT) { in.cut = -1; r = core(); }
		in.cut = -1;
		if (r == SYS_NONE) { none++; CHECK(again || c < 19 || c >= all - 18, "no system after a cut at %ld of %ld", c, all); }
		else if (r == SYS_NEW) news++;
		else if (r == SYS_OLD) { olds++; CHECK(c < 2, "old at %ld", c); }
		else CHECK(0, "cut at %ld: %d", c, r);
		for (uint32_t i = 0; i < 0xA000; i++) CHECK(in.m[i] == old_f[i], "under the system %X", i);
	}
	printf("power cut at %ld places: new %ld, old %ld, the cable update mode %ld\n", (all - part + step - 1) / step, news, olds, none);
	return 0;
}
