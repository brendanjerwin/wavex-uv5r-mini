/* WaveX Mini / wavexradio.com: the radio. One BK4819 (or FD6818B) receiver and transmitter.
 *
 * Our own code, on Open UV-5R Mini's BK4819 driver and the radio's calibration (store/calib.c). The order of the
 * hardware steps (front-end switches by band, PA bias from the calibration, REG_78 squelch thresholds, REG_4F by band)
 * follows what Open UV-5R Mini found by tracing the stock firmware and testing on radios (their src/radio/radio.c);
 * the squelch is the UV-32 WaveX 9.x one (Factory: the chip decides; Classic: the signal reading alone).
 *
 * Transmit only inside the TX range in use, once it has been chosen (the first start's screen; 0.1.1): Ham + GMRS
 * (WR_TxAllowed: 144-148 MHz, 430-450 MHz, the GMRS channels a hand-held may use), Listen only (nothing) or Full (the
 * radio's own factory limits cut to the transmit paths); in every range only through the paths the hardware has (VHF
 * 136-174, UHF 400-520 MHz), only with a PA value from the calibration's own table rows, never in AM and never outside
 * 18-1300 MHz (WR_TxRefusal). */
#include "wavex/wx.h"
#include "board.h"
#include "driver/bk4819.h"
#include "driver/system.h"
#include "driver/gpio.h"
#include "driver/io.h"
#include "radio/tones.h"
#include "store/calib.h"
#include "variant.h"

uint8_t gWxSqKind = SQ_FACTORY;
uint8_t gWxVolume = 10;

static WrState_t s_state;
static WxTune    s_t;
static bool      s_monitor, s_mute, s_cut, s_tone_ok;
static bool      s_dmute, s_dnotone;     /* TEXT (txtradio.c): the data kept off the speaker; no sub-audio while it listens */
static int16_t   s_doff;                 /* TEXT: the receive offset, 10 Hz (never the transmitter's) */
static uint16_t  s_tunes;                /* receive set-ups so far: TEXT sets its modem up again after each */
static uint16_t  s_rssi, s_avg8;        /* s_rssi: the reading with any attenuation of ours added back (WR_Gain) */
static uint16_t  s_raw;                  /* the reading as measured */
static uint8_t   s_open_n, s_close_n, s_settle, s_tone_n, s_tone_miss, s_fade_n;

static uint16_t  s_chip;
static uint8_t   s_held;                /* (1.0) how long a steady signal is kept open against the chip, 10 ms */
static int8_t    s_gain = -1;            /* (0.1.2) the receiver's gain: -1 the chip's AGC, else a step of GAIN[] */
static uint16_t  s_r13;                  /* REG_13 as it was before we fixed the gain (put back after) */
static uint8_t   s_att2;                 /* its attenuation, in the reading's units (0.5 dB) */

/* ------------------------------------------------------------------------------------------- bands
 * The stock firmware's five bands (as Open UV-5R Mini traced them): the receive front end is switched at 300 MHz
 * (PC7 high below, BK4819 GPIO5 at and above); transmit goes out through GPIO3 (VHF) or GPIO4 (UHF); 108-136 MHz and
 * 200-300 MHz have no transmit path. */
enum { BAND_VHF, BAND_UHF, BAND_220, BAND_350, BAND_AIR };

static int band_of(uint32_t f)
{
	if (f >= 10800000u && f < 13600000u)
		return BAND_AIR;
	if (f < 20000000u)
		return BAND_VHF;
	if (f < 30000000u)
		return BAND_220;
	if (f < 40000000u)
		return BAND_350;
	return BAND_UHF;
}

static void front_end(int band, bool tx)
{
	bool uhf = band == BAND_UHF || band == BAND_350;

	if (tx) {
		BK4819_SetGpio(BK4819_GPIO_TX_VHF, band == BAND_VHF);
		BK4819_SetGpio(BK4819_GPIO_TX_UHF, uhf);
	} else {
		BK4819_SetGpio(BK4819_GPIO_TX_VHF, false);
		BK4819_SetGpio(BK4819_GPIO_TX_UHF, false);
		GPIO_Write(PIN_RX_FRONT, !uhf);
		BK4819_SetGpio(BK4819_GPIO_RX_UHF, uhf);
	}
}

/* ------------------------------------------------------------------------------------------- tones */
static void css_set(uint16_t tone)
{
	switch (TONE_Kind(tone)) {
	case TONE_CTCSS:
		BK4819_SetCtcss(tone, CALIB_CtcssLevel());
		break;
	case TONE_DCS_N:
	case TONE_DCS_I:
		BK4819_SetDcs(TONE_Golay(TONE_DcsCode(tone)), TONE_Kind(tone) == TONE_DCS_I, CALIB_DcsLevel());
		break;
	default:
		BK4819_CssOff();
		break;
	}
}

