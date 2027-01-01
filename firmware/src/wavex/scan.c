/* WaveX Mini / wavexradio.com: scanning and dual watch. Our own code.
 *
 * Scan: the selected side's channels (those marked for scan, or all of them if none is), or its VFO through the band
 * it is in. (0.1.2) A side in a zone scans that zone's channels (zone.h): Codeplug Studio's "Scan in this zone" set
 * when the table has one, else as above within the zone. A step is tuned, the receiver settles for 40 ms, then two looks for a carrier; a find pauses the scan and
 * the squelch decides as usual. Resume: Time (5 s), Carrier (2 s after the signal goes) or Stop. Nothing is saved while
 * it scans: the side keeps what it was on until the scan stops, so the flash isn't written at every stop.
 *
 * Dual watch: while the selected side is quiet, every 150 ms the other side gets a 90 ms look; a carrier there keeps
 * the receiver on it until it has been quiet for 2 s. */
#include "wavex/ext.h"
#include "wavex/smart.h"
#include "wavex/zone.h"
#include "driver/system.h"
#include "store/channels.h"
#include "store/settings.h"

static bool     s_on, s_paused, s_only_flagged;
static uint16_t s_floor;                     /* (1.0.4) the level of the empty steps so far, x 4; 0: none yet */
static uint8_t  s_side, s_look, s_hits;
static int8_t   s_dir = 1;
static uint32_t s_freq, s_lo, s_hi, s_pause_ms, s_heard_ms;
static int      s_ch = -1;
/* (0.2.0) SMART SCAN (smart.h; Settings > Scan): s_ch / s_freq is where the receiver is, s_pch / s_pf where the plain
 * round stands, s_from where this round began. Between two plain steps one look at a busy channel. */
static Smart    s_sm;
static int      s_pch, s_from_ch;
static uint32_t s_pf, s_step_ms, s_talk_ms;

static uint16_t sm_key(void)
{
	return gSide[s_side].mode == MODE_CH ? (uint16_t)s_ch : (uint16_t)((s_freq - s_lo) / 125u);
}

static void band(uint32_t f)
{
	if (f >= 10800000u && f < 13600000u) { s_lo = 10800000u; s_hi = 13599999u; }
	else if (f >= 13600000u && f < 17400000u) { s_lo = 13600000u; s_hi = 17400000u; }
	else if (f >= 40000000u && f < 48000000u) { s_lo = 40000000u; s_hi = 48000000u; }
	else if (f >= 48000000u && f < 52000000u) { s_lo = 48000000u; s_hi = 52000000u; }
	else {
		s_lo = f > 1800000u + 500000u ? f - 500000u : 1800000u;   /* 5 MHz around it */
		s_hi = f + 500000u;
	}
}

static bool flagged(int n)
{
	return ZN_InScan(s_side, (uint16_t)n);    /* (0.1.2) the channel's scan mark, or its zone's scan set */
}

static void tune_here(void)
{
	WxSide *d = &gSide[s_side];

	if (d->mode == MODE_CH) {
		Channel_t c;
		if (CHANNEL_Load((uint16_t)s_ch, &c)) {
			d->t.rx = c.rx;
			d->t.tx = c.tx;
			d->t.rx_tone = c.rx_tone;
			d->t.tx_tone = c.tx_tone;
			d->t.power = c.low_power ? 1 : 0;
			APP_ChPowerDrop(s_side);
			d->t.narrow = c.narrow;
			d->t.am = c.rx >= 10800000u && c.rx < 13600000u;
			wx_strcpy(d->name, c.name, sizeof d->name);
			d->ch = (uint16_t)s_ch;
		}
	} else {
		d->t.rx = s_freq;
		d->t.tx = s_freq;
		d->t.am = s_freq >= 10800000u && s_freq < 13600000u;
	}
	gListen = s_side;
	WR_Tune(&d->t);
	s_look = 0;
	s_hits = 0;
}

