/* WaveX Mini / wavexradio.com: TEXT between WaveX Mini's link (src/wavex/txt.c) and the WaveX DM-32 1.7's and UV-32
 * 9.2b's own code, run together on the PC (tests/interop/run.sh builds it in a scratch folder from their trees,
 * read-only; nothing of theirs is kept here).
 *
 *   DM-32: its wxtext.c, the software modem: our packets go to it as the discriminator audio a BK4819-family chip's
 *     transmission gives (450 bit/s two-level FSK, the preamble, the sync, the 32 bytes high byte of each FIFO word
 *     first), at either polarity; what it sends back (its 2-bit symbol queue) is turned back into bits and handed to
 *     our parser as the Mini's chip would hand it over (the first byte of each pair into the high half of a FIFO word),
 *     at either polarity. Its tries step through the byte orders and polarities until it hears a receipt.
 *   UV-32: its t_take (t_scramble, t_sum, t_take copied out of body.c by extract_uv32.py): our packets as its chip hands
 *     them over, and inverted (9.2b reads those too); its packets as t_send_out / t_poll and t_transmit build them.
 *   0.2.0's packets (docs/AIR-020.md): the same receivers, the AR-5RM TEXT app's and the Mini 0.1.9's own, take them as they always did.
 * Prints the bytes the two radios put on the air, for txt_host.c's fixed vectors. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "wavex/txt.h"
#include "wxtext.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } else { printf("ok   "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void hex(const char *what, const uint8_t *p)
{
	printf("     %s:", what);
	for (int i = 0; i < 32; i++)
		printf(" %02X", p[i]);
	printf("\n");
}

/* ------------------------------------------------------------------------------------------- the air to the DM-32 */
#define FS 8000
static int16_t air[FS * 6];
static int nair;
static double frac;

static void put_level(int16_t v, double n)
{
	frac += n;
	int k = (int)frac;
	frac -= k;
	while (k-- > 0 && nair < (int)(sizeof air / sizeof air[0]))
		air[nair++] = v;
}

static void put_byte(uint8_t b, int inv)
{
	for (int i = 7; i >= 0; i--)
		put_level((((b >> i) & 1) ^ inv) ? 6000 : -6000, FS / 450.0);
}

/* a WaveX Mini transmission of whitened packets (txtradio.c): 30 ms of carrier (20 between packets), the preamble,
 * the sync, the 32 bytes in FIFO-word order (the high byte of each word first), the chip's 2 bytes of run-out, 30 ms
 * of tail; quiet before and after */
static void mini_tx(uint8_t pkt[][TXT_LEN], int n, int inv)
{
	uint16_t w[16];

	nair = 0;
	frac = 0;
	put_level(0, FS * 0.3);
	for (int k = 0; k < n; k++) {
		put_level(0, FS * (k ? 0.020 : 0.030));
		for (int i = 0; i < 16; i++)
			put_byte(0x55, inv);
		put_byte(0x30, inv);
		put_byte(0x72, inv);
		put_byte(0x57, inv);
		put_byte(0x6C, inv);
		TXT_Words(pkt[k], w);
		for (int i = 0; i < 16; i++) {
			put_byte((uint8_t)(w[i] >> 8), inv);
			put_byte((uint8_t)w[i], inv);
		}
		put_byte(0x55, inv);
		put_byte(0x55, inv);
	}
	put_level(0, FS * 0.030);
	put_level(0, FS * 1.5);              /* then quiet: its receipt comes 250 ms after, once it has been quiet 150 ms */
}

/* feeds the DM-32 the air from `from`; 1 when it wants to send (its queue holds the transmission) */
static int dm_feed(int *from)
{
	while (*from + 16 <= nair) {
		wxtext_samples(air + *from, 16);
		*from += 16;
		if (wxtext_poll(2, 0))
			return 1;
	}
	return 0;
}

/* ------------------------------------------------------------------------------------------- the DM-32's air back */
static uint8_t s_sym[80000];

/* its transmission's bits (the first symbol of each bit: wxtext.c put_bit, 32 symbols every 3 bits; symbol 1 is +3) */
static int dm_bits(uint8_t *bits, int max)
{
	uint8_t c[36];
	int r, nsym = 0, nb = 0, pos = 0;
	uint32_t fr = 0;

	do {
		r = wxtext_chunk(c);
		if (!r)
			break;
		for (int i = 0; i < 36; i++)
			for (int j = 3; j >= 0; j--)
				if (nsym < (int)sizeof s_sym)
					s_sym[nsym++] = (uint8_t)((c[i] >> (2 * j)) & 3);
	} while (r != 2);
	while (pos < nsym && nb < max) {
		int n;
		fr += 32;
		n = (int)(fr / 3);
		fr -= (uint32_t)n * 3;
		bits[nb++] = s_sym[pos] == 1;
		pos += n;
	}
	return nb;
}