static BK4819_Tone_t css_kind(uint16_t tone)
{
	switch (TONE_Kind(tone)) {
	case TONE_CTCSS: return BK4819_TONE_CTCSS;
	case TONE_DCS_N: return BK4819_TONE_DCS_N;
	case TONE_DCS_I: return BK4819_TONE_DCS_I;
	default:         return BK4819_TONE_OFF;
	}
}

/* ------------------------------------------------------------------------------------------- receive */
static void audio(bool on)
{
	if (s_mute || s_cut || s_dmute)
		on = false;
	BK4819_SetAF(on ? (s_t.am ? BK4819_AF_AM : BK4819_AF_FM) : BK4819_AF_MUTE);
	IO_Amp(AUDIO_RX, on);
	IO_LedRx(on);
}

/* REG_73 bit 4: the AFC off for AM (as the UV-K5 open firmware and Open UV-5R Mini do) */
static void demod(bool am)
{
	uint16_t r = BK4819_ReadRegister(0x73);
	BK4819_WriteRegister(0x73, (uint16_t)(am ? r | 0x10u : r & ~0x10u));
}

/* Classic squelch (UV-32 WaveX): the reading against 78 + 12 x level, the same on every band */
static uint16_t classic_th(void)
{
	return (uint16_t)(78u + 12u * s_t.squelch);
}

static void squelch_levels(void)
{
	uint8_t o, c;

	if (gWxSqKind == SQ_CLASSIC) {
		BK4819_WriteRegister(BK4819_REG_78, 0x5046);
	} else {
		if (CALIB_Present())
			CALIB_Squelch(s_t.rx, s_t.squelch ? s_t.squelch : 1, &o, &c);
		else {
			o = (uint8_t)((-127 + 5 * (s_t.squelch ? s_t.squelch : 1) + 160) * 2);
			c = (uint8_t)(o - 6u);
		}
		o = (uint8_t)(o > s_att2 ? o - s_att2 : 0);    /* (0.1.2) the chip compares what it measures: under our */
		c = (uint8_t)(c > s_att2 ? c - s_att2 : 0);    /* attenuation, thresholds lower by as much (WR_Gain) */
		BK4819_WriteRegister(BK4819_REG_78, (uint16_t)(o << 8 | c));
	}
	BK4819_RxBand(s_t.rx);               /* REG_4F by band (NRFB), as its stock firmware */
}

/* open whatever is heard: the monitor, or squelch 0 without a receive tone. 0.1.7 (0.1.6 sheet 4.1): at squelch
 * 0 a tone or code was not asked for at all; now it is (as on the UV-32) */
static bool always_open(void)
{
	return s_monitor || (s_t.squelch == 0 && (!s_t.rx_tone || s_dnotone));
}

static void open_now(void)
{
	s_state = WR_RX_OPEN;
	s_close_n = s_fade_n = 0;
	s_cut = false;
	s_avg8 = (uint16_t)(s_rssi * 8u);
	audio(true);
}

static void close_now(void)
{
	s_state = WR_RX;
	s_open_n = 0;
	s_cut = false;
	/* 0.1.4 (0.1.3 test: tones "partially working, audio gets through when it shouldn't"): the tone heard on
	 * the last signal stayed believed for 200 ms after it, so another station with a wrong tone keying up then was
	 * played. Each signal now has to bring its own tone */
	if (s_t.rx_tone && !s_dnotone) {
		s_tone_ok = false;
		s_tone_n = s_tone_miss = 0;
	}
	audio(false);
}

void WR_Tune(const WxTune *t)
{
	if (s_state == WR_TX)
		return;
	s_t = *t;
	s_t.rx_tone = TONE_Normalise(s_t.rx_tone);
	s_t.tx_tone = TONE_Normalise(s_t.tx_tone);
	s_tunes++;
	BK4819_SetFrequency((uint32_t)((int32_t)s_t.rx + s_doff));
	BK4819_SetFilterBandwidth(s_t.narrow || s_t.am);
	demod(s_t.am);
	BK4819_SetVolume(gWxVolume);
	front_end(band_of(s_t.rx), false);
	BK4819_SetPa(0, 0);
	css_set(s_dnotone ? 0 : s_t.rx_tone);
	s_tone_ok = s_t.rx_tone == 0 || s_dnotone;
	s_tone_n = s_tone_miss = 0;
	s_open_n = s_close_n = 0;
	BK4819_RxOn();
	squelch_levels();
	s_settle = 4;                        /* 40 ms before the squelch is believed */
	s_cut = false;
	if (always_open())
		open_now();
	else
		close_now();
}