static void next(void)
{
	WxSide *d = &gSide[s_side];

	s_paused = false;
	if (gX.smart_scan) {
		uint32_t now = SYSTEM_Ms();
		uint16_t k;
		if (s_step_ms)
			SM_Looked(&s_sm, sm_key(), now - s_step_ms);
		s_step_ms = now | 1u;
		SM_Fade(&s_sm, now);
		while (SM_Hot(&s_sm, &k)) {
			if (d->mode != MODE_CH) {
				s_freq = s_lo + k * 125u;
				tune_here();
				return;
			}
			if (CHANNEL_Filled(k)) {
				s_ch = k;
				tune_here();
				return;
			}
			SM_Skip(&s_sm, k);               /* deleted meanwhile */
		}
		s_ch = s_pch;                        /* the plain round goes on from where it was */
		s_freq = s_pf;
	}
	if (d->mode == MODE_CH) {
		int start = s_ch, n = s_ch;
		do {
			n = ZN_Next(s_side, n, s_dir);
			if (n < 0)
				break;
		} while (s_only_flagged && !flagged(n) && n != start);
		if (n >= 0)
			s_ch = n;
	} else {
		uint32_t st = APP_Step(s_side);
		if (s_dir > 0)
			s_freq = s_freq + st > s_hi ? s_lo : s_freq + st;
		else
			s_freq = s_freq < s_lo + st ? s_hi / st * st : s_freq - st;
	}
	if (d->mode == MODE_CH ? s_ch == s_from_ch : s_dir > 0 ? s_freq < s_pf : s_freq > s_pf)
		SM_Round(&s_sm);
	s_pch = s_ch;
	s_pf = s_freq;
	tune_here();
}

void SCAN_Start(uint8_t side)
{
	WxSide *d = &gSide[side];

	if (gEntryN)
		return;
	FM_Stop();                           /* scanning and the FM radio's watch don't mix: FM off, as stock */
	s_side = side;
	s_dir = 1;
	s_on = true;
	s_paused = false;
	gActive = side;
	if (d->mode == MODE_CH) {
		s_ch = d->ch;
		/* only the channels marked for scan, if there is any (a full pass of the list, once) */
		s_only_flagged = false;
		for (int n = ZN_Next(side, s_ch, 1), first = n; n >= 0; n = ZN_Next(side, n, 1)) {
			if (flagged(n)) {
				s_only_flagged = true;
				break;
			}
			if (ZN_Next(side, n, 1) == first)
				break;
		}
	} else {
		s_freq = d->freq;
		band(s_freq);
	}
	s_floor = 0;
	s_pch = s_from_ch = s_ch;
	s_pf = s_freq;
	s_step_ms = 0;
	SM_Start(&s_sm, d->mode == MODE_CH ? 1u + side : s_lo, SYSTEM_Ms());
	next();
}

void SCAN_Stop(void)
{
	WxSide *d;

	if (!s_on)
		return;
	s_on = false;
	s_paused = false;
	d = &gSide[s_side];
	if (d->mode == MODE_CH)
		d->ch = (uint16_t)s_ch;
	else
		d->freq = s_freq;
	gListen = gActive;
	APP_SideChanged(s_side);         /* back to the side's own settings, and saved once */
	UI_Draw(true);
}

bool SCAN_On(void)       { return s_on; }
bool SCAN_Paused(void)   { return s_on && s_paused; }
uint32_t SCAN_Freq(void) { return gSide[s_side].t.rx; }

void SCAN_Skip(void)
{
	if (s_on && s_paused) {
		SM_Skip(&s_sm, sm_key());
		next();
	}
}

uint8_t SCAN_Busy(void) { return s_on && gX.smart_scan ? SM_Busy(&s_sm) : 0; }

void SCAN_Dir(int d)
{
	s_dir = (int8_t)(d < 0 ? -1 : 1);
	if (s_on && s_paused)
		next();
}

void SCAN_Tick(void)
{
	uint32_t now = SYSTEM_Ms();

	if (!s_on)
		return;
	if (s_paused) {
		bool sig = WR_Open() || WR_Carrier();
		if (sig)
			s_heard_ms = now;
		if (WR_Open() && now - s_talk_ms >= 1000u) {   /* somebody talks (its tone was right): more so the longer */
			s_talk_ms = now;
			SM_Heard(&s_sm, sm_key(), 12);
		}
		if (gOwn.scan_resume == 2) {         /* Stop: the scan ends on what it found */
			if (WR_Open())
				SCAN_Stop();
			else if (now - s_heard_ms > 1500u)
				next();
			return;
		}
		if (!WR_Open() && now - s_heard_ms > 1500u && now - s_pause_ms > 1500u) {
			next();                          /* a carrier that never opened the squelch (another tone), or gone */
			return;
		}
		if (gOwn.scan_resume == 0 ? now - s_pause_ms > 5000u : now - s_heard_ms > 2000u)
			next();
		return;
	}
	if (++s_look < 5)                        /* the receiver settles (WR_Tick waits 40 ms too) */
		return;
	if (WR_Carrier()) {
		if (++s_hits >= 2) {
			s_paused = true;
			s_pause_ms = s_heard_ms = now;
			return;
		}
	} else
		s_hits = 0;
	if (s_look >= 8) {
		/* (1.0.4, a tester: a signal seen only the second time round) the chip's squelch takes a moment to say so:
		 * a first yes just now, or a level 8 dB over the empty steps', gets up to 70 ms more. Empty steps go on as fast */
		uint16_t lv = WR_Rssi();
		if (s_look < 15u && (s_hits || (gWxSqKind != SQ_CLASSIC && s_floor && lv >= s_floor / 4u + 16u)))
			return;
		s_floor = s_floor ? (uint16_t)(s_floor - s_floor / 4u + lv) : (uint16_t)(lv * 4u);
		next();
	}
}

