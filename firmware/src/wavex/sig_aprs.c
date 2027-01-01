/* WaveX Mini / wavexradio.com: APRS (0.1.3). Our own code, on our AX.25 and APRS code (ax25.h, aprs.h).
 *
 * While the app is shown, the shown side listens on the APRS frequency (Settings: 144.390, 144.800 or 145.175; the
 * side's own tune comes back on leaving, unless something else changed it meanwhile), and the stations heard, the
 * messages to us and the acks of ours are listed. Dual watch and scanning pause; TEXT lets the modem go first.
 *
 * Receiving: the audio doesn't reach the processor, so the radio chip's own FSK modem finds the bits: FFSK 1200/1800
 * receive with tone 1 at 2200 Hz beside the 1200 bit/s word (the values TA1JS's open UV-K5 firmware hears Bell 202
 * APRS with on this chip family; values only, no code), a 16-bit sync word of two AX.25 flags as their tones sound
 * after NRZI (FE FE, or 01 01 the other way up: it swaps every 3 s until a sync is found, and the one that worked is
 * kept), 250 bytes a burst read as words. The chip's byte and bit order aren't known for sure, so four AX.25
 * receivers take the words: as they come, each byte's bits reversed, the word's two bytes swapped, both. A frame
 * counts only with a good FCS (CRC-16/X.25).
 *
 * Sending (only with a call sign set in Settings > Text, on the ham bands, through the same transmit gate as PTT):
 * Bell 202 AFSK from the chip's tone generator, its frequency word switched each bit (1200 bit/s, on Timer 2's clock),
 * the microphone out: 45 flags first, then the frame, then 4 flags. The beacon (our position, comment) when 1 is
 * pressed, or by itself every 10 / 20 / 30 min if that is set (Off by default; while the app is shown, after the channel
 * has been clear). Messages: written here, sent with a number; sent again 30 s and 60 s later until acked. Acks of
 * messages to us: only if Auto ack is on (Off by default). Destination APZWXM (the experimental APZ block), path
 * WIDE1-1,WIDE2-1 (or WIDE2-1, or none).
 *
 * Keys, the station list: up / down select, MENU the station's card, 1 beacon now, 2 messages, 3 write a message
 * (to the selected station), * settings, 0 clear, EXIT back. */
#include "wavex/sig.h"
#include "wavex/ax25.h"
#include "wavex/fifopace.h"
#include "wavex/aprs.h"
#include "wavex/phone.h"
#include "wavex/txp.h"
#include "driver/bk4819.h"
#include "driver/keyboard.h"
#include "driver/system.h"

/* 0.1.7 receive (0.1.6 test: 1 frame of 8 syncs). The chip's bit clock isn't locked to the packet: it runs on from
 * wherever the sync was found, often in noise, so at one sample a bit most samples land near the bits' edges. (Found
 * and measured on this chip by jpontius, Open UV-5R Mini issue 164: 1 frame in 10.) So it now samples twice a bit
 * (REG_72 for 2400), in the longest window it has, and each of the two sample streams has its own AX.25 receiver: one
 * of them is always near the middle of the bits. This is our own code for it */
#define PHASES    2u
#define SYNC_2X   0xFFFCu                /* a flag's tones at two samples a bit; the chip takes it either way up */
#define CLOCK_2X  24778u                 /* REG_72: 2400 samples a second */
#define WINDOW_MS 5000u                  /* a window (6.8 s) this old is started again in a quiet moment ... */
#define CALM_MS   300u                   /* ... no signal for this long */
#define SAME_MS   3000u                  /* the same frame within this: the other stream's copy */
#define FULL_W    4u                     /* "almost full" at 4 words */
#define RETRY_MS  30000u                 /* a message of ours not acked: sent again (twice) */
#define QUIET_MS  1500u                  /* the channel clear this long before anything sent by itself */
#define LEAD_FLAGS 45u
#define TAIL_FLAGS 4u
#define TOCALL    "APZWXM"
#define DUMP      40u                    /* bytes of a burst the modem test shows */

/* 0.1.5: the region frequencies (Signal Identification Wiki, Portapack Mayhem's APRS page), then a typed one */
#define NBAND 10u
static const uint32_t BAND_F[NBAND - 1u] = { 14439000u, 14480000u, 14517500u, 14457500u, 14464000u, 14466000u,
                                            14493000u, 14557000u, 14582500u };
static const char *const BAND_N[NBAND - 1u] = { "144.390 US", "144.800 EU", "145.175 AU", "144.575 NZ",
                                               "144.640 CN", "144.660 JP", "144.930 AR", "145.570 BR",
                                               "145.825 ISS" };
static const uint8_t EVERY_MIN[8] = { 0, 2, 5, 10, 15, 20, 30, 60 };
static void freq_text(char *b, uint32_t f10)	/* 10 Hz units: "144.390" */
{
	uint32_t khz = f10 / 100u;

	wx_dec(b, khz / 1000u, 0);
	b += wx_strlen(b);
	*b++ = '.';
	wx_dec(b, khz % 1000u, 3);
}
#define band_text freq_text
static uint32_t band_hz(void)
{
	if (gSig.aprs_band == NBAND - 1u && gSig.aprs_cfreq)
		return gSig.aprs_cfreq;
	return BAND_F[gSig.aprs_band < NBAND - 1u ? gSig.aprs_band : 0u];
}

typedef struct {
	AprsList  sta;
	AprsMsgs  msg;
	AxRx      rx[3];                        /* two streams (PHASES); the third's buffer holds a frame being sent */
	uint16_t  syncs, frames, missed;        /* (1.0.4) missed: packets that began (four flags in a row) and gave no good frame */
	/* 0.1.6, the modem test: bytes read, the burst being read and the best one so far (the most flags in any
	 * of the four bit orders: most likely a real packet rather than noise), its flags per order */
	uint32_t  bytes;
	uint8_t   cur[DUMP], best[DUMP], cur_n, best_n, best_mode;
	uint16_t  cur_f0[PHASES], best_f[PHASES];
	uint8_t   sent;                      /* transmissions made (for the tests) */
	uint8_t   msg_no;                    /* our message numbers */
	uint8_t   new_msgs;
} ApMem;
_Static_assert(sizeof(ApMem) <= SIG_MEM_LEN, "APRS's state doesn't fit its part of the scratch block");

static const char *const MODEM_N[4] = { "1200/1800", "1200/2400", "1800 flat", "2400 flat" };

enum { V_LIST = 0, V_CARD, V_MSGS, V_SET, V_TEST };

static ApMem   *s_m;
static uint8_t  s_view, s_sel, s_top, s_msel, s_set, s_settop;
static bool     s_rx, s_wait, s_applied;
static uint32_t s_t, s_quiet_t, s_beacon_t;
/* 0.1.7: the stream the next sample is for; bits since each stream's last flag; a packet is coming in (two flags in a
 * row), since when; the window's start; the last signal; the last frame's FCS and when */
