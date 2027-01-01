/* WaveX Mini / wavexradio.com: host tests for the signalling apps' logic: MDC-1200 (mdc1200.c), the rules for what
 * they send (sigtx.c) and the settings record (sigset.c). The MDC vectors are what tests/sig_wire.py builds from the format's public description (a second
 * implementation, written for the tests): `python3 -I tests/sig_wire.py` prints them. */
#include <stdio.h>
#include <string.h>
#include "wavex/mdc1200.h"
#include "wavex/sig.h"
#include "wavex/sigtx.h"
#include "wavex/ax25.h"
#include "wavex/aprs.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ------------------------------------------------------------------------------------------- MDC-1200 */
/* tests/sig_wire.py: the bytes the chip hands over after the sync (its FFSK 1200/1800 mode, 1200 Hz = 1) */
static const uint8_t PTT_1234[14] = {   /* op 01, arg 80, unit 1234 */
	0xB6, 0x21, 0xC0, 0xC6, 0xFA, 0x2A, 0x4C, 0xF9, 0xFF, 0xED, 0xEB, 0x0C, 0xC5, 0x33 };
static const uint8_t EMERG_0423[14] = { /* op 00, arg 80, unit 0423 */
	0x7A, 0xE3, 0x43, 0xCC, 0xF9, 0xE4, 0xE1, 0xCE, 0x51, 0xD0, 0x76, 0xEE, 0xF9, 0xEE };
static const uint8_t CALL_1701_1400[28] = {   /* op 35, arg 89, unit 1400; then 83 0D, the caller 1701 */
	0xBA, 0x13, 0x2A, 0xD2, 0x3C, 0xB5, 0x7A, 0x83, 0xE3, 0xD9, 0xBA, 0xE1, 0xC9, 0xC5,
	0x5F, 0x13, 0xD9, 0x7E, 0xC9, 0x62, 0x37, 0x3A, 0xA0, 0x8A, 0x76, 0x06, 0xCF, 0x96 };

static void flip(uint8_t *r, unsigned bit) { r[bit / 8u] ^= (uint8_t)(0x80u >> (bit % 8u)); }

