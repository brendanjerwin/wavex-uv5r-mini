/* WaveX Mini / wavexradio.com: what the phone and the radio say to each other over Bluetooth (phone.h; docs/PHONE-LINK.md
 * has the table). Our own code; no hardware here.
 *
 * The phone asks, the radio answers each request once. After a hello with "live" the radio also tells by itself: the
 * status when it changed, each text and each APRS message as it comes and as its state changes. Everything goes through
 * the functions the radio's own keys use, with their rules and their words when they refuse. Nothing here keys the
 * transmitter: a text, an APRS message or a beacon the user sends goes the way it goes from the radio's own screens. */
#include "wavex/phone.h"
#include "wavex/proglink.h"
#include "wavex/sig.h"
#include "wavex/txp.h"
#include "wavex/txt.h"
#include "wavex/wxtime.h"
#include "driver/system.h"

#define FRAME_MS   1000u                 /* a frame's bytes stop this long: it is dropped */
#define STATUS_MS  400u                  /* the status at most this often */
#define BEAT_MS    5000u                 /* and at least */
#define APRS_MS    1200u                 /* APRS just opened for the phone: it listens this long before it sends */
#define AP_N       (sizeof(((AprsMsgs *)0)->m) / sizeof(AprsMsg))

typedef struct { uint32_t ms, sum; } Told;
typedef struct { unsigned n; uint8_t b[4u + PHL_MAX + 2u]; } Out;
typedef struct {
	uint8_t  in[PHL_IN + 6u], n;         /* the frame coming in */
	uint32_t in_ms;
	uint8_t  hello;                      /* bytes of the programming hello seen */
	bool     live;
	Told     text[TXR_MSGS], ap[AP_N];
	uint8_t  text_i, ap_i;
	uint32_t st_ms, st_sum;
	/* APRS had to be opened first */
	uint8_t  wait_type, wait_seq;
	uint32_t wait_ms;
	char     to[APRS_CALL], msg[51];
	Out      out;                        /* the frame being made: not on the small stack */
} Phl;
/* while Bluetooth runs its memory is ours too (low RAM, cleared at every start); without it there is no phone */
#ifdef __PI32V2__
static Phl P __attribute__((section(".btram.bss.phl")));
#else
static Phl P;
#endif
static char s_last[24];

extern uint16_t BLIFE_MinutesLeft(void);

const char *PHL_Last(void) { return s_last; }
static void did(const char *what) { wx_strcpy(s_last, what, sizeof s_last); }

void PHL_Reset(void)
{
	uint8_t *p = (uint8_t *)&P;
	for (unsigned i = 0; i < sizeof P; i++)
		p[i] = 0;
	s_last[0] = 0;
}

/* ------------------------------------------------------------------------------------------- frames out */
static Out *begin(uint8_t type, uint8_t seq)
{
	Out *o = &P.out;
	o->b[0] = PHL_START;
	o->b[1] = type;
	o->b[2] = seq;
	o->n = 4;
	return o;
}
static void p8(Out *o, uint32_t v) { if (o->n < 4u + PHL_MAX) o->b[o->n++] = (uint8_t)v; }
static void p16(Out *o, uint32_t v) { p8(o, v); p8(o, v >> 8); }
static void p32(Out *o, uint32_t v) { p16(o, v); p16(o, v >> 16); }
static void ptxt(Out *o, const char *s) { while (*s) p8(o, (uint8_t)*s++); }
static void pstr(Out *o, const char *s) { p8(o, (uint32_t)wx_strlen(s)); ptxt(o, s); }

static bool end(Out *o)
{
	uint16_t c;
	o->b[3] = (uint8_t)(o->n - 4u);
	c = PL_Crc(0, o->b + 1, o->n - 1u);
	o->b[o->n++] = (uint8_t)c;
	o->b[o->n++] = (uint8_t)(c >> 8);
	return PHONE_Out(o->b, o->n);
}

static void answer(uint8_t type, uint8_t seq, uint8_t r, const char *why)
{
	Out *o = begin(type | PHL_ANS, seq);
	p8(o, r);
	ptxt(o, why ? why : "");
	(void)end(o);
}

static uint32_t sum(const uint8_t *p, unsigned n)
{
	uint32_t h = 2166136261u;
	while (n--)
		h = (h ^ *p++) * 16777619u;
	return h | 1u;                       /* never 0: 0 is "not told yet" */
}

