/* WaveX Mini / wavexradio.com: SIGNALS, what the FM decoders heard on the shown side's channel, on one screen, as the
 * WaveX DM-32's Signals app shows it: the DTMF digits (the radio chip's DTMF decoder) and the MDC-1200 caller IDs (the
 * chip's FSK modem and our decoder, mdc1200.h). Our own code. Receive only: nothing here transmits.
 *
 * The receiver stays on the shown side (its own tone squelch for the speaker, as on home: the channel is heard as
 * usual); dual watch and scanning pause.
 * DTMF: the chip's decoder (REG_24 as the radio's own DTMF receive set-up, its interrupt in REG_3F) hands over one
 * digit at a time; the digits make a string until 2 s pass without one, then the next digit starts a new string. The
 * card shows the newest string (its end if it is long) with its level and age, and the one before it.
 * MDC-1200: the chip's FSK modem in its FFSK 1200/1800 mode listens for the MDC sync's last 32 bits (sig.c has the
 * modem: TEXT lets it go first and gets it back after); after the sync the chip hands over the block's 112 bits, with
 * "almost full" at 7 words so the whole block is read in one go, and the screen waits while a burst comes in
 * (SIG_Hold). A block is decoded as the chip gave it and, if its CRC fails, with the tones the other way round and each
 * word's two bytes the other way round (the way that worked is kept for a second block). Ops 0x35 and 0x55 have a
 * second block straight after (the caller's ID). Every good one goes on the list, newest first: the unit (four hex
 * digits, as radios show them), what it was, the level, how long ago, how many times.
 * Keys: up / down move the MDC list, 0 clears both, # inverts the chip's FSK data (REG_59 bit 10; kept) for a radio on
 * which no ID is ever heard. */
#include "wavex/sig.h"
#include "driver/bk4819.h"
#include "driver/keyboard.h"
#include "driver/system.h"
#include "variant.h"

#define DT_N   4u                        /* DTMF strings kept */
#define DT_LEN 20u                       /* digits a string */
#define DT_GAP 2000u                     /* ms without a digit: the next one starts a new string */

typedef struct {
	MdcLog   log;
	uint16_t good, bad, syncs;
	uint8_t  how;                    /* how the last good burst came: 1 inverted, 2 bytes swapped */
	uint8_t  dt_n;                   /* DTMF strings (newest first) */
	char     dt[DT_N][DT_LEN + 1u];
	uint32_t dt_ms[DT_N];            /* the string's last digit */
	int8_t   dt_dbm[DT_N];
	uint16_t dt_digits;              /* digits heard since the list was cleared */
	uint8_t  dt_last;                /* the last digit's code, 0-15 */
} SgMem;

static SgMem   *s_m;
static uint8_t  s_top;
static bool     s_rx, s_ready, s_wait, s_dt_on;
static uint8_t  s_got, s_need, s_how;
static uint8_t  s_raw[2u * MDC_RAW_LEN];
static uint32_t s_t;
static int8_t   s_dbm;
static uint16_t s_r24;                  /* REG_24 as it was, put back on leaving */
static MdcBlock s_first;

#define ROWS  2
#define ROW_H 21
#define WORDS (MDC_RAW_LEN / 2u)        /* "almost full" at a block's 7 words */
#define DT_Y  29                        /* the DTMF card */
#define DT_H  31
#define MD_Y  (DT_Y + DT_H + 3)         /* the MDC card */