/* the packets in those bits as the Mini's chip hands them over: after each sync (either polarity: inv_air turns every
 * bit over first, for the unknown sense of the DM-32's deviation against the chip's), 32 bytes, the first of each
 * pair into the high half of a FIFO word (TXT_Unwords: the low half is byte 2k) */
static int dm_packets(const uint8_t *bits, int nb, int inv_air, uint8_t out[4][TXT_LEN])
{
	int n = 0;
	uint32_t sh = 0;

	for (int i = 0; i < nb && n < 4; i++) {
		sh = sh << 1 | (uint32_t)(bits[i] ^ inv_air);
		if ((sh == 0x3072576Cu || sh == ~0x3072576Cu) && i + 256 < nb) {
			uint8_t a[32];
			int neg = sh != 0x3072576Cu;
			for (int k = 0; k < 32; k++) {
				a[k] = 0;
				for (int b = 0; b < 8; b++)
					a[k] = (uint8_t)(a[k] << 1 | ((bits[i + 1 + k * 8 + b] ^ inv_air) ^ (neg ? 0 : 0)));
			}
			for (int k = 0; k < 16; k++) {      /* word k = (air 2k << 8) | air 2k+1 */
				out[n][2 * k] = a[2 * k + 1];
				out[n][2 * k + 1] = a[2 * k];
			}
			n++;
			i += 256;
			sh = 0;
		}
	}
	return n;
}

/* ------------------------------------------------------------------------------------------- the UV-32 */
extern uint8_t t_rx[32];
extern uint32_t t_me, t_outid, t_pending, t_reply_due, t_reply_to, t_reply_id, t_has_last, t_nok, t_nbad, t_now;
extern int uv_result;
extern const char *uv_note;
extern char uv_text[];
void t_take(void);
void uv_seal(uint8_t *p);                 /* t_transmit's packet finish (extract_uv32.py) */

static int uv_take(const uint8_t *p)
{
	memcpy(t_rx, p, 32);
	uv_result = 0;
	t_reply_due = 0;
	t_take();
	return uv_result;
}

/* ------------------------------------------------------------------------------------------- the runs */
static void mini_to_dm32(const char *text, int inv)
{
	static uint8_t num = 0x06;            /* a new message number each time (the same one again is a repeat to it) */
	uint8_t pk[2][TXT_LEN], bits[20000], back[4][TXT_LEN];
	int n = TXT_BuildMsg(pk, 0x2B, ++num, text), at = 0, nb, np, got = 0;
	TxtLink a;
	TxtPkt r;

	TXT_Init(&a, 0x2B, 1, 0);
	a.out_num = (uint8_t)(num - 1u);      /* the next is num: as built above */
	TXT_Send(&a, text, 0, TXT_TRIES);
	mini_tx(pk, n, inv);
	int before = wxt.n;
	int want = dm_feed(&at);
	CHECK(wxt.n == before + 1 && !strcmp(wxt.log[wxt.n - 1].t, text) && wxt.log[wxt.n - 1].st == WX_GOT,
	      "Mini -> DM-32 (%s, %s): its Text app shows \"%s\"", n == 2 ? "two parts" : "one part",
	      inv ? "air inverted" : "air as sent", wxt.n ? wxt.log[wxt.n - 1].t : "");
	CHECK(want, "  ... and it sends a receipt");
	if (!want)
		return;
	nb = dm_bits(bits, (int)sizeof bits);
	for (int inv_air = 0; inv_air < 2; inv_air++) {
		np = dm_packets(bits, nb, inv_air, back);
		if (np == 1 && TXT_Parse(back[0], &r) == TXT_REPLY && r.to_id == 0x2B && r.to_num == num) {
			TxtMsg m;
			got++;
			CHECK(TXT_Heard(&a, back[0], -80, 100, &m) == TXH_DELIVERED,
			      "  ... the receipt read %s (how %u, its id %02X): Delivered", inv_air ? "with the air inverted" : "as sent",
			      r.how, r.id);
			if (!inv_air && n == 1 && !inv)
				hex("DM-32 receipt for 2B/07, as the Mini's chip hands it over", back[0]);
			TXT_Init(&a, 0x2B, 1, 0);
			a.out_num = (uint8_t)(num - 1u);
			TXT_Send(&a, text, 0, TXT_TRIES);
		}
	}
	CHECK(got == 2, "  ... at both polarities of the air");
}