static uint8_t  s_ph, s_gap[PHASES], s_run[PHASES];
static bool     s_pkt, s_real, s_got;          /* (1.0.4) s_real: four flags in a row, never static; s_got: a good frame came of it */
static uint16_t s_2b;                          /* the audio filters' register as it was */
static uint32_t s_pkt_t, s_win_t, s_busy_t, s_last_t;
static uint16_t s_last_fcs;
static int8_t   s_dbm;
static WxTune   s_own, s_setto;
static uint8_t  s_side;
static const char *s_why;
/* (1.0.6) the words read from the chip on time (pump: also while a screen is drawn, gfx.c gGfxIdle), until ap_tick takes them */
static FifoPace s_fp;
static uint32_t s_pumped;
static uint16_t s_q[32];
static uint8_t  s_qh, s_qt;
static uint16_t s_why_col;
static char     s_to[APRS_CALL], s_txt[51];
static char     s_edbuf[34];
/* our messages waiting for an ack: index in the list, tries made, when the last went */
static int8_t   s_wait_i = -1;
static uint8_t  s_wait_n;
static uint32_t s_wait_t;
/* an ack owed (Auto ack): to whom, which */
static char     s_ack_to[APRS_CALL], s_ack_id[6];
static bool     s_ack_due;
static uint32_t s_ack_t;

/* ------------------------------------------------------------------------------------------- small parts */
static void my_call(char *b)               /* "N0CALL-7" ("" without a call sign) */
{
	wx_strcpy(b, gTxr.call, APRS_CALL);
	if (b[0] && gSig.aprs_ssid) {
		wx_cat(b, "-");
		wx_dec(b + wx_strlen(b), gSig.aprs_ssid, 0);
	}
}

static bool same_call(const char *a, const char *b)
{
	while (*a && *b) {
		char x = *a >= 'a' && *a <= 'z' ? (char)(*a - 32) : *a;
		char y = *b >= 'a' && *b <= 'z' ? (char)(*b - 32) : *b;
		if (x != y)
			return false;
		a++;
		b++;
	}
	return *a == *b;
}

static void say(const char *why, uint16_t col)
{
	s_why = why;
	s_why_col = col;
}

/* ------------------------------------------------------------------------------------------- the tune */
static void tune_set(void)
{
	WxTune *t = &gSide[gActive].t;

	s_side = gActive;
	if (!s_applied)
		s_own = *t;
	t->rx = t->tx = band_hz();
	t->rx_tone = t->tx_tone = 0;
	t->narrow = false;
	t->am = false;
	s_setto = *t;
	s_applied = true;
	APP_Retune();
}

static void tune_back(void)
{
	WxTune *t = &gSide[s_side].t;
	const uint8_t *a = (const uint8_t *)t, *b = (const uint8_t *)&s_setto;
	bool same = true;

	if (!s_applied)
		return;
	for (unsigned i = 0; i < sizeof *t; i++)
		if (a[i] != b[i])
			same = false;
	if (same)
		*t = s_own;
	s_applied = false;
	APP_Retune();
}

/* ------------------------------------------------------------------------------------------- the modem */
static SigModem modem(void)
{
	SigModem m;

	/* REG_58: TX mode (unused: the beacon is tones), RX mode 12-10, RX gain 9-8 3, bits 7-6 3, RX bandwidth 3-1, on.
	 * 0.1.7: FFSK 1200/1800 (111 / 001) by default, the set-up measured at two samples a bit; 1200/2400 (100 / 011) in
	 * Settings > Modem */
	m.r58 = gSig.aprs_modem & 1u ? 0x33C7u : 0x3FC3u;
	m.r5a = SYNC_2X;
	m.r5b = SYNC_2X;
	m.r5c = 0xAA30;                       /* no CRC of the chip's own */
	m.r5d = 0xFFE0;                       /* the longest window: about 2 kB, 6.8 s */
	m.r5e = (uint16_t)(64u << 3 | FULL_W);
	m.r70 = 0x80E0;                       /* tone 2 (the modem) on, gain 96; tone 1's word beside it */
	m.r71 = BK4819_ToneWord(2200);
	m.r72 = CLOCK_2X;
	m.r59 = 0x0000;                       /* a 16-bit sync word */
	return m;
}

/* (1.0.4) a packet's end: one that began for certain and brought nothing counts as missed. The number shown before,
 * "damaged", was the static between packets (about five a minute with nothing on the air) */
static void pkt_end(void)
{
	if (s_real && !s_got)
		s_m->missed++;
	s_pkt = s_real = s_got = false;
}

/* (1.0.4) "flat": the chip's three receive audio filters the other way (REG_2B bits 8-10), for stations whose packets
 * don't come through with them. Only while APRS listens; bits 0-2, the transmitter's, are left alone */
static void filters(bool own)
{
	uint16_t want = (uint16_t)(own && gSig.aprs_modem >= 2u ? s_2b ^ 0x0700u : s_2b);

	if (BK4819_ReadRegister(0x2B) != want)
		BK4819_WriteRegister(0x2B, want);
}

static void burst_start(uint32_t now)
{
	s_fp.n = s_fp.late = 0;
	s_qh = s_qt = 0;
	s_fp.per = SYSTEM_TicksPerSec() / 150u;             /* 16 samples at 2400 a second */
	for (unsigned i = 0; i < PHASES; i++) {
		AX_RxFree(&s_m->rx[i]);
		s_gap[i] = 255;
		s_run[i] = 0;
		s_m->cur_f0[i] = s_m->rx[i].flags;
	}
	s_ph = 0;
	s_pkt = s_real = s_got = false;
	s_rx = true;
	s_t = s_win_t = s_busy_t = now;
	s_m->cur_n = 0;
	s_m->syncs++;
}

static void burst_end(void)
{
	uint16_t most = 0, had = 0;

	for (unsigned i = 0; i < PHASES; i++) {
		uint16_t d = (uint16_t)(s_m->rx[i].flags - s_m->cur_f0[i]);
		if (d > most) most = d;
		if (s_m->best_f[i] > had) had = s_m->best_f[i];
	}
	if (s_m->cur_n && (most >= had || !s_m->best_n)) {      /* the modem test keeps the burst with the most flags */
		for (unsigned i = 0; i < DUMP; i++)
			s_m->best[i] = s_m->cur[i];
		s_m->best_n = s_m->cur_n;
		s_m->best_mode = gSig.aprs_modem;
		for (unsigned i = 0; i < PHASES; i++)
			s_m->best_f[i] = (uint16_t)(s_m->rx[i].flags - s_m->cur_f0[i]);
	}
	s_rx = false;
	pkt_end();
	SIG_ModemRestart();
}