/* ------------------------------------------------------------------------------------------- what it tells */
static void status(Out *o)
{
	const WxSide *d = &gSide[gActive];
	const char *why = TXR_CanSend();
	int dbm = WR_Dbm();
	uint32_t f = 0;

	if (WR_Open()) f |= 1u;
	if (APP_Transmitting()) f |= 2u;
	if (SCAN_On()) f |= 4u;
	if (d->mode == MODE_CH) f |= 8u;
	if (gActive) f |= 16u;
	if (WXT_TimeValid()) f |= 64u;
	if (gX.pos_set) f |= 128u;
	if (gSig.aprs_pos) f |= 256u;
	if (SIMPLE_On()) f |= 512u;
	if (UI_Now() == SCR_APRS) f |= 1024u;
	if (!why) f |= 2048u;
	p8(o, BATT_Percent());
	p16(o, BATT_CentiVolts());
	p16(o, BLIFE_MinutesLeft());
	p16(o, f);
	p8(o, (uint32_t)(f & 1u ? (dbm < -127 ? -127 : dbm > 0 ? 0 : dbm) : -127));   /* only what is received: noise isn't news */
	p16(o, d->mode == MODE_CH ? d->ch + 1u : 0u);
	p32(o, d->t.rx);
	p32(o, d->rx_only ? 0u : d->t.tx);
	p8(o, TXR_Unread());
	p8(o, TXR_MaxChars());
	p8(o, TXR_State());
	p8(o, TXR_Try());
	pstr(o, d->mode == MODE_CH ? d->name : "");
	pstr(o, why ? why : "");
}

/* id age mine st tries max from dbm report text */
static uint32_t text_sum(const TxrMsg *m)
{
	uint8_t b[5] = { m->st, m->tries, m->max, (uint8_t)m->dbm, (uint8_t)m->rdbm };
	return sum(b, sizeof b);
}

static bool tell_text(const TxrMsg *m, uint32_t now)
{
	Out *o = begin(PHL_EV_TEXT, 0);
	p32(o, m->ms);
	p32(o, (now - m->ms) / 1000u);
	p8(o, m->mine);
	p8(o, m->st);
	p8(o, m->tries);
	p8(o, m->max);
	p8(o, m->id);
	p8(o, (uint8_t)m->dbm);
	p8(o, (uint8_t)m->rdbm);        /* the report that came with its receipt: how strong it was there */
	ptxt(o, m->text);
	return end(o);
}

static bool tell_aprs(const AprsMsg *m, uint32_t now)
{
	Out *o = begin(PHL_EV_APRS, 0);
	p32(o, m->ms);
	p32(o, (now - m->ms) / 1000u);
	p8(o, m->mine);
	p8(o, m->st);
	pstr(o, m->who);
	ptxt(o, m->text);
	return end(o);
}

/* what was told of the one from time ms; or a place for it (one whose text is gone by now) */
static Told *told(Told *t, unsigned n, uint32_t ms, uint32_t oldest)
{
	Told *spare = 0;
	for (unsigned i = 0; i < n; i++) {
		if (t[i].sum && t[i].ms == ms)
			return &t[i];
		if (!t[i].sum || (int32_t)(t[i].ms - oldest) < 0)
			spare = &t[i];
	}
	if (spare) {
		spare->ms = ms;
		spare->sum = 0;
	}
	return spare;
}

/* one text and one APRS message a tick are looked at: a change is told within a quarter of a second */
static void tell_changes(uint32_t now)
{
	const TxrMsg *m;
	const AprsMsg *a;
	Told *t;
	uint32_t s;

	if (PHONE_Room() < 90u)
		return;
	if (P.text_i >= TXR_Count())
		P.text_i = 0;
	m = TXR_At(P.text_i);
	if (m) {
		s = text_sum(m);
		t = told(P.text, TXR_MSGS, m->ms, TXR_At(0)->ms);
		if (t && t->sum != s && tell_text(m, now))
			t->sum = s;
		P.text_i++;
	}
	a = APRS_PhoneMsg(P.ap_i);
	if (a) {
		s = a->st | 256u;
		t = told(P.ap, AP_N, a->ms, APRS_PhoneMsg(0)->ms);
		if (t && t->sum != s && tell_aprs(a, now))
			t->sum = s;
		P.ap_i++;
	} else
		P.ap_i = 0;
}

/* ------------------------------------------------------------------------------------------- what it is asked */
static uint32_t g32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* n bytes as a string of at most max characters; false: too long, or not printable */
static bool str_of(char *d, unsigned max, const uint8_t *p, unsigned n)
{
	if (n > max)
		return false;
	for (unsigned i = 0; i < n; i++) {
		if (p[i] < 32 || p[i] > 126)
			return false;
		d[i] = (char)p[i];
	}
	d[n] = 0;
	return true;
}