static void mdc(void)
{
	MdcBlock b, b2;
	uint8_t r[14], k;
	int good, wrong;

	CHECK(MDC_Crc((const uint8_t *)"123456789", 9) == (0x2189 ^ 0xFFFF), "the CRC: KERMIT's check value inverted (%04X)",
	      MDC_Crc((const uint8_t *)"123456789", 9));
	CHECK(MDC_SYNC_HI == 0x7240 && MDC_SYNC_LO == 0x99A7, "the sync's last 32 bits as tones (sig_wire.py: 724099A7)");

	CHECK(MDC_Block(PTT_1234, MDC_SYNC_LAST, false, &b) && b.op == 0x01 && b.arg == 0x80 && b.unit == 0x1234 && !b.fixed,
	      "PTT ID 1234 decoded (op %02X arg %02X unit %04X fixed %u)", b.op, b.arg, b.unit, b.fixed);
	CHECK(MDC_Block(EMERG_0423, MDC_SYNC_LAST, false, &b) && b.op == 0x00 && b.unit == 0x0423, "emergency 0423 decoded");
	CHECK(MDC_Block(CALL_1701_1400, MDC_SYNC_LAST, false, &b) && b.op == 0x35 && b.arg == 0x89 && b.unit == 0x1400
	      && MDC_TwoBlocks(b.op), "a call's first block: 35 89 to 1400, two blocks");
	CHECK(MDC_Block(CALL_1701_1400 + 14, b.last, false, &b2) && b2.ex[0] == 0x83 && b2.ex[1] == 0x0D && b2.unit == 0x1701,
	      "its second block, from the first block's last bit: 83 0D, the caller 1701");
	CHECK(!MDC_Block(CALL_1701_1400 + 14, (uint8_t)(b.last ^ 1u), false, &b2), "the second block with the wrong bit before: refused");
	CHECK(!MDC_Block(PTT_1234, 0, false, &b), "the wrong bit before the block: everything inverted, refused by the CRC");

	/* the tones the other way round (the chip's mapping reversed): decoded with inv, refused without */
	for (int i = 0; i < 14; i++)
		r[i] = (uint8_t)~PTT_1234[i];
	CHECK(MDC_Block(r, MDC_SYNC_LAST, true, &b) && b.unit == 0x1234, "inverted tones decoded with inv");
	CHECK(!MDC_Block(r, MDC_SYNC_LAST, false, &b), "inverted tones refused without inv");

	/* one data bit wrong, anywhere in the block (two neighbouring tones: the precoding): always put right */
	good = 0;
	for (unsigned i = 0; i < 112u; i++) {
		memcpy(r, PTT_1234, 14);
		flip(r, i);
		if (i < 111u)
			flip(r, i + 1u);
		if (MDC_Block(r, MDC_SYNC_LAST, false, &b) && b.unit == 0x1234 && b.op == 0x01 && b.arg == 0x80)
			good++;
	}
	CHECK(good == 112, "every single data-bit error put right (%d of 112)", good);
	/* two data bits wrong, every pair: put right, never a wrong ID */
	good = wrong = 0;
	for (unsigned i = 0; i < 112u; i++)
		for (unsigned j = i + 1u; j < 112u; j++) {
			memcpy(r, PTT_1234, 14);
			flip(r, i);
			if (i < 111u)
				flip(r, i + 1u);
			flip(r, j);
			if (j < 111u)
				flip(r, j + 1u);
			if (MDC_Block(r, MDC_SYNC_LAST, false, &b)) {
				if (b.unit == 0x1234 && b.op == 0x01 && b.arg == 0x80)
					good++;
				else
					wrong++;
			}
		}
	CHECK(good == 112 * 111 / 2 && !wrong, "every double data-bit error put right (%d of %d), no wrong ID (%d)", good,
	      112 * 111 / 2, wrong);
	/* one tone wrong: the bits after it all inverted (the precoding); refused, never a wrong ID */
	good = wrong = 0;
	for (unsigned i = 0; i < 112u; i++) {
		memcpy(r, PTT_1234, 14);
		flip(r, i);
		if (MDC_Block(r, MDC_SYNC_LAST, false, &b)) {
			if (b.unit == 0x1234)
				good++;
			else
				wrong++;
		}
	}
	CHECK(!wrong, "a single tone error: refused or right, never a wrong ID (%d right, %d wrong)", good, wrong);
	/* noise: random blocks are refused (the CRC; 16 bits, so about one in 65536 could pass) */
	{
		uint32_t x = 12345u;
		int pass = 0;
		for (int n = 0; n < 20000; n++) {
			for (int i = 0; i < 14; i++) {
				x = x * 1103515245u + 12345u;
				r[i] = (uint8_t)(x >> 16);
			}
			pass += MDC_Block(r, (uint8_t)(n & 1), false, &b);
		}
		CHECK(pass <= 3, "random blocks: %d of 20000 pass the CRC (expect about 0.3)", pass);
	}

	/* the names */
	CHECK(!strcmp(MDC_What(0x01, 0x80, &k), "PTT ID") && k == MDC_K_ID, "op 01: PTT ID");
	CHECK(!strcmp(MDC_What(0x00, 0x80, &k), "EMERGENCY") && k == MDC_K_EMERG, "op 00: emergency");
	CHECK(!strcmp(MDC_What(0x20, 0x00, &k), "Emergency ack") && k == MDC_K_ACK, "op 20: its ack");
	CHECK(!strcmp(MDC_What(0x63, 0x85, &k), "Radio check") && !strcmp(MDC_What(0x03, 0, &k), "Check ack"), "radio check, ack");
	CHECK(!strcmp(MDC_What(0x2B, 0x0C, &k), "Revive") && !strcmp(MDC_What(0x2B, 0x00, &k), "Stun"), "stun, revive");
	CHECK(!strcmp(MDC_What(0x35, 0x89, &k), "Call") && k == MDC_K_CALL, "op 35: a call");
	CHECK(MDC_What(0x5A, 0x12, &k) == 0 && k == MDC_K_OTHER, "an op not in the lists: shown as its number");
}