void WR_Tick(void)
{
	bool carrier;

	if (s_state == WR_TX)
		return;
	if (s_settle) {
		s_settle--;
		return;
	}
	s_raw = BK4819_GetRSSI();
	s_rssi = (uint16_t)(s_raw + s_att2);
	if (always_open()) {
		if (s_state != WR_RX_OPEN)
			open_now();
		return;
	}
	if (s_t.squelch == 0)
		carrier = true;                  /* 0.1.7: squelch 0 with a tone: only the tone decides */
	else if (gWxSqKind == SQ_CLASSIC)
		carrier = s_rssi >= (s_state == WR_RX_OPEN ? classic_th() - 8u : classic_th());
	else
		carrier = BK4819_SquelchOpen();
	/* (1.0, a tester: "if audio played was too loud audio dropped completely", normal talking fine) The chip also closes
	 * on noise, and speech wider than the receive filter (a loud talker, most of all into a Narrow channel) reads as
	 * noise: 150 ms of it shut the sound of a full signal. A signal over -105 dBm and still within 8 dB of
	 * what was being heard hasn't gone: kept open, 1 s at most without the chip agreeing. When a station stops its level
	 * falls, and the tail below works as before */
	if (carrier)
		s_held = 0;
	else if (s_state == WR_RX_OPEN && s_held < 100u && s_rssi + 16u > s_avg8 / 8u && s_rssi >= 110u
	         && gWxSqKind != SQ_CLASSIC) {
		s_held++;
		carrier = true;
	}
	/* tone squelch: heard 100 ms (a code 180 ms) to open, missing 200 ms to close (the decoders drop out briefly on
	 * weak signals).
	 * 0.1.5 (0.1.4 sheet 2.2-2.4: a wrong tone's roger beep and squelch noise still came through, and a
	 * wrong DCS code was played): 30 ms of "heard" was too little: the noise burst as a carrier drops and a beep can
	 * show it that long, and a code needs a whole word (171 ms) before its flag means anything. As the UV-32 (9.0c)
	 * reads REG_0C: the tone on bit 10, a code on 14, an inverted code on 15; the other station's tail on bit 11
	 * (55 Hz) on a tone channel and bit 10 (the turn-off code) on a code channel shuts at once */
	if (s_t.rx_tone && !s_dnotone) {
		bool dcs = TONE_Kind(s_t.rx_tone) != TONE_CTCSS;
		uint16_t r0c = BK4819_ReadRegister(0x0C);
		uint8_t need = dcs ? 18u : 10u;
		if (s_state == WR_RX_OPEN && (r0c & (dcs ? 0x0400u : 0x0800u))) {
			close_now();			/* the other station's tail: its noise burst and end beep not played */
			return;
		}
		if (BK4819_CssHeard(css_kind(s_t.rx_tone))) {
			s_tone_miss = 0;
			if (s_tone_n < need && ++s_tone_n == need)
				s_tone_ok = true;
		} else {
			s_tone_n = 0;
			if (!s_held && s_tone_miss < 20u && ++s_tone_miss == 20u)
				s_tone_ok = false;
		}
	}
	if (s_state == WR_RX) {
		/* 0.1.4: shut, the tone only counts while there is a carrier (the decoder's flag on noise armed it, and then
		 * any carrier opened) */
		if (!carrier && s_t.rx_tone && !s_dnotone) {
			s_tone_ok = false;
			s_tone_n = 0;
		}
		/* (0.1.7: 0.1.5 set the decoder up again here after every signal, with the receiver running. Stock never does:
		 * it sets it once, before the receiver starts. Taken out) */
		s_open_n = carrier ? (uint8_t)(s_open_n + 1u) : 0;
		if (s_open_n >= (gWxSqKind == SQ_CLASSIC ? 2u : 3u) && s_tone_ok)
			open_now();
		return;
	}
	/* open: the tail. The audio is cut as soon as the carrier has looked gone for 30 ms with the reading 8 dB under
	 * what was being heard, so the noise burst after a station stops is not played; the state stays open until the
	 * squelch has been shut for 150 ms (Factory) or 60 ms (Classic), so a dip in a fading voice is not a close. */
	if (carrier && !s_held)
		s_avg8 = (uint16_t)(s_avg8 - s_avg8 / 8u + s_rssi);
	if (!carrier && s_rssi + 16u <= s_avg8 / 8u) {
		if (s_fade_n < 255u)
			s_fade_n++;
	} else
		s_fade_n = 0;
	if ((s_fade_n >= 3u) != s_cut) {
		s_cut = s_fade_n >= 3u;
		audio(true);
	}
	s_close_n = carrier ? 0 : (uint8_t)(s_close_n + 1u);
	if (s_close_n >= (gWxSqKind == SQ_CLASSIC ? 6u : 15u) || !s_tone_ok)
		close_now();
}