/* ------------------------------------------------------------------------------------------- a frame heard */
static void frame(const uint8_t *f, uint16_t len, uint32_t now)
{
	AxAddr a[AX_ADDR_MAX];
	uint8_t n;
	uint16_t info;
	char src[APRS_CALL], dst[APRS_CALL], via[APRS_CALL], me[APRS_CALL];
	AprsRep r;

	if (!AX_Parse(f, len, a, &n, &info))
		return;
	AX_AddrText(dst, &a[0]);
	AX_AddrText(src, &a[1]);
	via[0] = 0;
	for (unsigned i = 2; i < n; i++)
		if (a[i].h)
			AX_AddrText(via, &a[i]);       /* the last one that repeated it */
	if (!APRS_Parse(src, dst, via, f + info, (uint16_t)(len - info), &r))
		return;
	s_m->frames++;
	my_call(me);
	/* 0.1.7: a message to our call sign without a number counts as ours too (a test: sent to the plain call,
	 * and nothing was shown) */
	if (r.kind == APRS_K_MSG && me[0] && (same_call(r.to, me) || same_call(r.to, gTxr.call))) {
		if (!APRS_MsgSeen(&s_m->msg, r.from, r.id)) {
			APRS_MsgAdd(&s_m->msg, false, r.from, r.text, r.id, now);
			s_m->new_msgs++;
			UI_Note("APRS message", C_GREEN);
		}
		if (gSig.aprs_ack && r.id[0]) {   /* acked (again: they didn't get the last one) */
			wx_strcpy(s_ack_to, r.from, sizeof s_ack_to);
			wx_strcpy(s_ack_id, r.id, sizeof s_ack_id);
			s_ack_due = true;
			s_ack_t = now;
		}
		return;
	}
	if ((r.kind == APRS_K_ACK || r.kind == APRS_K_REJ) && me[0] && same_call(r.to, me)) {
		char base[APRS_CALL];
		wx_strcpy(base, r.from, sizeof base);      /* (0.1.7) ours went to the plain call: its ack has the number */
		for (unsigned i = 0; base[i]; i++)
			if (base[i] == '-')
				base[i] = 0;
		if (APRS_MsgAcked(&s_m->msg, r.from, r.id, r.kind == APRS_K_REJ)
		    || APRS_MsgAcked(&s_m->msg, base, r.id, r.kind == APRS_K_REJ)) {
			UI_Note(r.kind == APRS_K_ACK ? "Message acked" : "Message rejected",
			        r.kind == APRS_K_ACK ? C_GREEN : C_ORANGE);
			s_wait_i = -1;
		}
		return;
	}
	if (r.kind == APRS_K_ACK || r.kind == APRS_K_REJ)
		return;                            /* answers between others: not listed */
	if (r.kind == APRS_K_MSG) {            /* 0.1.7: a message between others: its sender is a station heard */
		char t[44];
		wx_strcpy(t, "To ", sizeof t);
		wx_cat(t, r.to);
		wx_cat(t, ": ");
		wx_strcpy(t + wx_strlen(t), r.text, (int)(sizeof t - wx_strlen(t)));
		wx_strcpy(r.text, t, sizeof r.text);
		r.kind = APRS_K_OTHER;
	}
	APRS_ListAdd(&s_m->sta, &r, me[0] && same_call(r.call, me), s_dbm, now);
}

/* a word from the chip: 16 samples, the low byte first and its high bit first, to the two streams in turn */
static void feed(uint16_t w, uint32_t now)
{
	const uint8_t b[2] = { (uint8_t)w, (uint8_t)(w >> 8) };

	for (unsigned k = 0; k < 16u; k++) {
		uint8_t p = s_ph;
		AxRx *r = &s_m->rx[p];
		uint16_t flags = r->flags, len = AX_RxTone(r, (uint8_t)(b[k >> 3] >> (7u - (k & 7u)) & 1u));

		s_ph ^= 1u;
		if (r->flags != flags) {
			if (s_gap[p] == 7u) {          /* two flags in a row: a packet's start (or its end) */
				if (!s_pkt) {
					s_pkt = true;
					s_dbm = (int8_t)((int)BK4819_GetRSSI() / 2 - 160);
					s_m->cur_n = 0;        /* (the modem test shows the packet from here) */
				}
				s_pkt_t = now;
				if (++s_run[p] >= 3u)
					s_real = true;
			} else
				s_run[p] = 0;
			s_gap[p] = 0;
		} else if (s_gap[p] < 255u)
			s_gap[p]++;
		if (len) {
			uint16_t fcs = AX_Fcs(r->buf, len);
			s_got = true;
			if (fcs != s_last_fcs || now - s_last_t >= SAME_MS)
				frame(r->buf, len, now);
			s_last_fcs = fcs;              /* the other stream brings the same one a sample later: once */
			s_last_t = now;
		}
	}
}

static void queue(unsigned n)
{
	while (n--) {
		uint16_t w = SIG_ModemWord();
		if ((uint8_t)(s_qh - s_qt) < 32u)
			s_q[s_qh++ & 31u] = w;
	}
}

static void pump(void)
{
	uint32_t now = SYSTEM_Raw();

	if (!s_rx || now - s_pumped < s_fp.per / 4u)      /* 1.7 ms */
		return;
	s_pumped = now;
	queue(FP_Due(&s_fp, now, BK4819_TakeFlags(BK4819_INT_FSK_FULL) != 0));
}

static void take_words(uint32_t now)
{
	while (s_qt != s_qh) {
		uint16_t w = s_q[s_qt++ & 31u];
		if (s_m->cur_n + 2u <= DUMP) {
			s_m->cur[s_m->cur_n++] = (uint8_t)w;
			s_m->cur[s_m->cur_n++] = (uint8_t)(w >> 8);
		}
		s_m->bytes += 2u;
		feed(w, now);
		s_t = now;
	}
}

/* ------------------------------------------------------------------------------------------- sending */
static bool timer_runs(void)
{
	uint32_t a = SYSTEM_Raw();
	SYSTEM_DelayUs(600);
	return SYSTEM_Raw() != a;
}