static const char *set_call(const uint8_t *p, unsigned n)
{
	char c[TXR_CALL_MAX + 1];
	if (!str_of(c, TXR_CALL_MAX, p, n))
		return "Up to 10 letters, digits";
	for (unsigned i = 0; c[i]; i++)
		if (c[i] >= 'a' && c[i] <= 'z')
			c[i] = (char)(c[i] - 32);
	if (c[0] && !TXP_CallOk(c))
		return "Not a call sign";
	wx_strcpy(gTxr.call, c, sizeof gTxr.call);
	TXR_SaveSoon();
	did(c[0] ? "Set the call sign" : "Call sign removed");
	return 0;
}

static bool set_pos(const uint8_t *p)
{
	int32_t la = (int32_t)g32(p), lo = (int32_t)g32(p + 4);
	if (la < -9000000 || la > 9000000 || lo < -18000000 || lo > 18000000)
		return false;
	gX.pos_set = p[8] & 1u;
	gX.pos_lat = gX.pos_set ? la : 0;
	gX.pos_lon = gX.pos_set ? lo : 0;
	EXT_SaveSoon();
	if (p[8] & 2u) {                     /* APRS's own one too: the beacon tells everybody, so the user says so each time */
		SIG_Load();
		gSig.aprs_pos = gX.pos_set;
		gSig.aprs_lat = gX.pos_lat;
		gSig.aprs_lon = gX.pos_lon;
		SIG_Keep();
	}
	did(gX.pos_set ? "Set the position" : "Position removed");
	return true;
}

/* the radio is free for APRS: 0, or why not */
static const char *aprs_free(void)
{
	if (APP_Transmitting())
		return "Not while sending";
	if (SIMPLE_On())
		return "Simple mode is on";
	if (!TXP_CallOk(gTxr.call))
		return "Set your call sign";
	return 0;
}

static void aprs_go(uint32_t now)
{
	const char *why = APRS_Phone(P.wait_type == PHL_APRSMSG ? P.to : 0, P.msg);
	(void)now;
	answer(P.wait_type, P.wait_seq, why ? PHR_NO : PHR_OK, why);
	if (!why)
		did(P.wait_type == PHL_APRSMSG ? "APRS message" : "APRS beacon");
	P.wait_type = 0;
}

static void request(uint8_t type, uint8_t seq, const uint8_t *p, unsigned n, uint32_t now)
{
	char t[TXT_MAX_CHARS + 1];
	const char *why = 0;
	Out *o;

	switch (type) {
	case PHL_HELLO:
		if (n < 2u)
			break;
		o = begin(PHL_HELLO | PHL_ANS, seq);
		p8(o, PHR_OK);
		p8(o, 1);                       /* this protocol */
		p8(o, WX_PUBLIC ? 1u : 0u);
		pstr(o, WX_VERSION);
		pstr(o, gTxr.call);
		(void)end(o);
		P.live = (p[1] & 1u) != 0;
		for (unsigned i = 0; i < TXR_MSGS; i++)
			P.text[i].sum = 0;           /* everything kept is told again */
		for (unsigned i = 0; i < AP_N; i++)
			P.ap[i].sum = 0;
		P.st_sum = 0;
		return;
	case PHL_STATUS:
		o = begin(PHL_STATUS | PHL_ANS, seq);
		p8(o, PHR_OK);
		status(o);
		(void)end(o);
		return;
	case PHL_TEXTS:                      /* all the texts kept, again */
		for (unsigned i = 0; i < TXR_MSGS; i++)
			P.text[i].sum = 0;
		answer(type, seq, PHR_OK, 0);
		return;
	case PHL_SEND:
		if (!n || !str_of(t, TXT_MAX_CHARS, p, n))
			break;
		why = SIMPLE_On() ? "Simple mode is on" : TXR_PhoneSend(t);
		if (!why)
			did("Sent a text");
		answer(type, seq, why ? PHR_NO : PHR_OK, why);
		return;
	case PHL_STOP:
		why = TXR_Stop() ? 0 : "Nothing is going out";
		answer(type, seq, why ? PHR_NO : PHR_OK, why);
		return;
	case PHL_QUICK:
		o = begin(type | PHL_ANS, seq);
		p8(o, PHR_OK);
		for (unsigned i = 0; i < TXR_QUICK; i++)
			pstr(o, gTxr.quick[i]);
		(void)end(o);
		return;
	case PHL_QUICKSET:
		if (!n || p[0] >= TXR_QUICK || !str_of(t, TXR_QUICK_LEN, p + 1, n - 1u))
			break;
		wx_strcpy(gTxr.quick[p[0]], t, TXR_QUICK_LEN + 1);
		TXR_SaveSoon();
		did("Set a quick text");
		answer(type, seq, PHR_OK, 0);
		return;
	case PHL_CALL:
		why = set_call(p, n);
		answer(type, seq, why ? PHR_NO : PHR_OK, why);
		return;
	case PHL_POS:
		if (n != 9u || !set_pos(p))
			break;
		answer(type, seq, PHR_OK, 0);
		return;
	case PHL_CLOCK:                      /* UTC, and the local offset in half hours */
		if (n != 8u || p[6] > 59u || !WXT_Set((uint16_t)(p[0] | p[1] << 8), p[2], p[3], p[4], p[5], (int8_t)p[7], now - p[6] * 1000u))
			break;
		did("Set the clock");
		answer(type, seq, PHR_OK, 0);
		return;
	case PHL_TUNE:
		if (n != 5u || p[0] > PHT_MODE)
			break;
		why = SIMPLE_On() ? "Simple mode is on" : UI_PhoneTune(p[0], g32(p + 1));
		if (!why)
			did("Changed channel");
		answer(type, seq, why ? PHR_NO : PHR_OK, why);
		return;
	case PHL_BEACON:
	case PHL_APRSMSG:
		if (P.wait_type) {
			answer(type, seq, PHR_NO, "Wait: one is going out");
			return;
		}
		if (type == PHL_APRSMSG) {       /* to, a 0, the text */
			unsigned k = 0;
			while (k < n && p[k])
				k++;
			if (!k || k + 2u > n || !str_of(P.to, APRS_CALL - 1u, p, k) || !str_of(P.msg, 47, p + k + 1u, n - k - 1u))
				break;
		}
		why = aprs_free();
		if (!why && type == PHL_BEACON) {
			SIG_Load();
			if (!gSig.aprs_pos)
				why = "Set APRS's position first";
		}
		if (why) {
			answer(type, seq, PHR_NO, why);
			return;
		}
		P.wait_type = type;
		P.wait_seq = seq;
		P.wait_ms = now;
		if (UI_Now() == SCR_APRS)
			aprs_go(now);
		else
			UI_Go(SCR_APRS);             /* the radio listens on the APRS frequency first (PHL_Tick) */
		return;
	case PHL_SEEN:
		TXR_Seen();
		answer(type, seq, PHR_OK, 0);
		return;
	case PHL_BYE:
		P.live = false;
		answer(type, seq, PHR_OK, 0);
		return;
	default:
		answer(type, seq, PHR_UNKNOWN, "Not in this version");
		return;
	}
	answer(type, seq, PHR_BAD, "Not understood");
}