WrState_t WR_State(void) { return s_state; }
bool      WR_Open(void)  { return s_state == WR_RX_OPEN; }
/* (0.2.0) while the receiver looks at the weather channel for a moment (wxalert.c), the meters, the squelch's lamp and
 * what waits for a quiet channel don't see that station */
static bool s_cover;
void      WR_Cover(bool on) { s_cover = on; }
uint16_t  WR_Rssi(void)  { return s_cover ? 60u : s_rssi; }
int       WR_Dbm(void)   { return s_cover ? -130 : (int)s_rssi / 2 - 160; }
bool      WR_MonitorOn(void) { return s_monitor; }
uint16_t  WR_ChipId(void) { return s_chip; }

/* (0.2.3) THE TONE SCAN, for every page that reads a tone (Can't talk?, Counter, Tone scan, the Repeater finder and check,
 * Channel check). a tester, 0.2.1: Can't talk? said 77.0 while the other radio sent 100.0. The chip keeps the last
 * tone it measured in REG_68 / 69, and we read that every 10 ms and took "the same twice" for sure: an old value was
 * believed 20 ms after a call began. Now a call has to last CS_FIRST before the first look, the looks are CS_EVERY
 * apart, and a value that was already there when the call began counts only once it has stood for CS_OLD. */
#define CS_FIRST 300u
#define CS_EVERY 200u
#define CS_OLD   1000u
static uint32_t s_cs_t, s_cs_last, s_cs_seen, s_cs_was;
static bool     s_cs_run;

static uint32_t cs_raw(BK4819_Tone_t *k)     /* what the chip shows now, its kind on top; 0: still measuring */
{
	uint32_t v = 0;
	*k = BK4819_CssScanRead(&v);
	return *k == BK4819_TONE_OFF ? 0 : v | (uint32_t)(*k == BK4819_TONE_CTCSS ? 1u : 2u) << 24;
}

void WR_CssScan(void)
{
	BK4819_CssScanStart();
	s_cs_run = false;
}

uint16_t WR_CssTake(bool there)
{
	uint32_t now = SYSTEM_Ms(), v;
	BK4819_Tone_t k;

	if (!there || (s_cs_run && now - s_cs_seen > 500u)) {
		s_cs_run = false;                    /* no signal, or nobody asked for a while: the next call starts over */
		if (!there)
			return 0;
	}
	s_cs_seen = now;
	if (!s_cs_run) {
		s_cs_run = true;
		s_cs_t = now;
		s_cs_last = now + CS_FIRST - CS_EVERY;
		s_cs_was = cs_raw(&k);
		return 0;
	}
	if ((int32_t)(now - s_cs_last) < (int32_t)CS_EVERY)
		return 0;
	s_cs_last = now;
	v = cs_raw(&k);
	if (v != s_cs_was)
		s_cs_was = 0;                        /* the chip has measured since: what it shows is this call's */
	else if (v && now - s_cs_t < CS_OLD)
		return 0;
	if (!v)
		return 0;
	v &= 0xFFFFFFu;
	return k == BK4819_TONE_CTCSS ? TONE_FromCtcss(v) : TONE_FromDcsWord(v);
}

/* (0.2.3) how strong f is with our attenuation at its most: for COUNTER's check. The receiver is left there, muted */
uint16_t WR_Probe(uint32_t f, int8_t gain)
{
	WxTune t = { 0 };
	unsigned sum = 0;

	if (s_state == WR_TX)
		return 0;
	t.rx = f;
	t.squelch = 9;
	WR_Mute(true);
	WR_Tune(&t);
	WR_Gain(gain);
	SYSTEM_DelayMs(12);
	for (int i = 0; i < 4; i++) {
		SYSTEM_DelayMs(2);
		sum += BK4819_GetRSSI();
	}
	return (uint16_t)(sum / 4u);
}

bool WR_Carrier(void)
{
	if (s_state == WR_TX || s_settle || s_cover)
		return false;
	if (gWxSqKind == SQ_CLASSIC)
		return BK4819_GetRSSI() + s_att2 >= classic_th();
	return BK4819_SquelchOpen() || s_state == WR_RX_OPEN;
}

void WR_Monitor(bool on)
{
	if (on == s_monitor)
		return;
	s_monitor = on;
	if (s_state == WR_TX)
		return;
	if (on)
		open_now();
	else if (!always_open())
		close_now();
}

/* 0.1.7, TOOLS > Tone check: what decides: bit 0 a signal, 1 the chip hears the tone or code asked for, 2 it hears the
 * end tone, 3 open, 4 the monitor holds it open, 5 TEXT has the tone check off, 6 no receive tone set */