static const char *send_info(const char *info)
{
	AxAddr a[4];
	uint8_t n = 2;
	char me[APRS_CALL];
	uint8_t *f = s_m->rx[2].buf;
	uint16_t len;
	SigTxIn in;
	WxTune *t = &gSide[gActive].t;
	const char *why;
	AxTx tx;
	int tone, cur = -1;
	uint32_t k = 0, t0, per100, ms;
	uint16_t w1200 = BK4819_ToneWord(1200), w2200 = BK4819_ToneWord(2200);

	my_call(me);
	if (!TXP_CallOk(gTxr.call))
		return "Set your call sign";
	if (!AX_ParseCall(TOCALL, &a[0]) || !AX_ParseCall(me, &a[1]))
		return "Call sign?";
	if (gSig.aprs_path == 0u) {
		AX_ParseCall("WIDE1-1", &a[n++]);
		AX_ParseCall("WIDE2-1", &a[n++]);
	} else if (gSig.aprs_path == 1u)
		AX_ParseCall("WIDE2-1", &a[n++]);
	len = AX_Build(f, AX_MAX, a, n, info);
	if (!len)
		return "Too long";
	ms = ((uint32_t)(LEAD_FLAGS + TAIL_FLAGS) * 8u + (uint32_t)len * 9u) * 1000u / 1200u + 50u;
	SIG_TxIn(&in, t, ms);
	why = SIGTX_Common(&in);
	if (!why && !timer_runs())
		why = "Timer: no TX";
	if (!why)
		why = SIG_TxBegin(t);
	if (why)
		return why;
	s_rx = false;
	SIG_TxTone(1200);                      /* the tone path on (the microphone out), tone 1 at 1200 Hz */
	AX_TxStart(&tx, f, len, LEAD_FLAGS, TAIL_FLAGS);
	per100 = SYSTEM_TicksPerSec() / 100u;
	t0 = SYSTEM_Raw();
	why = 0;
	while ((tone = AX_TxNext(&tx)) >= 0) {
		if (tone != cur) {
			BK4819_WriteRegister(BK4819_REG_71, tone ? w1200 : w2200);
			cur = tone;
		}
		k++;
		{
			uint32_t target = t0 + k * per100 / 12u;   /* bit k ends here (1/1200 s each) */
			while ((int32_t)(SYSTEM_Raw() - target) < 0)
				;
		}
		if (!(k & 31u)) {
			SYSTEM_WatchdogClear();
			if (APP_CableByte()) {
				why = "Cable busy: no TX";
				break;
			}
			why = SIG_TxWatch();
			if (why)
				break;
		}
	}
	SIG_TxTone(0);
	SIG_TxEnd();
	APP_KeysLetGo();
	s_m->sent++;
	s_quiet_t = SYSTEM_Ms();
	return why;
}

static const char *beacon(void)
{
	char info[80];
	const char *sym = APRS_MY_SYM[gSig.aprs_sym < APRS_MY_SYMS ? gSig.aprs_sym : 0];

	if (!gSig.aprs_pos)
		return "Set your position (*)";
	APRS_PosReport(info, gSig.aprs_lat, gSig.aprs_lon, sym[0], sym[1], gSig.aprs_cmt);
	return send_info(info);
}

static void send_msg_now(int i)
{
	char info[80];
	AprsMsg *m = &s_m->msg.m[i];
	const char *why;

	APRS_Message(info, m->who, m->text, m->id);
	why = send_info(info);
	if (why)
		say(why, C_RED);
	else
		say(s_wait_n ? "Sent again" : "Message sent", C_GREEN);
	s_wait_t = SYSTEM_Ms();
}

static void new_msg(void)
{
	char id[6];
	AprsMsg *m;

	if (!s_to[0] || !s_txt[0])
		return;
	s_m->msg_no = (uint8_t)(s_m->msg_no % 99u + 1u);
	wx_dec(id, s_m->msg_no, 0);
	m = APRS_MsgAdd(&s_m->msg, true, s_to, s_txt, id, SYSTEM_Ms());
	s_wait_i = (int8_t)(m - s_m->msg.m);
	s_wait_n = 0;
	send_msg_now(s_wait_i);
	s_view = V_MSGS;
	s_msel = 0;
	s_txt[0] = 0;
}

static void txt_done(void) { new_msg(); }

static bool call_like(const char *s)
{
	AxAddr a;
	return AX_ParseCall(s, &a);
}

static void to_done(void)
{
	if (!call_like(s_to)) {
		UI_Note("Call like N0CALL-9", C_ORANGE);
		return;
	}
	SIG_EdOpen("Message", s_txt, 50, SED_TEXT, s_to, txt_done);
}

static void write_to(const char *who)
{
	if (!TXP_CallOk(gTxr.call)) {
		say("Set your call sign", C_ORANGE);
		UI_Note("Settings > Text: call", C_ORANGE);
		return;
	}
	wx_strcpy(s_to, who ? who : "", sizeof s_to);
	if (who && who[0])
		SIG_EdOpen("Message", s_txt, 50, SED_TEXT, s_to, txt_done);
	else
		SIG_EdOpen("To (call-SSID)", s_to, 9, SED_TEXT, 0, to_done);
}

/* ------------------------------------------------------------------------------------------- open, close, tick */
static void ap_open(void)
{
	s_m = (ApMem *)SIG_Mem(SIG_OWN_APRS, sizeof(ApMem));
	s_view = V_LIST;
	s_sel = s_top = s_msel = 0;
	s_set = s_settop = 0;
	s_rx = s_wait = false;
	s_applied = false;
	s_why = 0;
	s_wait_i = -1;
	s_ack_due = false;
	s_quiet_t = s_beacon_t = s_busy_t = SYSTEM_Ms();
	s_pkt = s_real = s_got = false;
	s_last_t = SYSTEM_Ms() - SAME_MS;
	tune_set();
	s_2b = BK4819_ReadRegister(0x2B);
	gGfxIdle = pump;
}

static void ap_close(void)
{
	gGfxIdle = 0;
	s_rx = false;
	filters(false);
	tune_back();                           /* sig.c then puts the modem back and retunes */
}

static bool channel_busy(void)
{
	return s_pkt || WR_Open() || WR_Carrier();
}

static void auto_sends(uint32_t now)
{
	const char *why;

	if (channel_busy())
		s_quiet_t = now;
	if (now - s_quiet_t < QUIET_MS || SIG_EdOn())
		return;
	if (s_ack_due && now - s_ack_t >= 1500u) {
		char info[40];
		s_ack_due = false;
		APRS_Ack(info, s_ack_to, s_ack_id);
		why = send_info(info);
		say(why ? why : "Ack sent", why ? C_RED : C_GREEN);
		return;
	}
	if (s_wait_i >= 0 && now - s_wait_t >= RETRY_MS) {
		if (s_wait_n >= 2u || s_wait_i >= (int8_t)s_m->msg.n || s_m->msg.m[s_wait_i].st != AM_SENT) {
			s_wait_i = -1;
			return;
		}
		s_wait_n++;
		send_msg_now(s_wait_i);
		return;
	}
	if (gSig.aprs_every && gSig.aprs_pos && TXP_CallOk(gTxr.call)
	    && now - s_beacon_t >= (uint32_t)EVERY_MIN[gSig.aprs_every & 7u] * 60000u) {
		s_beacon_t = now;
		why = beacon();
		say(why ? why : "Beacon sent", why ? C_RED : C_GREEN);
	}
}