static void dm32_to_mini(const char *text)
{
	uint8_t bits[40000], back[4][TXT_LEN];
	int nb, np, at;
	uint8_t seen_ways = 0;

	CHECK(wxtext_send(text), "DM-32 -> Mini: \"%s\" queued", text);
	for (int tr = 0; tr < 4; tr++) {
		TxtLink b;
		TxtMsg m;
		TxtPkt r;
		int parts_ok = 0;
		nair = 0;
		frac = 0;
		put_level(0, FS * 4);              /* quiet: its next try comes */
		at = 0;
		if (!dm_feed(&at)) {
			CHECK(0, "  try %d: it sent nothing", tr + 1);
			return;
		}
		nb = dm_bits(bits, (int)sizeof bits);
		np = dm_packets(bits, nb, 0, back);
		TXT_Init(&b, 0x4D, 2, 0);
		for (int k = 0; k < np; k++)
			if (TXT_Parse(back[k], &r) == TXT_MSG) {
				parts_ok++;
				seen_ways |= (uint8_t)(1u << r.how);
			}
		uint8_t h = TXH_NONE;
		for (int k = 0; k < np; k++)
			h = TXT_Heard(&b, back[k], -80, 1000u * (unsigned)k, &m);
		CHECK(np >= 1 && parts_ok == np && h == TXH_MSG && !strcmp(m.text, text),
		      "  try %d (the DM-32's way %u): the Mini reads \"%s\"", tr + 1, np ? (unsigned)r.how : 99u, np ? m.text : "");
		if (tr == 0 && np == 1)
			hex("DM-32 message try 1, as the Mini's chip hands it over", back[0]);
		if (tr == 1 && np == 1)
			hex("DM-32 message try 2 (inverted), as the Mini's chip hands it over", back[0]);
		if (tr == 2 && np == 1)
			hex("DM-32 message try 3 (byte pairs swapped), as the Mini's chip hands it over", back[0]);
	}
	CHECK(seen_ways == 0x0F, "  its four tries came the four ways, and every one was read (ways seen %X)", seen_ways);
	wxtext_refused();                     /* (stop its tries) */
}

static void uv32(void)
{
	uint8_t pk[2][TXT_LEN], q[TXT_LEN];
	TxtPkt r;
	const char *texts[2] = { "HELLO UV32", "MEET AT THE NORTH TRAILHEAD AT 5:30, BRING WATER" };

	for (int t = 0; t < 2; t++)
		for (int inv = 0; inv < 2; inv++) {
			int n = TXT_BuildMsg(pk, 0x2B, (uint8_t)(0x10 + t), texts[t]), res = 0;
			t_has_last = 0;
			for (int k = 0; k < n; k++) {
				memcpy(q, pk[k], 32);
				if (inv)
					for (int i = 0; i < 32; i++)
						q[i] ^= 0xFF;
				res = uv_take(q);
			}
			CHECK(res == 100 && !strcmp(uv_text, texts[t]) && t_reply_due && t_reply_to == 0x2B && t_reply_id == 0x10u + t,
			      "Mini -> UV-32 (%s%s): t_take shows \"%s\" and owes a receipt to 2B/%02X", n == 2 ? "two parts" : "one part",
			      inv ? ", inverted: 9.2b" : "", uv_text, 0x10 + t);
		}
	/* its receipt, as t_poll and t_transmit build it */
	{
		uint8_t p[32] = { 0 };
		TxtLink a;
		TxtMsg m;
		p[1] = 0x6D;
		p[4] = 0x2B;
		p[5] = 0x11;
		uv_seal(p);
		hex("UV-32 receipt for 2B/11 (6D), as the Mini's chip hands it over", p);
		CHECK(TXT_Parse(p, &r) == TXT_REPLY && r.id == 0x6D && r.to_id == 0x2B && r.to_num == 0x11 && r.how == 0,
		      "UV-32 -> Mini: its receipt read");
		TXT_Init(&a, 0x2B, 1, 0);
		a.out_num = 0x10;
		TXT_Send(&a, "HI", 0, TXT_TRIES);
		CHECK(TXT_Heard(&a, p, -80, 10, &m) == TXH_DELIVERED, "  ... Delivered");
	}
	/* its messages, as t_send_out and t_transmit build them */
	for (int t = 0; t < 2; t++) {
		const char *s = texts[t];
		int len = (int)strlen(s), total = (len + 24) / 25;
		TxtLink b;
		TxtMsg m;
		uint8_t h = 0;
		TXT_Init(&b, 0x4D, 3, 0);
		for (int part = 0; part < total; part++) {
			uint8_t p[32] = { 0 };
			p[1] = 0x6D;
			p[2] = 0x33;
			p[3] = (uint8_t)(part << 4 | total);
			for (int i = 0; i < 25 && part * 25 + i < len; i++)
				p[4 + i] = (uint8_t)s[part * 25 + i];
			uv_seal(p);
			if (t == 0)
				hex("UV-32 message 6D/33 \"HELLO UV32\", as the Mini's chip hands it over", p);
			h = TXT_Heard(&b, p, -80, 1000u * (unsigned)part, &m);
		}
		CHECK(h == TXH_MSG && !strcmp(m.text, s), "UV-32 -> Mini: \"%s\"", m.text);
	}
	/* and a receipt of ours, as its t_take sees it */
	{
		uint8_t p[32];
		TXT_BuildReply(p, 0x2B, 0x6D, 0x33);
		t_me = 0x6D;
		t_outid = 0x33;
		t_pending = 1;
		uv_note = 0;
		uv_take(p);
		CHECK(uv_result == 3 && uv_note && !strcmp(uv_note, "Delivered"), "Mini -> UV-32: our receipt: Delivered (%s)",
		      uv_note ? uv_note : "-");
	}
}