uint8_t WR_ToneWhy(uint16_t *r0c, uint16_t *tone)
{
	uint16_t r = BK4819_ReadRegister(0x0C);
	bool dcs = TONE_Kind(s_t.rx_tone) != TONE_CTCSS;

	*r0c = r;
	*tone = s_t.rx_tone;
	return (uint8_t)((WR_Carrier() ? 1u : 0u) | (s_t.rx_tone && BK4819_CssHeard(css_kind(s_t.rx_tone)) ? 2u : 0u)
	                 | (s_t.rx_tone && (r & (dcs ? 0x0400u : 0x0800u)) ? 4u : 0u) | (s_state == WR_RX_OPEN ? 8u : 0u)
	                 | (s_monitor ? 16u : 0u) | (s_dnotone ? 32u : 0u) | (!s_t.rx_tone ? 64u : 0u));
}

void WR_Mute(bool on)
{
	s_mute = on;
	if (s_state != WR_TX)
		audio(s_state == WR_RX_OPEN);
}

/* TEXT (txtradio.c). The data warble off the speaker (the squelch goes on deciding the rest), and how the receiver
 * listens for data: off10 moves the receive frequency only (TEXT-PROTOCOL.md 9.3: two radios' crystals can be some
 * hundred Hz apart), no_tone leaves the sub-audio decoder out (inside the TEXT app; on home the side's tone squelch
 * stays). The transmitter always sends on the exact frequency. A change sets the receiver up again. */
void WR_DataMute(bool on)
{
	if (on == s_dmute)
		return;
	s_dmute = on;
	if (s_state != WR_TX)
		audio(s_state == WR_RX_OPEN);
}

void WR_DataRx(int16_t off10, bool no_tone)
{
	if (off10 == s_doff && no_tone == s_dnotone)
		return;
	s_doff = off10;
	s_dnotone = no_tone;
	if (s_state != WR_TX && s_t.rx)
		WR_Tune(&s_t);
}

uint16_t WR_Tunes(void) { return s_tunes; }
uint32_t WR_TunedRx(void) { return s_t.rx; }

/* ------------------------------------------------------------------------------------------- the receiver's gain (0.1.2)
 * The chip's AGC as its start-up set it (REG_7E bit 15 clear: the gain table REG_10-14), or fixed (bit 15 set with
 * index 3: REG_13 alone sets the gain) at a step of our own ladder: the LNA first (REG_13 bits 7:5), then the mixer
 * (4:3), then the PGA (2:0); the LNA's short gain (9:8) stays at 0 dB. The stage gains are the ones the BK4819's
 * register notes give (as the UV-K5 firmwares' AM fix uses them: OneOfEleven, egzumer; Open UV-5R Mini's radio.c).
 * Step 0 is the NRFB radios' own REG_13 (0x03DE); each step's attenuation is counted from it. FOX's attenuator uses it
 * (WR_Gain), and the AM fix. While the gain is fixed lower, the attenuation is added back to the reading (WR_Rssi,
 * WR_Dbm, the Classic squelch) and taken off the chip's squelch thresholds (REG_78), so the squelch, the meters and
 * the logs see the signal as it is; WR_RawRssi is the reading as measured. */
static const struct { uint16_t r13; uint8_t att; } GAIN[] = {
	{ 0x03DE, 0 },  { 0x03BE, 2 },  { 0x039E, 4 },  { 0x037E, 7 },  { 0x035E, 12 }, { 0x033E, 17 }, { 0x031E, 22 },
	{ 0x0316, 25 }, { 0x030E, 28 }, { 0x0306, 30 }, { 0x0305, 33 }, { 0x0304, 36 }, { 0x0303, 42 }, { 0x0302, 48 },
	{ 0x0301, 54 }, { 0x0300, 60 },
};
#define GAIN_N ((int8_t)(sizeof GAIN / sizeof GAIN[0]))

void WR_Gain(int8_t step)
{
	uint16_t r7e;

	if (step >= GAIN_N)
		step = (int8_t)(GAIN_N - 1);
	if (step < -1)
		step = -1;
	if (step == s_gain)
		return;
	r7e = (uint16_t)(BK4819_ReadRegister(BK4819_REG_7E) & 0x0FFFu);
	if (s_gain < 0)
		s_r13 = BK4819_ReadRegister(BK4819_REG_13);                 /* as BK4819_Init left it */
	if (step < 0) {
		BK4819_WriteRegister(BK4819_REG_13, s_r13);
		BK4819_WriteRegister(BK4819_REG_7E, (uint16_t)(r7e | 0x3000u));   /* the AGC on, its top index 3 */
		s_att2 = 0;
	} else {
		BK4819_WriteRegister(BK4819_REG_13, GAIN[step].r13);
		BK4819_WriteRegister(BK4819_REG_7E, (uint16_t)(r7e | 0xB000u));   /* fixed at index 3: REG_13 */
		s_att2 = (uint8_t)(GAIN[step].att * 2u);
	}
	s_gain = step;
	if (s_state != WR_TX)
		squelch_levels();
}