static void mdc_log(void)
{
	MdcLog l;
	MdcHeard h;

	memset(&h, 0, sizeof h);
	MDC_LogClear(&l);
	h.unit = 0x1234; h.op = 0x01; h.arg = 0x80; h.ms = 1000; h.dbm = -80;
	MDC_LogAdd(&l, &h);
	h.unit = 0x0423; h.op = 0x00; h.ms = 2000;
	MDC_LogAdd(&l, &h);
	CHECK(l.n == 2 && l.e[0].unit == 0x0423 && l.e[1].unit == 0x1234 && l.e[0].n == 1, "two units, newest first");
	h.unit = 0x1234; h.op = 0x01; h.arg = 0x80; h.ms = 9000; h.dbm = -70;
	MDC_LogAdd(&l, &h);
	CHECK(l.n == 2 && l.e[0].unit == 0x1234 && l.e[0].n == 2 && l.e[0].ms == 9000 && l.e[0].dbm == -70,
	      "the same unit and op again: counted on its line, which comes to the top with the new time and level");
	h.arg = 0x00;
	MDC_LogAdd(&l, &h);
	CHECK(l.n == 3 && l.e[0].n == 1, "the same unit with another arg: its own line");
	for (unsigned i = 0; i < 20u; i++) {
		h.unit = (uint16_t)(0x2000u + i);
		h.ms = 10000u + i;
		MDC_LogAdd(&l, &h);
	}
	CHECK(l.n == MDC_LOG_N && l.e[0].unit == 0x2013 && l.e[MDC_LOG_N - 1].unit == 0x2000 + 20 - MDC_LOG_N,
	      "full: the oldest go (%u lines, newest %04X, oldest %04X)", l.n, l.e[0].unit, l.e[MDC_LOG_N - 1].unit);
	for (int i = 0; i < 120; i++)
		MDC_LogAdd(&l, &h);
	CHECK(l.e[0].n == 99, "the count stops at 99 (%u)", l.e[0].n);
}

/* ------------------------------------------------------------------------------------------- what may be sent */
static SigTxIn tx_ok(uint32_t f)
{
	SigTxIn in;
	memset(&in, 0, sizeof in);
	in.f = f;
	in.armed = true;
	in.ms = 500;
	in.tot = 180000;
	return in;
}

/* DTMF (sig_dtmf.c): the transmission's length, and the time-out rule on it */
static void dtmf_rules(void)
{
	SigTxIn in;

	CHECK(SIGTX_DtmfMs(4) == 1300u && SIGTX_DtmfMs(1) == 700u && SIGTX_DtmfMs(SIGTX_DTMF_MAX) == 3700u,
	      "DTMF: 300 ms + 200 ms a digit + 200 ms: 4 digits 1.3 s, 16 digits 3.7 s");
	memset(&in, 0, sizeof in);
	in.f = 14652000;
	in.armed = true;
	in.tot = 3000;
	in.ms = SIGTX_DtmfMs(16);
	CHECK(in.ms > in.tot && SIGTX_Common(&in) && !strcmp(SIGTX_Common(&in), "Longer than TX time-out"),
	      "DTMF: 16 digits refused under a 3 s time-out");
	in.ms = SIGTX_DtmfMs(12);
	CHECK(in.ms == 2900u && !SIGTX_Common(&in), "DTMF: 12 digits (2.9 s) let through");
	in.ms = SIGTX_DtmfMs(13);
	CHECK(SIGTX_Common(&in) != 0, "DTMF: 13 digits (3.1 s) not");
}