/* ------------------------------------------------------------------------------------------- 0.2.0's packets
 * docs/AIR-020.md: the relay mark, a relay's copy, the receipt with a report, the name tag: the older radios' own code
 * shows the texts as before (nothing more, nothing less), takes the receipt, and neither shows nor answers a tag. */
static int dm_hear(uint8_t pk[][TXT_LEN], int n)          /* what the DM-32 makes of a transmission: 1: it answers */
{
	int at = 0, want;
	uint8_t bits[20000];

	mini_tx(pk, n, 0);
	want = dm_feed(&at);
	if (want)
		dm_bits(bits, (int)sizeof bits);           /* (its receipt taken off its queue) */
	return want;
}

/* the WaveX Mini 0.1.9 itself (its txt.c, taken from the repository's history by run.sh, every name with old_ in front) */
#ifdef HAVE_OLD
extern void    old_TXT_Init(void *l, uint8_t id, uint32_t seed, int16_t learned);
extern bool    old_TXT_Send(void *l, const char *t, uint32_t now, uint8_t tries);
extern uint8_t old_TXT_Heard(void *l, const uint8_t *p, int16_t dbm, uint32_t now, void *done);
extern uint8_t old_TXT_Next(void *l, uint32_t now, uint8_t pk[2][TXT_LEN], uint8_t *n);
extern uint32_t old_TXT_Due(const void *l, uint32_t now);
#endif

#ifdef HAVE_AR
extern int ar_take(const uint8_t *p);
extern const char *ar_text(void);
extern void ar_wait(uint8_t me, uint8_t id);
#endif