int8_t   WR_GainStep(void) { return s_gain; }
int8_t   WR_GainSteps(void) { return GAIN_N; }
uint8_t  WR_GainAtt(int8_t step) { return step >= 0 && step < GAIN_N ? GAIN[step].att : 0u; }
uint16_t WR_RawRssi(void) { return s_raw; }

void WR_Init(void)
{
	IO_Init();
	GPIO_ConfigOutput(PIN_RX_FRONT, true);
	s_chip = BK4819_ReadRegister(0x00);
	s_state = WR_RX;
}

/* ------------------------------------------------------------------------------------------- transmit */
/* The WaveX Mini transmit plan. The whole occupied bandwidth stays inside the band: the carrier and half a channel on
 * each side (12.5 kHz wide, 6.25 kHz narrow).
 *   144-148 MHz (2 m).
 *   430-450 MHz (70 cm). 420-430 MHz is left out: it is not available to amateurs in every part of the US
 *     (47 CFR 97.303(m)(1)), and a hand-held can't tell where it is.
 *   GMRS: 462.5500-462.7250 MHz every 12.5 kHz (channels 1-7 and 15-22) and the repeater inputs 467.550-467.725 MHz
 *     every 25 kHz. Not the 467 interstitial channels 8-14 (467.5625-467.7125): a hand-held may send 0.5 W ERP there
 *     (47 CFR 95.1767), less than this radio does at Low. */
/* TX range (0.1.1): Ham + GMRS is the plan above; Listen only sends nothing; Full is the radio's own factory limits
 * (the four BCD MHz pairs at 0xF230, the ones stock tells a programming cable: 136-174, 400-520, 220-260 and 350-355 on
 * the radios read so far), each channel whole inside one of them and inside a transmit path. Whatever the range,
 * WR_TxRefusal still asks for a transmit path (136-174 MHz VHF, 400-520 MHz UHF: stock's limits; not the airband,
 * 200-400 MHz, below 136 or above 520), FM (never AM) and a PA calibration value from the calibration's own tables.
 * 0xF230 is what stock tells a programming cable, not a limit stock itself keeps, so Full never trusts it alone (0.1.1,
 * the review's S2). With no valid factory limits Full uses the Ham + GMRS plan. Until app.c sets it: Ham + GMRS. */
static uint8_t  s_range = TXRANGE_HAM;
static uint32_t s_lim[4][2];
static uint8_t  s_lim_n;

static bool     s_range_ok;            /* (0.1.1 review S1) the range has been chosen: until then nothing transmits */

void WR_SetTxRange(uint8_t range) { s_range = range <= TXRANGE_FULL ? range : TXRANGE_HAM; }
void WR_SetTxRangeChosen(bool chosen) { s_range_ok = chosen; }
uint8_t WR_TxRange(void) { return s_range; }

static unsigned bcd4(uint8_t hi, uint8_t lo)          /* two BCD bytes, MHz; 0 if not BCD */
{
	unsigned d[4] = { hi >> 4u, hi & 15u, lo >> 4u, lo & 15u };
	for (int i = 0; i < 4; i++)
		if (d[i] > 9u)
			return 0;
	return d[0] * 1000u + d[1] * 100u + d[2] * 10u + d[3];
}

void WR_SetFactoryLimits(const uint8_t *b)
{
	static const uint8_t AT[4] = { 1, 6, 11, 17 };   /* the pairs; bytes 0, 5, 10, 15 and 16 are not read (the cable's
	                                                  * "F" reply, as stock, sends 16-19 for the 4th: prog.c) */
	s_lim_n = 0;
	for (int i = 0; i < 4; i++) {
		unsigned lo = bcd4(b[AT[i]], b[AT[i] + 1]), hi = bcd4(b[AT[i] + 2], b[AT[i] + 3]);
		if (lo >= 18u && hi > lo && hi <= 1300u) {
			s_lim[s_lim_n][0] = lo * 100000u;
			s_lim[s_lim_n][1] = hi * 100000u;
			s_lim_n++;
		}
	}
}

uint8_t WR_FactoryLimit(uint8_t i, uint32_t *lo, uint32_t *hi)
{
	if (i >= s_lim_n)
		return 0;
	*lo = s_lim[i][0];
	*hi = s_lim[i][1];
	return 1;
}