/* ------------------------------------------------------------------------------------------- bytes in */
bool PHL_Byte(uint8_t c, uint32_t now)
{
	static const char HELLO[] = "PROGRAMCOLORPROU";
	unsigned len;

	if (P.n && now - P.in_ms > FRAME_MS)
		P.n = 0;
	P.in_ms = now;
	if (!P.n) {                          /* between frames: a frame, or the programming hello */
		if (c == PHL_START) {
			P.in[P.n++] = c;
			P.hello = 0;
			return false;
		}
		P.hello = c == (uint8_t)HELLO[P.hello] ? (uint8_t)(P.hello + 1u) : c == 'P' ? 1u : 0u;
		if (P.hello < 16u)
			return false;
		P.hello = 0;
		P.live = false;                  /* the page that programs doesn't want them in between */
		return true;
	}
	P.in[P.n++] = c;
	if (P.n < 4u)
		return false;
	len = P.in[3];
	if (len > PHL_IN) {
		P.n = 0;
		return false;
	}
	if (P.n < len + 6u)
		return false;
	P.n = 0;
	if (PL_Crc(0, P.in + 1, len + 3u) == (uint16_t)(P.in[len + 4u] | P.in[len + 5u] << 8))
		request(P.in[1], P.in[2], P.in + 4, len, now);
	return false;
}

void PHL_Tick(uint32_t now)
{
	if (P.wait_type) {
		if (UI_Now() != SCR_APRS) {      /* left on the radio meanwhile */
			answer(P.wait_type, P.wait_seq, PHR_NO, "APRS was closed");
			P.wait_type = 0;
		} else if (now - P.wait_ms >= APRS_MS && !APP_Transmitting())
			aprs_go(now);
	}
	if (!P.live)
		return;
	tell_changes(now);
	if (now - P.st_ms >= STATUS_MS && PHONE_Room() >= 90u) {
		Out *o = begin(PHL_EV_STATUS, 0);
		uint32_t s;
		status(o);
		s = sum(o->b + 9, o->n - 9u);    /* the battery apart: a beat brings it */
		if (s != P.st_sum || now - P.st_ms >= BEAT_MS) {
			if (end(o)) {
				P.st_sum = s;
				P.st_ms = now;
			}
		}
	}
}