static void ap_tick(void)
{
	uint32_t now = SYSTEM_Ms();
	SigModem m = modem();
	uint16_t f;

	s_wait = !SIG_ModemOn(&m);
	if (s_wait) {
		s_rx = s_pkt = s_real = false;
		return;
	}
	filters(true);
	f = BK4819_TakeFlags(BK4819_INT_FSK_SYNC | BK4819_INT_FSK_RX_DONE);
	if ((f & BK4819_INT_FSK_SYNC) && !s_rx)
		burst_start(now);
	if (s_rx) {
		pump();
		if (f & BK4819_INT_FSK_RX_DONE)
			queue(8);                      /* the window's end: what the FIFO still holds */
		take_words(now);
		if (WR_Carrier())
			s_busy_t = now;
		/* the packet is over: no two flags for a while and neither stream inside a frame, or too long for one */
		if (s_pkt && now - s_pkt_t >= 250u
		    && ((!s_m->rx[0].in && !s_m->rx[1].in) || now - s_busy_t >= CALM_MS || now - s_pkt_t >= 3500u))
			pkt_end();
		if ((f & BK4819_INT_FSK_RX_DONE) || now - s_t >= 400u
		    || (now - s_win_t >= WINDOW_MS && !s_pkt && now - s_busy_t >= CALM_MS && now - s_pkt_t >= 1000u))
			burst_end();                   /* the next window starts at the next sync, or at once in a quiet moment, so
			                                * one seldom ends inside a packet */
	}
	auto_sends(now);
}

/* (0.2.0) the phone's tap on Send (phlink.c), this screen open: a message, or with to 0 the beacon, as keys 3 and 1 do */
const char *APRS_Phone(const char *to, const char *text)
{
	if (!s_m || UI_Now() != SCR_APRS)
		return "APRS was closed";
	if (SIG_EdOn())
		return "Typing on the radio";
	s_why = 0;
	if (!to) {
		const char *why = beacon();
		say(why ? why : "Beacon sent", why ? C_RED : C_GREEN);
		return why;
	}
	if (!call_like(to))
		return "Call like N0CALL-9";
	if (!text[0])
		return "Nothing to send";
	wx_strcpy(s_to, to, sizeof s_to);
	wx_strcpy(s_txt, text, sizeof s_txt);
	new_msg();
	return s_why && s_why_col == C_RED ? s_why : 0;
}

const AprsMsg *APRS_PhoneMsg(uint8_t i)
{
	return s_m && UI_Now() == SCR_APRS && i < s_m->msg.n ? &s_m->msg.m[i] : 0;
}

static bool ap_hold(void) { return s_pkt; }

/* ------------------------------------------------------------------------------------------- drawing */
#define ROWS  4
#define ROW_H 20
#define LIST_Y 29

static void dist_text(char *b, const AprsSta *e)
{
	b[0] = 0;
	if (!e->pos || !gSig.aprs_pos)
		return;
	{
		uint32_t d = APRS_Dist(gSig.aprs_lat, gSig.aprs_lon, e->lat, e->lon);
		APRS_DistText(b, d, false);
		wx_cat(b, " ");
		wx_cat(b, APRS_Compass(APRS_Bearing(gSig.aprs_lat, gSig.aprs_lon, e->lat, e->lon)));
	}
}

static void head(void)
{
	char b[24];

	wx_strcpy(b, "APRS ", sizeof b);
	band_text(b + wx_strlen(b), band_hz());
	if (s_wait)
		SIG_Head(b, "Waiting", C_ORANGE);
	else if (SIG_TxOn())
		SIG_Head(b, "Sending", C_RED);
	else if (s_pkt)
		SIG_Head(b, "Receiving", C_BLUE);
	else
		SIG_Head(b, "Listening", C_GREEN);
}

static void scrollbar(int y, int rows, int n, int top)
{
	if (n > rows) {
		int h = rows * ROW_H - 4, bh = h * rows / n, by = y + 3 + (h - bh) * top / (n - rows);
		gfx_rrect(SIG_LIST_X + 120, by, 2, bh < 6 ? 6 : bh, 1, C_DIM3);
	}
}

static void draw_list(void)
{
	const AprsList *l = &s_m->sta;
	char b[24];

	if (!l->n) {
		char c[24];
		wx_strcpy(c, "Good ", sizeof c);
		wx_dec(c + wx_strlen(c), s_m->frames, 0);
		wx_cat(c, "   missed ");
		wx_dec(c + wx_strlen(c), s_m->missed, 0);
		SIG_Empty(IC_TOWER, C_GREEN, "Stations heard", "show here", s_m->frames || s_m->missed ? c : "1 beacon   * settings");
	} else {
		int rows = l->n < ROWS ? l->n : ROWS;
		if (s_sel >= l->n)
			s_sel = (uint8_t)(l->n - 1u);
		if (s_sel < s_top)
			s_top = s_sel;
		if (s_sel >= s_top + ROWS)
			s_top = (uint8_t)(s_sel - ROWS + 1);
		gfx_rrect(SIG_LIST_X, LIST_Y, 122, ROWS * ROW_H + 2, 10, C_CARD);
		for (int r = 0; r < rows; r++) {
			const AprsSta *e = &l->s[s_top + r];
			int y = LIST_Y + 1 + r * ROW_H;
			if (s_top + r == s_sel)
				gfx_rrect(SIG_LIST_X + 2, y + 1, 116, ROW_H - 1, 6, gfx_mix(C_GREEN, C_CARD, 4, 16));
			else if (r)
				gfx_fill(SIG_LIST_X + 6, y, 110, 1, C_HAIR);
			gfx_text_fit(&F_BODYB, SIG_LIST_X + 6, y + 10, 64, e->call, e->mine ? C_TEAL : C_TEXT);
			dist_text(b, e);
			if (b[0])
				gfx_text_r(&F_SMALLB, SIG_LIST_X + 116, y + 10, b, C_GREEN);
			else {
				UI_SUnits(b, e->dbm);
				gfx_text_r(&F_SMALLB, SIG_LIST_X + 116, y + 10, b, C_GREEN);
			}
			{
				const char *t = e->mine ? "Our beacon, repeated" : e->text[0] ? e->text
				              : APRS_SymName(e->sym[0], e->sym[1]);
				gfx_text_fit(&F_SMALL, SIG_LIST_X + 6, y + 18, 84, t ? t : "", C_DIM);
			}
			SIG_Age(b, SYSTEM_Ms() - e->ms);
			gfx_text_r(&F_TINY, SIG_LIST_X + 116, y + 18, b, C_DIM2);
		}
		scrollbar(LIST_Y, ROWS, l->n, s_top);
	}
	if (s_why)
		gfx_text_fit(&F_SMALL, SIG_LIST_X + 2, 118, 120, s_why, s_why_col);
	else
		UI_Hint(s_m->new_msgs ? "2 new message   1 beacon" : l->n ? "MENU card  1 bcn  2 msg  *" : "1 beacon  2 msgs  * set");
}