/* The transmit paths (stock's bands, as Open UV-5R Mini traced them): GPIO3 VHF, GPIO4 UHF, each only where stock
 * transmits: 136-174 MHz and 400-520 MHz (0.1.1, the review's S2: before, VHF ran to 200 MHz and UHF had no top, so a
 * radio whose 0xF230 said 400-1300 would have keyed the UHF PA at 869 or 1296 MHz). None below 136 MHz (the airband
 * and lower: and no CB), none at 174-400 MHz (stock turns both PA paths off at 200-300; nothing is calibrated at
 * 350), none above 520. */
static const uint32_t TX_PATH[2][2] = { { 13600000u, 17400000u }, { 40000000u, 52000000u } };

bool WR_TxPath(uint32_t f)
{
	return (f >= TX_PATH[0][0] && f <= TX_PATH[0][1]) || (f >= TX_PATH[1][0] && f <= TX_PATH[1][1]);
}

/* A range (10 Hz) cut down to transmit path c (0 VHF, 1 UHF): false if it doesn't reach it (Settings > TX bands shows
 * each piece Full really sends on) */
bool WR_TxCapPath(uint8_t c, uint32_t *lo, uint32_t *hi)
{
	uint32_t a, z;
	if (c > 1u)
		return false;
	a = *lo > TX_PATH[c][0] ? *lo : TX_PATH[c][0];
	z = *hi < TX_PATH[c][1] ? *hi : TX_PATH[c][1];
	if (z <= a)
		return false;
	*lo = a;
	*hi = z;
	return true;
}

/* A range (10 Hz) cut down to the first transmit path it reaches: false if it reaches none */
bool WR_TxCap(uint32_t *lo, uint32_t *hi)
{
	for (unsigned c = 0; c < 2; c++) {
		uint32_t a = *lo > TX_PATH[c][0] ? *lo : TX_PATH[c][0];
		uint32_t z = *hi < TX_PATH[c][1] ? *hi : TX_PATH[c][1];
		if (z > a) {
			*lo = a;
			*hi = z;
			return true;
		}
	}
	return false;
}

/* The PA value for sending at f (0.1.1, the review's S2). Open UV-5R Mini's CALIB_PaBias clamps a frequency past the
 * calibration's tables to their last row (anything from 530 MHz up gets the 520-529 MHz value, 178-199 MHz the 175
 * MHz one), which made "calibrated" true everywhere. For sending only the tables' own rows count: VHF 130-177.99 MHz
 * (3 MHz rows from 130), UHF 400-529.99 MHz (10 MHz rows from 400); elsewhere 0, which the gate refuses. */
static uint8_t pa_bias(uint32_t f, uint8_t power)
{
	if (!((f >= 13000000u && f < 17800000u) || (f >= 40000000u && f < 53000000u)))
		return 0;
	return CALIB_PaBias(f, power);
}

bool WR_TxAllowed(uint32_t f, bool narrow)
{
	uint32_t half = narrow ? 625u : 1250u;              /* 10 Hz */

	if (!s_range_ok || s_range == TXRANGE_LISTEN)
		return false;
	if (s_range == TXRANGE_FULL && s_lim_n) {
		for (unsigned i = 0; i < s_lim_n; i++)
			for (unsigned c = 0; c < 2; c++) {   /* each factory pair within each transmit path (the review's S2) */
				uint32_t lo = s_lim[i][0] > TX_PATH[c][0] ? s_lim[i][0] : TX_PATH[c][0];
				uint32_t hi = s_lim[i][1] < TX_PATH[c][1] ? s_lim[i][1] : TX_PATH[c][1];
				if (hi > lo + 2u * half && f >= lo + half && f <= hi - half)   /* (0.1.1: never f + half) */
					return true;
			}
		return false;
	}
	/* (1.0.4) at the ham bands' edges a wide channel is what a wide FM voice takes (16K0F3E: 8 kHz each side), not the
	 * 25 kHz raster's half: the repeater pair 147.390 / 147.990 was refused (testers) */
	half = narrow ? 625u : 800u;
	if (f >= 14400000u + half && f <= 14800000u - half)
		return true;
	if (f >= 43000000u + half && f <= 45000000u - half)
		return true;
	if (f >= 46255000u && f <= 46272500u && (f - 46255000u) % 1250u == 0)
		return true;
	if (f >= 46755000u && f <= 46772500u && (f - 46755000u) % 2500u == 0)
		return true;
	return false;
}

/* f inside one of the factory pairs as 0xF230 gives them, the whole channel: only to say why Full refuses ("No TX
 * path": the pair says yes, the radio has no transmit path there) */