static void rules(void)
{
	static const uint32_t HAM[] = { 14400625, 14652000, 14760000, 14799375, 42500000, 44000000, 44600625, 44900000 };
	static const struct { uint32_t f; const char *why; } NO[] = {
		{ 46256250, "Not on GMRS" }, { 46267500, "Not on GMRS" }, { 46755000, "Not on GMRS" }, { 46772500, "Not on GMRS" },
		{ 15182000, "Ham bands only" }, { 2718500, "Ham bands only" }, { 16255000, "Ham bands only" },
		{ 44612500 + 1000000, "Ham bands only" }, { 13600000, "Ham bands only" }, { 0, "Receive only" },
	};
	SigTxIn in;

	for (unsigned i = 0; i < sizeof HAM / sizeof HAM[0]; i++) {
		in = tx_ok(HAM[i]);
		CHECK(!SIGTX_Common(&in), "%u: allowed", (unsigned)HAM[i]);
	}
	for (unsigned i = 0; i < sizeof NO / sizeof NO[0]; i++) {
		const char *w;
		in = tx_ok(NO[i].f);
		w = SIGTX_Common(&in);
		CHECK(w && !strcmp(w, NO[i].why), "%u: \"%s\" (got \"%s\")", (unsigned)NO[i].f, NO[i].why, w ? w : "allowed");
	}
	/* 1.25 m is a ham band, but the gate has no path there: the gate's reason */
	in = tx_ok(22350000);
	in.gate = "No TX path";
	CHECK(SIGTX_Common(&in) && !strcmp(SIGTX_Common(&in), "No TX path"), "223.500: the gate's own reason");
	/* PTT's refusals first, in order */
	in = tx_ok(14652000); in.armed = false; in.cable = true; in.busy_tx = true; in.flat = true; in.busy = true;
	CHECK(!strcmp(SIGTX_Common(&in), "Starting up"), "not armed yet: Starting up");
	in.armed = true;
	CHECK(!strcmp(SIGTX_Common(&in), "Cable busy: no TX"), "then the cable");
	in.cable = false;
	CHECK(!strcmp(SIGTX_Common(&in), "Already sending"), "then something else sending");
	in.busy_tx = false;
	CHECK(!strcmp(SIGTX_Common(&in), "Battery low: no TX"), "then the battery");
	in.flat = false;
	CHECK(!strcmp(SIGTX_Common(&in), "Channel busy"), "then busy lock (on, the channel busy)");
	in.busy = false;
	in.gate = "Listen only";
	CHECK(!strcmp(SIGTX_Common(&in), "Listen only"), "the TX range Listen only: refused");
	in.gate = 0;
	CHECK(!SIGTX_Common(&in), "all clear: allowed");
	in.ms = 3000; in.tot = 2000;
	CHECK(SIGTX_Common(&in) && !strcmp(SIGTX_Common(&in), "Longer than TX time-out"), "longer than the time-out: refused");
}