static const char DT_KEYS[16] = { '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'A', 'B', 'C', 'D', '*', '#' };

/* the modem's values: REG_58 0x3FC3 (FFSK 1200/1800 both ways, RX gain 3, bits 7-6 3) with tone 1 set beside the
 * 1200 bit/s word is how TA1JS's open UV-K5 firmware receives with this chip (the values as Open UV-5R Mini's RE-NOTES
 * give them; no code); the sync and lengths are MDC's */
static SigModem modem(void)
{
	SigModem m;

	m.r58 = 0x3FC3;      /* FFSK 1200/1800 transmit and receive, RX gain 3, bits 7-6 3, FFSK 1200/1800 bandwidth, on */
	m.r5a = MDC_SYNC_HI;
	m.r5b = MDC_SYNC_LO;
	m.r5c = 0x5625;      /* the chip's own CRC off */
	m.r5d = 0x1E00;      /* 30 bytes: room for two blocks */
	m.r5e = (uint16_t)(64u << 3 | WORDS);
	m.r70 = 0x80E0;      /* tone 2 (the modem) on with its gain 96; tone 1 on at gain 0 for the second tone's word */
	m.r71 = BK4819_ToneWord(1800);
	m.r72 = BK4819_ToneWord(1200);   /* 1200 bit/s */
	m.r59 = (uint16_t)(0x0008u | (gSig.mdc_inv ? 0x0400u : 0u));   /* a 32-bit sync; the data inverted if set */
	return m;
}

/* the DTMF decoder on beside the modem: REG_24 as the radio's own DTMF receive set-up, its interrupt (REG_3F bit 11)
 * added to the others; set again if a receive set-up wrote over it */
static void dtmf_on(void)
{
	if (!s_dt_on) {
		s_r24 = BK4819_ReadRegister(BK4819_REG_24);
		BK4819_TakeFlags(0x0800u);
		s_dt_on = true;
	}
	if (BK4819_ReadRegister(BK4819_REG_24) != gVariantRf.dtmf_rx)
		BK4819_WriteRegister(BK4819_REG_24, gVariantRf.dtmf_rx);
	if (!(BK4819_ReadRegister(BK4819_REG_3F) & 0x0800u))
		BK4819_WriteRegister(BK4819_REG_3F, (uint16_t)(BK4819_ReadRegister(BK4819_REG_3F) | 0x0800u));
}

static void dtmf_off(void)
{
	if (!s_dt_on)
		return;
	BK4819_WriteRegister(BK4819_REG_24, s_r24);
	BK4819_WriteRegister(BK4819_REG_3F, (uint16_t)(BK4819_ReadRegister(BK4819_REG_3F) & ~0x0800u));
	BK4819_TakeFlags(0x0800u);
	s_dt_on = false;
}

static void sg_open(void)
{
	s_m = (SgMem *)SIG_Mem(SIG_OWN_SIGNALS, sizeof(SgMem));
	s_top = 0;
	s_rx = s_ready = s_dt_on = false;
	s_got = 0;
}

static void sg_close(void)
{
	s_rx = false;
	dtmf_off();                          /* sig.c then puts the modem back and retunes */
}

static void burst_end(void)
{
	s_rx = false;
	s_got = 0;
	SIG_ModemRestart();
}

/* a block as it came, then inverted, then with each word's bytes swapped, then both; *how says which worked */
static bool block(const uint8_t *raw, uint8_t prev, uint8_t try_how, uint8_t *how, MdcBlock *b)
{
	uint8_t sw[MDC_RAW_LEN];

	for (uint8_t h = 0; h < 4u; h++) {
		const uint8_t *p = raw;
		if (try_how != 0xFFu && h != try_how)
			continue;
		if (h & 2u) {
			for (unsigned i = 0; i < MDC_RAW_LEN; i += 2u) {
				sw[i] = raw[i + 1u];
				sw[i + 1u] = raw[i];
			}
			p = sw;
		}
		if (MDC_Block(p, prev, (h & 1u) != 0, b)) {
			*how = h;
			return true;
		}
	}
	return false;
}

static void heard(const MdcBlock *a, const MdcBlock *b2)
{
	MdcHeard h;

	h.unit = a->unit;
	h.op = a->op;
	h.arg = a->arg;
	h.two = b2 != 0;
	h.from = b2 ? b2->unit : 0;
	MDC_What(a->op, a->arg, &h.kind);
	h.dbm = s_dbm;
	h.ms = SYSTEM_Ms();
	h.n = 1;
	MDC_LogAdd(&s_m->log, &h);
	s_m->good++;
	s_m->how = s_how;
	s_top = 0;
}

static void got_words(uint8_t n, uint32_t now)
{
	while (n-- && s_got + 2u <= s_need) {
		uint16_t w = SIG_ModemWord();
		s_raw[s_got++] = (uint8_t)(w >> 8);   /* the first byte heard is in the high half */
		s_raw[s_got++] = (uint8_t)w;
		s_t = now;
	}
}

static int8_t dbm_now(void)
{
	return (int8_t)((int)BK4819_GetRSSI() / 2 - 160);
}

/* a DTMF digit: on the newest string, or a new string after DT_GAP */
static void dtmf_digit(uint8_t code, uint32_t now)
{
	SgMem *m = s_m;
	unsigned n;

	if (!m->dt_n || now - m->dt_ms[0] >= DT_GAP) {
		for (unsigned i = DT_N - 1u; i; i--) {
			wx_strcpy(m->dt[i], m->dt[i - 1u], DT_LEN + 1u);
			m->dt_ms[i] = m->dt_ms[i - 1u];
			m->dt_dbm[i] = m->dt_dbm[i - 1u];
		}
		m->dt[0][0] = 0;
		m->dt_dbm[0] = dbm_now();
		if (m->dt_n < DT_N)
			m->dt_n++;
	}
	n = wx_strlen(m->dt[0]);
	if (n >= DT_LEN) {                   /* a long one: its newest digits kept */
		for (unsigned i = 0; i + 1u < DT_LEN; i++)
			m->dt[0][i] = m->dt[0][i + 1u];
		n = DT_LEN - 1u;
	}
	m->dt[0][n] = DT_KEYS[code & 15u];
	m->dt[0][n + 1u] = 0;
	m->dt_ms[0] = now;
	m->dt_last = (uint8_t)(code & 15u);
	m->dt_digits++;
}

static void sg_tick(void)
{
	uint32_t now = SYSTEM_Ms();
	SigModem m = modem();
	uint16_t f;
	int d;

	s_wait = !SIG_ModemOn(&m);
	s_ready = !s_wait;
	if (s_wait) {
		s_rx = false;
		return;
	}
	dtmf_on();
	while ((d = BK4819_DtmfTake()) >= 0)
		dtmf_digit((uint8_t)d, now);
	f = SIG_ModemFlags();
	if (f & BK4819_INT_FSK_SYNC || ((f & BK4819_INT_FSK_FULL) && !s_rx)) {
		s_rx = true;
		s_got = 0;
		s_need = MDC_RAW_LEN;
		s_t = now;
		s_dbm = dbm_now();
		s_m->syncs++;
	}
	if (!s_rx)
		return;
	if (f & BK4819_INT_FSK_FULL)
		got_words(WORDS, now);
	if (f & BK4819_INT_FSK_RX_DONE)
		got_words(MDC_RAW_LEN, now);   /* what is left in the FIFO */
	if (s_got >= s_need) {
		if (s_need == MDC_RAW_LEN) {
			if (!block(s_raw, MDC_SYNC_LAST, 0xFF, &s_how, &s_first)) {
				s_m->bad++;
				burst_end();
				return;
			}
			if (MDC_TwoBlocks(s_first.op)) {   /* the caller's block follows: 7 more words */
				s_need = 2u * MDC_RAW_LEN;
				return;
			}
			heard(&s_first, 0);
		} else {
			MdcBlock b2;
			uint8_t how;
			if (block(s_raw + MDC_RAW_LEN, s_first.last, s_how, &how, &b2))
				heard(&s_first, &b2);
			else
				heard(&s_first, 0);            /* the call, its caller unknown */
		}
		burst_end();
	} else if (now - s_t >= 400u) {            /* a burst cut short */
		s_m->bad++;
		burst_end();
	}
}

static bool sg_hold(void)
{
	return s_rx;
}

static uint16_t kind_col(uint8_t k)
{
	switch (k) {
	case MDC_K_ID:     return C_TEXT;
	case MDC_K_EMERG:  return C_RED;
	case MDC_K_ACK:    return C_TEAL;
	case MDC_K_CALL:   return C_PURPLE;
	case MDC_K_STATUS: return C_ORANGE;
	default:           return C_DIM;
	}
}

static void row(const MdcHeard *e, int y)
{
	char b[24], u[6];
	uint8_t kind;
	const char *what = MDC_What(e->op, e->arg, &kind);
	uint16_t col = kind_col(kind);
	int x;

	if (kind == MDC_K_EMERG)
		gfx_rrect(SIG_LIST_X + 2, y + 1, 118, ROW_H - 2, 7, gfx_mix(C_RED, C_CARD, 5, 16));
	/* the unit; a call: the caller, an arrow, the one called */
	if (e->two) {
		SIG_Hex4(u, e->from);
		x = gfx_text(&F_BODYB, SIG_LIST_X + 6, y + 11, u, C_TEXT);
		gfx_text(&F_SMALL, x + 2, y + 10, ">", C_DIM);
		SIG_Hex4(u, e->unit);
		gfx_text(&F_BODYB, x + 9, y + 11, u, C_TEXT);
	} else {
		SIG_Hex4(u, e->unit);
		gfx_text(&F_BODYB, SIG_LIST_X + 6, y + 11, u, C_TEXT);
	}
	UI_SUnits(b, e->dbm);
	gfx_text_r(&F_SMALLB, SIG_LIST_X + 117, y + 11, b, C_GREEN);
	/* what it was, how many times; how long ago */
	if (what)
		wx_strcpy(b, what, sizeof b);
	else {
		wx_strcpy(b, "Op ", sizeof b);
		SIG_Hex4(u, (uint16_t)(e->op << 8 | e->arg));
		wx_cat(b, u);
	}
	if (e->n > 1u) {
		wx_cat(b, "  x");
		wx_dec(b + wx_strlen(b), e->n, 0);
	}
	gfx_text_fit(&F_SMALL, SIG_LIST_X + 6, y + 19, 86, b, col);
	SIG_Age(b, SYSTEM_Ms() - e->ms);
	gfx_text_r(&F_TINY, SIG_LIST_X + 117, y + 19, b, C_DIM2);
}

/* the DTMF card: its label, the newest string's level and age; the string (its end if long); the one before */
static void dtmf_card(void)
{
	const SgMem *m = s_m;
	char b[24];
	int x;

	gfx_rrect(SIG_LIST_X, DT_Y, 122, DT_H, 10, C_CARD);
	x = gfx_text(&F_SMALLB, SIG_LIST_X + 6, DT_Y + 10, "DTMF", C_CYAN);
	if (!m->dt_n) {
		gfx_text(&F_BODYB, SIG_LIST_X + 6, DT_Y + 26, "-", C_DIM2);
		gfx_text_r(&F_TINY, SIG_LIST_X + 117, DT_Y + 10, "digits show here", C_DIM2);
		return;
	}
	SIG_Age(b, SYSTEM_Ms() - m->dt_ms[0]);
	gfx_text_r(&F_TINY, SIG_LIST_X + 117, DT_Y + 10, b, C_DIM2);
	UI_SUnits(b, m->dt_dbm[0]);
	gfx_text(&F_TINY, x + 5, DT_Y + 10, b, C_GREEN);
	{
		const char *s = m->dt[0];
		while (s[0] && gfx_text_w(&F_BODYB, s) > (m->dt_n > 1u ? 74 : 110))
			s++;                             /* a long string: its newest digits */
		gfx_text(&F_BODYB, SIG_LIST_X + 6, DT_Y + 26, s, C_TEXT);
	}
	if (m->dt_n > 1u) {                      /* the string before, smaller */
		const char *s = m->dt[1];
		while (s[0] && gfx_text_w(&F_SMALL, s) > 36)
			s++;
		gfx_text_r(&F_SMALL, SIG_LIST_X + 117, DT_Y + 25, s, C_DIM);
	}
}

static void sg_draw(void)
{
	char b[24];
	const MdcLog *l = &s_m->log;

	b[0] = gActive ? 'B' : 'A';
	b[1] = ' ';
	SIG_Freq(b + 2, gSide[gActive].t.rx);
	if (s_wait)
		SIG_Head(b, "Waiting", C_ORANGE);
	else if (s_rx)
		SIG_Head(b, "Receiving", C_BLUE);
	else
		SIG_Head(b, gSig.mdc_inv ? "Inverted" : "Listening", gSig.mdc_inv ? C_ORANGE : C_GREEN);
	dtmf_card();
	if (!l->n) {
		gfx_rrect(SIG_LIST_X, MD_Y, 122, ROWS * ROW_H + 2, 10, C_CARD);
		gfx_text(&F_SMALLB, SIG_LIST_X + 6, MD_Y + 10, "MDC-1200", C_BLUE);
		gfx_text_r(&F_TINY, SIG_LIST_X + 117, MD_Y + 10, gSig.mdc_inv ? "data inverted" : "caller IDs", C_DIM2);
		gfx_text(&F_BODYB, SIG_LIST_X + 6, MD_Y + 26, "-", C_DIM2);
		if (s_wait)
			gfx_text_r(&F_SMALL, SIG_LIST_X + 117, MD_Y + 26, "Waiting for TEXT", C_ORANGE);
	} else {
		int rows = l->n < ROWS ? l->n : ROWS;
		if (s_top + rows > l->n)
			s_top = (uint8_t)(l->n - rows);
		gfx_rrect(SIG_LIST_X, MD_Y, 122, ROWS * ROW_H + 2, 10, C_CARD);
		for (int r = 0; r < rows; r++) {
			int y = MD_Y + 1 + r * ROW_H;
			if (r)
				gfx_fill(SIG_LIST_X + 6, y, 110, 1, C_HAIR);
			row(&l->e[s_top + r], y);
		}
		if (l->n > ROWS) {                       /* where the list is */
			int h = ROWS * ROW_H - 4, bh = h * ROWS / l->n, by = MD_Y + 3 + (h - bh) * s_top / (l->n - ROWS);
			gfx_rrect(SIG_LIST_X + 120, by, 2, bh < 6 ? 6 : bh, 1, C_DIM3);
		}
	}
	UI_Hint(l->n > ROWS ? WX_UP WX_DOWN "  0 clear  # invert" : "0 clear   # invert MDC");
}

static void sg_key(uint8_t k, bool lng, bool rpt)
{
	(void)lng;
	(void)rpt;
	switch (k) {
	case KEY_UP:
		if (s_top)
			s_top--;
		break;
	case KEY_DOWN:
		if (s_top + ROWS < s_m->log.n)
			s_top++;
		break;
	case KEY_0:
		MDC_LogClear(&s_m->log);
		s_m->dt_n = 0;
		s_m->dt_digits = 0;
		s_top = 0;
		UI_Note("Cleared", C_GREEN);
		break;
	case KEY_HASH:
		gSig.mdc_inv = (uint8_t)!gSig.mdc_inv;
		SIG_Changed();
		burst_end();
		UI_Note(gSig.mdc_inv ? "MDC data inverted" : "MDC data normal", C_ORANGE);
		break;
	case KEY_EXIT:
		UI_Back();
		break;
	default:
		break;
	}
}

/* for the emulator's tests: the MDC lines (0-12), good and bad bursts (mod 16, mod 4), receiving, the modem set up,
 * inverted; the digits of the newest DTMF string (up to 15), the last digit's code; the newest MDC unit's low 11 bits */
static uint32_t sg_where(void)
{
	const MdcLog *l = &s_m->log;
	unsigned dn = s_m->dt_n ? (unsigned)wx_strlen(s_m->dt[0]) : 0u;

	return (uint32_t)l->n | (uint32_t)(s_m->good & 15u) << 4 | (uint32_t)(s_m->bad & 3u) << 8
	       | (uint32_t)s_rx << 10 | (uint32_t)s_ready << 11 | (uint32_t)(gSig.mdc_inv & 1u) << 12
	       | (uint32_t)(dn > 15u ? 15u : dn) << 13 | (uint32_t)(s_m->dt_last & 15u) << 17
	       | (uint32_t)(l->n ? l->e[0].unit & 0x7FFu : 0u) << 21;
}

const SigApp SIG_APP_SIGNALS = { sg_open, sg_close, sg_tick, sg_draw, sg_key, sg_hold, sg_where, 500 };