static bool in_factory(uint32_t f, uint32_t half)
{
	for (unsigned i = 0; i < s_lim_n; i++)
		if (f >= s_lim[i][0] + half && f <= s_lim[i][1] - half)
			return true;
	return false;
}

/* Tools: talkaround sends on the receive frequency, reverse swaps the two. Only a side that sends somewhere else than
 * it hears is changed, and what comes out is checked by WR_TxRefusal like anything else. */
void WR_TxMode(WxTune *t, bool reverse, bool talkaround)
{
	if (!t->tx || t->tx == t->rx)
		return;
	if (talkaround)
		t->tx = t->rx;
	else if (reverse) {
		uint32_t f = t->rx;
		t->rx = t->tx;
		t->tx = f;
		t->am = band_of(t->rx) == BAND_AIR;
	}
}

const char *WR_TxRefusal(const WxTune *t)
{
	uint32_t f = t->tx;
	int b;
	uint8_t bias;

	if (!f)
		return "Receive only";
	if (f < 1800000u || f > 130000000u)             /* (0.1.1) outside the chip's 18-1300 MHz: a sum that wrapped, or junk */
		return "No TX here";
	if (!s_range_ok)                                /* (0.1.1 review S1) the first start's TX range screen not answered */
		return "Choose TX range";
	if (t->am)
		return "No TX in AM";
	if (s_range == TXRANGE_LISTEN)
		return "Listen only";
	if (!WR_TxAllowed(f, t->narrow))
		return s_range == TXRANGE_FULL && in_factory(f, t->narrow ? 625u : 1250u) ? "No TX path" : "No TX here";
	b = band_of(f);
	if (b == BAND_AIR || b == BAND_220 || !WR_TxPath(f))   /* every range: only through the VHF or UHF path */
		return "No TX path";
	if (!CALIB_Present())
		return "No calibration";
	bias = pa_bias(f, t->power);
	if (bias == 0 || bias == 0xFF)                  /* none, erased, or outside the calibration's tables */
		return "Not calibrated";
	return 0;
}

/* Mic gain (0.1.1, Settings > Transmit, as the DM-32's Mic TX): the calibration's microphone gain (0xF210) two steps of
 * the chip's gain up or down a level, 3 its own; kept within the bits the variant has */
static int s_mic_trim;

void WR_SetMic(uint8_t level)
{
	s_mic_trim = level >= 1u && level <= 5u ? ((int)level - 3) * 2 : 0;
}

bool WR_TxStart(const WxTune *t)
{
	int g;

	if (s_state == WR_TX || WR_TxRefusal(t))
		return false;
	s_cut = false;
	audio(false);
	demod(false);
	s_state = WR_TX;
	BK4819_SetFrequency(t->tx);
	BK4819_SetFilterBandwidth(t->narrow);
	front_end(band_of(t->tx), true);
	css_set(TONE_Normalise(t->tx_tone));
	g = (int)CALIB_MicGain() + s_mic_trim;
	if (g < 0)
		g = 0;
	BK4819_SetMicGain((uint8_t)(g > (int)gVariant.mic_mask ? (int)gVariant.mic_mask : g));
	BK4819_TxMute(false);
	BK4819_TxOn();
	BK4819_SetPa(pa_bias(t->tx, t->power), CALIB_PaGain(t->power));
	IO_LedTx(true);
	return true;
}

/* A tone sent instead of the microphone, inside a transmission already keyed (0.1.1: the roger beep, app.c): tone 1
 * at hz, the microphone out (REG_30 0xC3FA, as TEXT's Morse ID); 0 turns it off, the microphone back. Nothing when
 * not sending. */
static bool s_tone;

void WR_TxTone(uint16_t hz)
{
	if (s_state != WR_TX)
		return;
	if (hz) {
		BK4819_WriteRegister(0x71, BK4819_ToneWord(hz));
		BK4819_TxToneMode(true);
		BK4819_WriteRegister(0x70, 0xBC00);
		s_tone = true;
	} else if (s_tone) {
		BK4819_WriteRegister(0x70, 0x0000);
		BK4819_WriteRegister(0x71, 0);
		BK4819_TxToneMode(false);
		s_tone = false;
	}
}

void WR_TxEnd(void)
{
	if (s_state != WR_TX)
		return;
	BK4819_SetPa(0, 0);
	if (s_tone) {                                       /* a roger cut short: the tone off with the PA */
		BK4819_WriteRegister(0x70, 0x0000);
		BK4819_WriteRegister(0x71, 0);
		s_tone = false;
	}
	BK4819_CssOff();
	front_end(band_of(s_t.rx), false);
	IO_LedTx(false);
	s_state = WR_RX;
	WR_Tune(&s_t);
}