static void line(int y, const char *k, const char *v, uint16_t col)
{
	gfx_text(&F_SMALL, SIG_LIST_X + 6, y, k, C_DIM2);
	gfx_text_fit(&F_SMALLB, SIG_LIST_X + 40, y, 80, v, col);
}

static void draw_card(void)
{
	const AprsSta *e;
	char b[30];
	const char *s;

	if (s_sel >= s_m->sta.n) {
		s_view = V_LIST;
		return;
	}
	e = &s_m->sta.s[s_sel];
	gfx_rrect(SIG_LIST_X, LIST_Y, 122, 84, 10, C_CARD);
	gfx_text_fit(&F_TITLE, SIG_LIST_X + 6, LIST_Y + 15, 110, e->call, C_TEXT);
	s = APRS_SymName(e->sym[0], e->sym[1]);
	line(LIST_Y + 27, "Type", s ? s : "-", C_TEXT);
	if (e->pos) {
		APRS_Grid(b, e->lat, e->lon);
		line(LIST_Y + 38, "Grid", b, C_TEXT);
		dist_text(b, e);
		line(LIST_Y + 49, "Away", b[0] ? b : "set yours (*)", b[0] ? C_GREEN : C_DIM2);
	} else
		line(LIST_Y + 38, "Grid", "no position", C_DIM2);
	line(LIST_Y + 60, "Via", e->via[0] ? e->via : "direct", C_TEXT);
	gfx_text_fit(&F_SMALL, SIG_LIST_X + 6, LIST_Y + 77, 110, e->mice ? APRS_MicE(e->mice) : e->text, C_DIM);
	UI_Hint("3 message   EXIT back");
}

static const char *const ST_N[5] = { "", "Sent", "Acked", "Rejected", "Ack sent" };

static void draw_msgs(void)
{
	const AprsMsgs *l = &s_m->msg;

	s_m->new_msgs = 0;
	if (!l->n) {
		SIG_Empty(IC_BUBBLE, C_GREEN, "No messages", "3 writes one", 0);
	} else {
		int rows = l->n < ROWS ? l->n : ROWS;
		if (s_msel >= l->n)
			s_msel = (uint8_t)(l->n - 1u);
		gfx_rrect(SIG_LIST_X, LIST_Y, 122, ROWS * ROW_H + 2, 10, C_CARD);
		{
			int top = s_msel >= ROWS ? s_msel - ROWS + 1 : 0;
			for (int r = 0; r < rows; r++) {
				const AprsMsg *m = &l->m[l->n - 1 - (top + r)];     /* newest first */
				int y = LIST_Y + 1 + r * ROW_H;
				char b[20];
				if (top + r == s_msel)
					gfx_rrect(SIG_LIST_X + 2, y + 1, 116, ROW_H - 1, 6, gfx_mix(C_GREEN, C_CARD, 4, 16));
				else if (r)
					gfx_fill(SIG_LIST_X + 6, y, 110, 1, C_HAIR);
				wx_strcpy(b, m->mine ? "> " : "", sizeof b);
				wx_cat(b, m->who);
				gfx_text_fit(&F_SMALLB, SIG_LIST_X + 6, y + 10, 70, b, m->mine ? C_BLUE : C_TEXT);
				if (m->mine)
					gfx_text_r(&F_TINY, SIG_LIST_X + 116, y + 10, ST_N[m->st < 5u ? m->st : 0],
					           m->st == AM_ACKED ? C_GREEN : m->st == AM_REJECTED ? C_RED : C_DIM2);
				else {
					SIG_Age(b, SYSTEM_Ms() - m->ms);
					gfx_text_r(&F_TINY, SIG_LIST_X + 116, y + 10, b, C_DIM2);
				}
				gfx_text_fit(&F_SMALL, SIG_LIST_X + 6, y + 18, 110, m->text, C_DIM);
			}
			scrollbar(LIST_Y, ROWS, l->n, top);
		}
	}
	if (s_why)
		gfx_text_fit(&F_SMALL, SIG_LIST_X + 2, 118, 120, s_why, s_why_col);
	else
		UI_Hint(l->n ? "MENU reply  3 new  EXIT" : "3 new   EXIT back");
}

/* the settings */
enum { SE_CALL = 0, SE_SSID, SE_SYM, SE_POS, SE_CMT, SE_EVERY, SE_BAND, SE_PATH, SE_ACK, SE_MODEM, SE_TEST, SE_N };
#define SE_ROWS 4
#define SE_H    16

static void set_value(uint8_t i, char *b)
{
	static const char *const PATH[3] = { "WIDE1-1,2-1", "WIDE2-1", "None" };
	b[0] = 0;
	switch (i) {
	case SE_CALL:  wx_strcpy(b, gTxr.call[0] ? gTxr.call : "Not set", 20); break;
	case SE_SSID:  wx_dec(b, gSig.aprs_ssid, 0); break;
	case SE_SYM: {
		const char *s = APRS_SymName(APRS_MY_SYM[gSig.aprs_sym % APRS_MY_SYMS][0], APRS_MY_SYM[gSig.aprs_sym % APRS_MY_SYMS][1]);
		wx_strcpy(b, s ? s : "?", 20);
		break;
	}
	case SE_POS:
		if (gSig.aprs_pos)
			APRS_Grid(b, gSig.aprs_lat, gSig.aprs_lon);
		else
			wx_strcpy(b, "Not set", 20);
		break;
	case SE_CMT:   wx_strcpy(b, gSig.aprs_cmt[0] ? gSig.aprs_cmt : "-", 20); break;
	case SE_EVERY:
		if (!gSig.aprs_every)
			wx_strcpy(b, "Off", 20);
		else {
			wx_dec(b, EVERY_MIN[gSig.aprs_every & 7u], 0);
			wx_cat(b, " min");
		}
		break;
	case SE_BAND:
		if (gSig.aprs_band == NBAND - 1u && gSig.aprs_cfreq) {
			freq_text(b, gSig.aprs_cfreq);
		} else
			wx_strcpy(b, BAND_N[gSig.aprs_band < NBAND - 1u ? gSig.aprs_band : 0u], 20);
		break;
	case SE_PATH:  wx_strcpy(b, PATH[gSig.aprs_path <= 2u ? gSig.aprs_path : 0u], 20); break;
	case SE_ACK:   wx_strcpy(b, gSig.aprs_ack ? "On" : "Off", 20); break;
	case SE_MODEM: wx_strcpy(b, MODEM_N[gSig.aprs_modem & 3u], 20); break;
	case SE_TEST:  wx_strcpy(b, "Modem", 20); break;
	default: break;
	}
}