/* ------------------------------------------------------------------------------------------- the settings record */
static void record(void)
{
	SigSet a, b;
	uint8_t r[SIG_REC];

	SIG_Defaults(&a);
	CHECK(!a.mdc_inv, "defaults: MDC data not inverted");
	a.mdc_inv = 1;
	SIG_Pack(r, &a);
	CHECK(r[0] == 'W' && r[1] == 'S', "the record starts WS");
	CHECK(SIG_Unpack(r, &b) && b.mdc_inv == 1, "packed and unpacked: the same");
	r[3] ^= 0x40;
	CHECK(!SIG_Unpack(r, &b), "a changed byte: refused (the CRC)");
	memset(r, 0xFF, sizeof r);
	CHECK(!SIG_Unpack(r, &b), "blank: not a record");
	memset(r, 0, sizeof r);
	r[0] = 'W'; r[1] = 'T';
	CHECK(!SIG_Unpack(r, &b), "TEXT's record (WT): not ours");
	/* (0.1.3) APRS's settings */
	SIG_Defaults(&a);
	CHECK(a.aprs_ssid == 7 && !a.aprs_every && !a.aprs_ack && !a.aprs_pos, "APRS defaults: SSID 7, no beacon, no auto ack");
	a.aprs_ssid = 9; a.aprs_sym = 3; a.aprs_pos = 1; a.aprs_lat = -3386880; a.aprs_lon = 15120930;
	a.aprs_every = 2; a.aprs_band = 2; a.aprs_path = 1; a.aprs_ack = 1;
	strcpy(a.aprs_cmt, "WAVEX MINI TEST 0123456789 ABCDE");	/* (0.1.4: 32 characters, the most: it was one over) */
	a.aprs_modem = 1;
	SIG_Pack(r, &a);
	CHECK(SIG_Unpack(r, &b) && b.aprs_ssid == 9 && b.aprs_sym == 3 && b.aprs_pos && b.aprs_lat == -3386880
	      && b.aprs_lon == 15120930 && b.aprs_every == 2 && b.aprs_band == 2 && b.aprs_path == 1 && b.aprs_ack
	      && !strcmp(b.aprs_cmt, a.aprs_cmt) && b.aprs_modem == 1, "APRS settings packed and unpacked: the same");
	CHECK(!a.aprs_modem == 0 && (SIG_Defaults(&b), b.aprs_modem == 0), "0.1.4: the receive modem is 1200/2400 by default");
	{	/* a 0.1.3 record has FF at 53: the default modem */
		uint8_t q[SIG_REC]; SigSet c; uint16_t k = 0;
		SIG_Pack(q, &a); q[53] = 0xFF;
		for (unsigned i = 0; i < SIG_REC - 2u; i++) { k ^= (uint16_t)(q[i] << 8); for (int j = 0; j < 8; j++) k = (uint16_t)(k & 0x8000u ? (unsigned)k << 1 ^ 0x1021u : (unsigned)k << 1); }
		q[SIG_REC - 2u] = (uint8_t)k; q[SIG_REC - 1u] = (uint8_t)(k >> 8);
		CHECK(SIG_Unpack(q, &c) && c.aprs_modem == 0 && c.aprs_ssid == 9, "0.1.4: a 0.1.3 record (FF at 53) reads with the default modem");
	}
	for (unsigned m = 0; m < 4u; m++) {	/* 1.0.4: four set-ups */
		SigSet d = a, c;
		d.aprs_modem = (uint8_t)m;
		SIG_Pack(r, &d);
		CHECK(SIG_Unpack(r, &c) && c.aprs_modem == m && r[53] == (m ? m + 1u : 0u), "1.0.4: the four modem set-ups packed and unpacked");
	}
	{	/* 0.1.7: the modem is asked again: what 0.1.4-0.1.6 kept (1) is the default now */
		uint8_t q[SIG_REC]; SigSet c, d = a; uint16_t k = 0;
		d.aprs_modem = 1;
		SIG_Pack(q, &d); q[53] = 1;
		for (unsigned i = 0; i < SIG_REC - 2u; i++) { k ^= (uint16_t)(q[i] << 8); for (int j = 0; j < 8; j++) k = (uint16_t)(k & 0x8000u ? (unsigned)k << 1 ^ 0x1021u : (unsigned)k << 1); }
		q[SIG_REC - 2u] = (uint8_t)k; q[SIG_REC - 1u] = (uint8_t)(k >> 8);
		CHECK(SIG_Unpack(q, &c) && c.aprs_modem == 0, "0.1.7: 0.1.6's modem choice reads as the default");
	}
	{	/* 0.1.7: two samples a bit from any point of a packet, with the sender's clock off and each bit's edges smeared:
		 * one of the two streams has the frame, whatever the phase */
		static AxRx rr[2]; uint8_t f[AX_MAX]; static uint8_t tn[3000]; AxAddr ad[2]; AxTx tx; int b, all = 1; uint16_t n, nt = 0;
		AX_ParseCall("APZWXM", &ad[0]); AX_ParseCall("N0CALL-7", &ad[1]);
		n = AX_Build(f, sizeof f, ad, 2, ":N0CALL   :two samples a bit, any phase{1");
		AX_TxStart(&tx, f, n, 20, 3);
		while ((b = AX_TxNext(&tx)) >= 0) tn[nt++] = (uint8_t)b;
		for (int ph = 0; ph < 20; ph++)
			for (int ppm = -100; ppm <= 100; ppm += 100) {
				int got = 0, p = 0; double at = 30 + ph * 0.05;
				AX_RxFree(&rr[0]); AX_RxFree(&rr[1]);
				for (; at < nt; at += 0.5 * (1 + ppm / 1e6), p ^= 1) {
					int i = (int)at; double fr = at - i;
					uint8_t s = tn[i];
					if (fr < 0.17 || fr > 0.83) s = (uint8_t)((unsigned)(at * 7919) & 1u);      /* near an edge: anything */
					if (AX_RxTone(&rr[p], s) == n - 2u && !memcmp(rr[p].buf, f, n - 2u)) got = 1;
				}
				all &= got;
			}
		CHECK(all, "0.1.7: the frame read at every sampling phase, sender's clock +-100 ppm");
	}
	{	/* 0.1.5: a typed frequency and the longer beacon list; a 0.1.4 record's 10/20/30 minutes read the same */
		uint8_t q[SIG_REC]; SigSet c, d = a; uint16_t k = 0;
		d.aprs_band = 9; d.aprs_cfreq = 14460000u; d.aprs_every = 7;
		SIG_Pack(q, &d);
		CHECK(SIG_Unpack(q, &c) && c.aprs_band == 9 && c.aprs_cfreq == 14460000u && c.aprs_every == 7,
		      "0.1.5: Custom 144.600 and every 60 min kept");
		d.aprs_every = 5;                   /* 20 min */
		SIG_Pack(q, &d); q[58] = 0xFF; q[54] = q[55] = q[56] = q[57] = 0xFF;
		for (unsigned i = 0; i < SIG_REC - 2u; i++) { k ^= (uint16_t)(q[i] << 8); for (int j = 0; j < 8; j++) k = (uint16_t)(k & 0x8000u ? (unsigned)k << 1 ^ 0x1021u : (unsigned)k << 1); }
		q[SIG_REC - 2u] = (uint8_t)k; q[SIG_REC - 1u] = (uint8_t)(k >> 8);
		CHECK(SIG_Unpack(q, &c) && c.aprs_every == 5 && c.aprs_band == 0 && c.aprs_cfreq == 0,
		      "0.1.5: a 0.1.4 record: 20 min still 20 min; band 9 with no typed frequency reads as the first");
	}
	r[2] = 1;
	{
		uint16_t c = 0;
		for (unsigned i = 0; i < SIG_REC - 2u; i++) {
			c ^= (uint16_t)(r[i] << 8);
			for (int k = 0; k < 8; k++)
				c = (uint16_t)(c & 0x8000u ? (unsigned)c << 1 ^ 0x1021u : (unsigned)c << 1);
		}
		r[SIG_REC - 2u] = (uint8_t)c;
		r[SIG_REC - 1u] = (uint8_t)(c >> 8);
	}
	CHECK(SIG_Unpack(r, &b) && b.aprs_ssid == 7 && !b.aprs_pos, "a layout 1 record (before APRS): APRS's defaults");
}

int main(void)
{
	mdc();
	mdc_log();
	rules();
	dtmf_rules();
	record();
	printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "ok", checks, fails);
	return fails != 0;
}