static void air020(void)
{
	static const char *const T[] = { "HI", "ABCDEFGHIJKLMNOPQRSTU" /* 21 */, "ABCDEFGHIJKLMNOPQRSTUVWXY" /* 25 */,
		"MEET AT THE NORTH TRAILHEAD AT 5:30, BRING WATER" /* 48 */, "MEET AT THE NORTH TRAILHEAD AT 5:30", "POS 49.05830,-72.02920" };
	uint8_t pk[2][TXT_LEN];
	uint8_t num = 0x80;

	for (unsigned t = 0; t < sizeof T / sizeof T[0]; t++)
		for (uint8_t hop = 0; hop <= 2; hop++) {
			int n = TXT_BuildMsg(pk, 0x2B, ++num, T[t]), before = wxt.n, res = 0, want;
			TXT_Mark(pk[n - 1], hop);
			want = dm_hear(pk, n);
			CHECK(wxt.n == before + 1 && !strcmp(wxt.log[wxt.n - 1].t, T[t]) && want, "DM-32: a text with mark %u: \"%s\", confirmed",
			      hop, wxt.log[wxt.n - 1].t);
			t_has_last = 0;
			for (int k = 0; k < n; k++)
				res = uv_take(pk[k]);
			CHECK(res == 100 && !strcmp(uv_text, T[t]) && t_reply_due && t_reply_id == num, "UV-32: the same: \"%s\"", uv_text);
#ifdef HAVE_OLD
			{
				static uint32_t l[1024];
				static uint8_t done[256];
				uint8_t h = 0;
				old_TXT_Init(l, 0x4D, 5, 0);
				for (int k = 0; k < n; k++)
					h = old_TXT_Heard(l, pk[k], -80, 1000u * (unsigned)k, done);
				CHECK(h == 2 && !strcmp((char *)done + 3, T[t]), "Mini 0.1.9: the same: \"%s\"", (char *)done + 3);
			}
#endif
#ifdef HAVE_AR
			res = 0;
			for (int k = 0; k < n; k++)
				res = ar_take(pk[k]);
			CHECK(res == 3 && !strcmp(ar_text(), T[t]), "AR-5RM: the same: \"%s\"", ar_text());
#endif
			/* the sender's next try, or the other of original and copy: the same text to them, not a second one */
			TXT_BuildMsg(pk, 0x2B, num, T[t]);
			TXT_Mark(pk[n - 1], (uint8_t)((hop + 1) % 3));
			before = wxt.n;
			dm_hear(pk, n);
			CHECK(wxt.n == before, "DM-32: its other copy: nothing new shown");
			for (int k = 0; k < n; k++)
				res = uv_take(pk[k]);
			CHECK(res == 0, "UV-32: its other copy: nothing new shown");
#ifdef HAVE_AR
			for (int k = 0; k < n; k++)
				res = ar_take(pk[k]);
			CHECK(!(res & 1), "AR-5RM: its other copy: nothing new shown");
#endif
		}

	/* the name tag */
	{
		int before = wxt.n, bad = (int)wxt.bad, want;
		uint32_t nbad = t_nbad;
		TXT_BuildTag(pk[0], 0x2B, "ALEX", "N0CALL");
		want = dm_hear(pk, 1);
		CHECK(wxt.n == before && (int)wxt.bad == bad && !want, "DM-32: a name tag: nothing shown, nothing sent, not a bad packet");
		CHECK(uv_take(pk[0]) == 0 && !t_reply_due && t_nbad == nbad, "UV-32: a name tag: the same");
#ifdef HAVE_AR
		CHECK(ar_take(pk[0]) == 0, "AR-5RM: a name tag: nothing shown, nothing sent");
#endif
#ifdef HAVE_OLD
		{
			static uint32_t l[1024];
			static uint8_t done[256];
			old_TXT_Init(l, 0x4D, 5, 0);
			CHECK(old_TXT_Heard(l, pk[0], -80, 0, done) == 1 && old_TXT_Due(l, 0) == 0xFFFFFFFFu, "Mini 0.1.9: a name tag: nothing shown or sent");
		}
#endif
	}

	/* a receipt with a report, straight and as a relay passes it back */
	for (int relayed = 0; relayed < 2; relayed++) {
		TxtRpt r = { -83, 1, 0, "N0CALL" };
		uint8_t bits[40000], back[4][TXT_LEN], p[TXT_LEN];
		TxtPkt k;
		int at = 0, np;
		wxtext_send("REPORT PLEASE");
		nair = 0;
		frac = 0;
		put_level(0, FS * 4);
		np = dm_feed(&at) ? dm_packets(bits, dm_bits(bits, (int)sizeof bits), 0, back) : 0;
		if (np != 1 || TXT_Parse(back[0], &k) != TXT_MSG) {
			CHECK(0, "the DM-32's text");
			continue;
		}
		TXT_BuildReport(pk[0], 0x4D, k.id, k.num, &r);
		if (relayed)
			TXT_Mark(pk[0], 1);
		dm_hear(pk, 1);
		CHECK(wxt.log[wxt.n - 1].st == WX_OK, "DM-32: our receipt with a report%s: Delivered", relayed ? ", through a relay" : "");
		TXT_BuildReport(p, 0x4D, 0x6D, 0x33, &r);
		if (relayed)
			TXT_Mark(p, 2);
		t_me = 0x6D;
		t_outid = 0x33;
		t_pending = 1;
		uv_note = 0;
		uv_take(p);
		CHECK(uv_result == 3 && uv_note && !strcmp(uv_note, "Delivered"), "UV-32: the same: Delivered");
#ifdef HAVE_AR
		ar_wait(0x6D, 0x33);
		CHECK(ar_take(p) == 4, "AR-5RM: the same: Delivered");
#endif
	}
}

int main(void)
{
	wxtext_init(0x41);
	dm32_to_mini("FROM A DM32");          /* first: before it has heard a WaveX radio its tries step through the ways */
	for (int inv = 0; inv < 2; inv++) {
		mini_to_dm32("HELLO DM32", inv);
		mini_to_dm32("MEET AT THE NORTH TRAILHEAD AT 5:30, BRING WATER", inv);
	}
	uv32();
	air020();
	printf("TEXT with the DM-32 1.7, UV-32 9.2b"
#ifdef HAVE_AR
	       ", AR-5RM"
#endif
#ifdef HAVE_OLD
	       ", Mini 0.1.9"
#endif
	       " code: %d checks, %d failed\n", checks, fails);
	return fails != 0;
}