static const char *const SE_NAME[SE_N] = { "Call", "SSID", "Icon", "Position", "Comment", "Beacon", "Frequency",
                                           "Path", "Auto ack", "Modem", "Test" };

static void draw_set(void)
{
	char b[24];

	UI_Title("APRS settings");
	if (s_set < s_settop)
		s_settop = s_set;
	if (s_set >= s_settop + SE_ROWS)
		s_settop = (uint8_t)(s_set - SE_ROWS + 1);
	gfx_rrect(SIG_LIST_X, 31, 122, SE_ROWS * SE_H + 2, 10, C_CARD);
	for (int r = 0; r < SE_ROWS; r++) {
		uint8_t i = (uint8_t)(s_settop + r);
		int y = 32 + r * SE_H;
		if (i >= SE_N)
			break;
		if (i == s_set)
			gfx_rrect(SIG_LIST_X + 2, y + 1, 116, SE_H - 1, 6, gfx_mix(C_GREEN, C_CARD, 4, 16));
		gfx_text(&F_SMALL, SIG_LIST_X + 6, y + 11, SE_NAME[i], C_TEXT);
		set_value(i, b);
		gfx_text_fit(&F_SMALLB, SIG_LIST_X + 56, y + 11, 62, b, i == SE_CALL && !gTxr.call[0] ? C_ORANGE : C_GREEN);
	}
	{
		static const char *const NOTE[SE_N] = {
			"From Settings > Text", "7 handheld, 9 car", "Shown on maps", "Grid or lat lon",
			"After the position", "Only while APRS is open", "Region, or Custom", "Digipeaters",
			"Reply ack by itself", "None heard? Try the next", "What the modem hears" };
		gfx_text_c(&F_SMALL, 64, 32 + SE_ROWS * SE_H + 13, NOTE[s_set], C_DIM2);
	}
	UI_Hint(WX_UP WX_DOWN "  MENU change  EXIT");
}

/* 0.1.6: the modem test (APRS receive still hears no frames: a photo of this shows where it goes wrong). Bytes read
 * and syncs; flags and bad FCS in each of the four bit orders the receivers try; the burst with the most flags, as the
 * chip gave it (high byte first) */
static void hex2(char *b, uint8_t v)
{
	static const char H[] = "0123456789ABCDEF";
	b[0] = H[v >> 4];
	b[1] = H[v & 15u];
	b[2] = 0;
}

static void draw_test(void)
{
	char b[32];
	int y = 40;

	UI_Title("Modem test");
	wx_strcpy(b, "Bytes ", sizeof b);
	wx_dec(b + wx_strlen(b), s_m->bytes, 0);
	wx_cat(b, "  Syncs ");
	wx_dec(b + wx_strlen(b), s_m->syncs, 0);
	gfx_text(&F_SMALL, 4, y, b, C_TEXT);
	y += 10;
	wx_strcpy(b, "Flags", sizeof b);
	for (unsigned i = 0; i < PHASES; i++) {
		wx_cat(b, " ");
		wx_dec(b + wx_strlen(b), s_m->rx[i].flags, 0);
	}
	gfx_text(&F_SMALL, 4, y, b, C_TEXT);
	y += 10;
	wx_strcpy(b, "Good ", sizeof b);
	wx_dec(b + wx_strlen(b), s_m->frames, 0);
	wx_cat(b, "  Missed ");
	wx_dec(b + wx_strlen(b), s_m->missed, 0);
	wx_cat(b, "  Late ");                  /* (1.0.6) words lost in this window: the radio was busy too long */
	wx_dec(b + wx_strlen(b), s_fp.late, 0);
	gfx_text(&F_SMALL, 4, y, b, C_TEXT);
	y += 10;
	wx_strcpy(b, "Best", sizeof b);
	for (unsigned i = 0; i < PHASES; i++) {
		wx_cat(b, " ");
		wx_dec(b + wx_strlen(b), s_m->best_f[i], 0);
	}
	wx_cat(b, "  ");
	wx_cat(b, MODEM_N[s_m->best_mode & 3u]);
	gfx_text(&F_SMALL, 4, y, b, C_DIM2);
	y += 10;
	for (unsigned r = 0; r < DUMP / 8u; r++, y += 9) {
		unsigned n = 0;
		for (unsigned i = 0; i < 8u && r * 8u + i < s_m->best_n; i++) {
			hex2(b + n, s_m->best[r * 8u + i]);
			n += 2;
			b[n++] = ' ';
		}
		if (!n)
			break;
		b[n - 1] = 0;
		gfx_text(&F_SMALL, 4, y, b, C_GREEN);
	}
	if (!s_m->best_n)
		gfx_text_c(&F_SMALL, 64, y + 10, "Nothing yet: send a beacon", C_DIM2);
	UI_Hint("0 clear  EXIT back");
}

static void ap_draw(void)
{
	if (s_view == V_SET) {
		draw_set();
		return;
	}
	if (s_view == V_TEST) {
		draw_test();
		return;
	}
	head();
	if (s_view == V_CARD)
		draw_card();
	else if (s_view == V_MSGS)
		draw_msgs();
	else
		draw_list();
}

/* ------------------------------------------------------------------------------------------- keys */
static void pos_done(void)
{
	int32_t la, lo;

	if (!s_edbuf[0]) {
		gSig.aprs_pos = 0;
		SIG_Changed();
		return;
	}
	if (APRS_FromGrid(s_edbuf, &la, &lo) || APRS_ParseLatLon(s_edbuf, &la, &lo)) {
		gSig.aprs_lat = la;
		gSig.aprs_lon = lo;
		gSig.aprs_pos = 1;
		SIG_Changed();
		UI_Note("Position set", C_GREEN);
	} else
		UI_Note("JO62 or 52.5 13.4", C_ORANGE);
}

static void cfreq_done(void)	/* 0.1.5: "144.39", "144.390" or "144390" (kHz); 2 m only, else back to the first */
{
	uint32_t mhz = 0, frac = 0, fd = 0, khz;
	const char *p = s_edbuf;
	bool dot = false, ok = *p != 0;

	for (; *p && ok; p++) {
		if (*p == '.' && !dot) dot = true;
		else if (*p >= '0' && *p <= '9') {
			if (!dot) mhz = mhz * 10u + (uint32_t)(*p - '0');
			else if (fd < 3u) { frac = frac * 10u + (uint32_t)(*p - '0'); fd++; }
		} else ok = false;
	}
	while (fd < 3u) { frac *= 10u; fd++; }
	khz = !dot && mhz >= 144000u ? mhz : mhz * 1000u + frac;
	if (!ok || khz < 144000u || khz > 148000u) {
		UI_Note("2 m only: 144-148 MHz", C_ORANGE);
		gSig.aprs_band = 0;
	} else {
		gSig.aprs_cfreq = khz * 100u;
		gSig.aprs_band = NBAND - 1u;
	}
	tune_set();
	SIG_Changed();
}