/* ------------------------------------------------------------------------------------------- dual watch
 * A side is held only while its squelch is open (tone or code included). A carrier without the right tone gets 0.4 s
 * for the tone decoder to lock (it takes a couple of hundred ms), then dual watch carries on, so a busy frequency with
 * someone else's tone on one side can't keep the other side from being heard.
 * 0.1.7 (0.1.4-0.1.6 sheets): 0.8 s, not 0.4: since 0.1.5 a tone has to be heard for 0.1 s and a code for
 * 0.18 s after the chip has found it, which didn't fit any more, so the right one often never opened. And the other
 * side isn't listened to when it is on the same frequency without a tone: it let through what this side's tone shut out */
#define DW_TONE_MS 800u

static bool other_adds_nothing(void)
{
	const WxTune *a = &gSide[gActive].t, *b = &gSide[gActive ^ 1u].t;
	return a->rx == b->rx && a->am == b->am && !b->rx_tone;
}

enum { DW_HOME, DW_PEEK, DW_WAIT, DW_HOLD };
static uint8_t  s_dw = DW_HOME, s_dw_look;
static uint32_t s_dw_ms, s_car_ms;
static bool     s_car;

bool DW_On(void)
{
	Screen_t s = UI_Now();
	return gStock.raw[SET_DUAL_WATCH] && !SIMPLE_On() && !s_on && !RELAY_On()   /* (0.2.0: a relay listens to one frequency) */
	        && !WR_MonitorOn() && !gEntryN && !APP_Transmitting()
	       && s != SCR_WEATHER && s != SCR_SCAN && s != SCR_SMETER && s != SCR_TEXT && !APPS2_HoldsRadio()
	       && !APPS_OnTones() && !TXR_Out();                 /* (0.1.7) the CTCSS and DCS pages show what this side hears */
}

void DW_Reset(void)
{
	s_dw = DW_HOME;
	s_dw_ms = SYSTEM_Ms();
	s_car = false;
	if (gListen != gActive) {
		gListen = gActive;
		APP_Retune();
	}
}

static void go_home(uint32_t now)
{
	gListen = gActive;
	APP_Retune();
	s_dw = DW_HOME;
	s_dw_ms = now;
	s_car = false;
}

/* a carrier that is new gets 0.4 s to open the squelch */
static bool waiting_for_tone(uint32_t now)
{
	if (!WR_Carrier()) {
		s_car = false;
		return false;
	}
	if (!s_car) {
		s_car = true;
		s_car_ms = now;
	}
	return now - s_car_ms < DW_TONE_MS;
}

void DW_Tick(void)
{
	uint32_t now = SYSTEM_Ms();

	switch (s_dw) {
	case DW_HOME:
		if (gListen != gActive) {
			gListen = gActive;
			APP_Retune();
		}
		/* (1.0.5, a tester: clicks in the FM radio) not while FM plays: every look at the other side is two
		 * ticks in the speaker, eight a second; FM watch goes on listening on the side shown */
		if (WR_Open() || FM_State() == FM_PLAY || other_adds_nothing() || waiting_for_tone(now))
			s_dw_ms = now;
		else if (now - s_dw_ms >= 150u) {
			gListen = gActive ^ 1u;
			APP_Retune();
			s_dw = DW_PEEK;
			s_dw_look = 0;
			s_car = false;
		}
		break;
	case DW_PEEK:
		if (++s_dw_look < 5)
			break;
		if (WR_Open()) {
			s_dw = DW_HOLD;
			s_dw_ms = now;
		} else if (WR_Carrier()) {
			s_dw = DW_WAIT;
			s_car = true;
			s_car_ms = now;
		} else if (s_dw_look >= 9)
			go_home(now);
		break;
	case DW_WAIT:            /* a carrier on the other side: does its squelch open (the tone)? */
		if (WR_Open()) {
			s_dw = DW_HOLD;
			s_dw_ms = now;
		} else if (!WR_Carrier() || now - s_car_ms >= DW_TONE_MS)
			go_home(now);
		break;
	default:                 /* DW_HOLD: on the other side while it is heard, and 2 s after */
		if (WR_Open())
			s_dw_ms = now;
		else if (now - s_dw_ms > 2000u)
			go_home(now);
		break;
	}
}