static void cmt_done(void)
{
	wx_strcpy(gSig.aprs_cmt, s_edbuf, sizeof gSig.aprs_cmt);
	SIG_Changed();
}

static void set_change(void)
{
	switch (s_set) {
	case SE_CALL:
		UI_Note("Settings > Text", C_ORANGE);
		return;
	case SE_SSID:  gSig.aprs_ssid = (uint8_t)((gSig.aprs_ssid + 1u) & 15u); break;
	case SE_SYM:   gSig.aprs_sym = (uint8_t)((gSig.aprs_sym + 1u) % APRS_MY_SYMS); break;
	case SE_POS:
		if (gSig.aprs_pos)
			APRS_LatLonText(s_edbuf, gSig.aprs_lat, gSig.aprs_lon);
		else
			s_edbuf[0] = 0;
		SIG_EdOpen("Position", s_edbuf, 24, SED_TEXT, "JO62 or 52.5 13.4", pos_done);
		return;
	case SE_CMT:
		wx_strcpy(s_edbuf, gSig.aprs_cmt, sizeof s_edbuf);
		SIG_EdOpen("Comment", s_edbuf, 32, SED_TEXT, 0, cmt_done);
		return;
	case SE_EVERY: gSig.aprs_every = (uint8_t)((gSig.aprs_every + 1u) & 7u); s_beacon_t = SYSTEM_Ms(); break;
	case SE_BAND:
		gSig.aprs_band = (uint8_t)((gSig.aprs_band + 1u) % NBAND);
		if (gSig.aprs_band == NBAND - 1u) {	/* Custom: typed (2 m only: APRS sends there) */
			wx_dec(s_edbuf, (gSig.aprs_cfreq ? gSig.aprs_cfreq : 14439000u) / 100u, 0);	/* kHz: "144390" */
			gSig.aprs_band = 0;	/* until a good one is saved (EXIT leaves the first) */
			SIG_EdOpen("APRS kHz", s_edbuf, 6, SED_NUM, "144000-148000 kHz", cfreq_done);
			return;
		}
		tune_set();
		break;
	case SE_PATH:  gSig.aprs_path = (uint8_t)((gSig.aprs_path + 1u) % 3u); break;
	case SE_ACK:   gSig.aprs_ack = (uint8_t)!gSig.aprs_ack; break;
	case SE_MODEM: gSig.aprs_modem = (uint8_t)((gSig.aprs_modem + 1u) & 3u); s_rx = false; pkt_end(); SIG_ModemRestart(); break;
	case SE_TEST:  s_view = V_TEST; return;
	default: break;
	}
	SIG_Changed();
}

static void ap_key(uint8_t k, bool lng, bool rpt)
{
	(void)lng;
	if (rpt && k != KEY_UP && k != KEY_DOWN)
		return;
	if (k != KEY_UP && k != KEY_DOWN)
		s_why = 0;
	switch (s_view) {
	case V_SET:
		if (k == KEY_UP && s_set)
			s_set--;
		else if (k == KEY_DOWN && s_set + 1u < SE_N)
			s_set++;
		else if (k == KEY_MENU)
			set_change();
		else if (k == KEY_EXIT)
			s_view = V_LIST;
		return;
	case V_TEST:
		if (k == KEY_0) {
			s_m->bytes = 0;
			s_m->syncs = s_m->frames = s_m->missed = 0;
			s_m->best_n = 0;
			for (unsigned i = 0; i < PHASES; i++)   /* (1.0.4) the window's start too, or the next Best is about 64000 */
				s_m->rx[i].flags = s_m->cur_f0[i] = s_m->best_f[i] = 0;
		} else if (k == KEY_EXIT)
			s_view = V_SET;
		return;
	case V_CARD:
		if (k == KEY_3 && s_sel < s_m->sta.n)
			write_to(s_m->sta.s[s_sel].call);
		else if (k == KEY_EXIT)
			s_view = V_LIST;
		return;
	case V_MSGS:
		if (k == KEY_UP && s_msel)
			s_msel--;
		else if (k == KEY_DOWN && s_msel + 1u < s_m->msg.n)
			s_msel++;
		else if (k == KEY_MENU && s_m->msg.n)
			write_to(s_m->msg.m[s_m->msg.n - 1u - s_msel].who);
		else if (k == KEY_3)
			write_to(0);
		else if (k == KEY_EXIT)
			s_view = V_LIST;
		return;
	default:
		break;
	}
	switch (k) {
	case KEY_UP:
		if (s_sel)
			s_sel--;
		break;
	case KEY_DOWN:
		if (s_sel + 1u < s_m->sta.n)
			s_sel++;
		break;
	case KEY_MENU:
		if (s_m->sta.n)
			s_view = V_CARD;
		break;
	case KEY_1: {
		const char *why = beacon();
		say(why ? why : "Beacon sent", why ? C_RED : C_GREEN);
		s_beacon_t = SYSTEM_Ms();
		break;
	}
	case KEY_2:
		s_view = V_MSGS;
		s_msel = 0;
		break;
	case KEY_3:
		write_to(s_m->sta.n ? s_m->sta.s[s_sel].call : 0);
		break;
	case KEY_STAR:
		s_view = V_SET;
		break;
	case KEY_0:
		s_m->sta.n = 0;
		s_m->syncs = s_m->frames = s_m->missed = 0;
		s_sel = s_top = 0;
		UI_Note("Cleared", C_GREEN);
		break;
	case KEY_EXIT:
		UI_Back();
		break;
	default:
		break;
	}
}

/* for the emulator's tests: stations (0-15), the view, frames heard (mod 64), transmissions (mod 16), receiving,
 * messages (0-15), the polarity; (1.0.4) packets missed (mod 64), a Best no window can have */
static uint32_t ap_where(void)
{
	return (uint32_t)(s_m->sta.n & 15u) | (uint32_t)(s_view & 3u) << 4 | (uint32_t)(s_m->frames & 63u) << 6
	       | (uint32_t)(s_m->sent & 15u) << 12 | (uint32_t)s_rx << 16 | (uint32_t)(s_m->msg.n & 15u) << 17
	       | (uint32_t)(gSig.aprs_inv & 1u) << 21 | (uint32_t)(s_m->missed & 63u) << 22
	       | (uint32_t)(s_m->best_f[0] > 4000u || s_m->best_f[1] > 4000u) << 28;
}

const SigApp SIG_APP_APRS = { ap_open, ap_close, ap_tick, ap_draw, ap_key, ap_hold, ap_where, 500 };
