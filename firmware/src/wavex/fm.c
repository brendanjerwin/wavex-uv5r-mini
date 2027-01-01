/* WaveX Mini / wavexradio.com: the FM broadcast radio. Our own code, on Open UV-5R Mini's FM receiver glue
 * (src/open/platform/jl_sdk/fmrx.c, their licence) and JieLi's FM and DAC libraries (Apache-2.0, LICENSE-jieli.txt).
 *
 * The side key below B (three lines, KEY_EQUALS in the code) starts and stops it, as stock does: a short press. Held, it is
 * the monitor as before. The FM app (apps.c) shows it: seek with UP / DOWN, a frequency typed in, five presets.
 *
 * FM watch: while FM plays, the radio goes on listening on the side shown (and on the dual-watch side). Its own audio is
 * off (WR_Mute), its squelch still decides. When a signal opens it (or the monitor), FM goes quiet (volume 0, the receiver
 * still running) and the radio has the speaker: FM_HELD. Three seconds after the radio is quiet again, FM plays again.
 * A transmission closes the FM receiver first (FM_TxBegin, called by app.c only once its transmit checks have passed,
 * right before it starts sending; as Open UV-5R Mini's FM radio and stock close FM for a transmission), and FM opens
 * again three seconds after the radio is quiet. Nothing here can start a transmission or change what app.c allows.
 *
 * Audio: FM through the MCU's DAC (fmrx.c turns the amp on for it: IO_Amp AUDIO_FM), the radio through the BK4819
 * (radio.c: AUDIO_RX); the amp is on while either has it, so muting one side never cuts the other. */
#include "wavex/wx.h"
#include "wavex/ext.h"
#include "platform/jl_sdk/fmrx.h"
#include "radio/rds.h"
#include "wavex/wxtime.h"

#define RESUME_MS   3000u
#define SEEK_KHZ    100u
#define SEEK_LO     87500u          /* the broadcast band a seek goes round; a typed frequency may be lower (fmrx: 64 MHz) */
#define SEEK_HI     108000u

static uint8_t  s_state;            /* FM_OFF, FM_PLAY, FM_HELD, FM_TX */
static bool     s_open;             /* the receiver is open (FMRX_Open said yes) */
static uint32_t s_quiet;            /* ms the radio has been quiet while held */
static int8_t   s_seek;             /* 0, +1 up, -1 down */
static uint32_t s_seek_from, s_seek_org;   /* s_seek_org: told to the library with the next step (0: told) */
static uint8_t  s_seek_n;           /* steps left: once round, also from a frequency between two steps */
static bool     s_failed;           /* the last start did not work (shown in the app) */

/* fmrx.c hands an app's decoded voice to an audio link to a phone; WaveX Mini has none */
void AUDIO_Pcm8k(const int16_t *x, uint32_t n) { (void)x; (void)n; }

/* ------------------------------------------------------------------------------------------- settings */
uint32_t FM_CodeToKhz(uint16_t c) { return c ? FMRX_MIN_KHZ + (uint32_t)(c - 1u) * 50u : 0; }

uint16_t FM_KhzToCode(uint32_t khz)
{
	if (khz < FMRX_MIN_KHZ || khz > FMRX_MAX_KHZ)
		return 0;
	return (uint16_t)((khz - FMRX_MIN_KHZ) / 50u + 1u);
}

uint32_t FM_Khz(void)
{
	uint32_t k = FM_CodeToKhz(gOwn.fm_code);
	return k ? k : 100000u;
}

uint8_t FM_Volume(void) { return gOwn.fm_vol >= 1 && gOwn.fm_vol <= 15 ? gOwn.fm_vol : 10; }

/* ------------------------------------------------------------------------------------------- the receiver */
static bool rx_open(void)
{
	FMRX_SetVolume(FM_Volume());
	s_open = FMRX_Open(FM_Khz(), FMRX_DAC | FMRX_RX | FMRX_FAST);
	s_failed = !s_open;
	return s_open;
}

static void rx_close(void)
{
	if (s_open)
		FMRX_Close();
	s_open = false;
	s_seek = 0;
}

/* silent while it searches: each step retunes, and what came out in between was a repeated high tone (testers) */
static void vol_put(void)
{
	FMRX_SetVolume(s_seek ? 0 : FM_Volume());
}

static void play(void)
{
	WR_Mute(true);                  /* the radio's audio off; its squelch is still watched */
	FMRX_SetVolume(FM_Volume());
	s_state = FM_PLAY;
}

static void hold(void)
{
	FMRX_SetVolume(0);
	s_seek = 0;
	WR_Mute(false);                 /* the radio has the speaker */
	s_quiet = 0;
	s_state = FM_HELD;
	UI_FmHeard();                   /* home, as it receives */
}

void FM_Start(void)
{
	if (s_state != FM_OFF)
		return;
	if (APP_Transmitting()) {           /* not while sending: the receiver and its clock change wait for the radio */
		UI_Note("Not while sending", C_ORANGE);
		return;
	}
	SCAN_Stop();
	PHONE_ForFm();                      /* (0.2.0) one radio block for both: the phone link waits until FM is off */
	WR_Mute(true);
	if (!rx_open()) {
		WR_Mute(false);
		UI_Note("FM didn't start", C_RED);
		return;
	}
	play();
	if (WR_Open() || WR_MonitorOn())
		hold();
}

void FM_Stop(void)
{
	if (s_state == FM_OFF)
		return;
	rx_close();
	s_state = FM_OFF;
	WR_Mute(false);
	APP_SaveSoon();
}

/* app.c, once a transmission's checks have passed and right before it starts sending */
void FM_TxBegin(void)
{
	if (s_state == FM_OFF)
		return;
	rx_close();
	WR_Mute(false);
	s_quiet = 0;
	s_state = FM_TX;
}

void FM_Tick(void)
{
	bool busy = APP_Transmitting() || WR_Open() || WR_MonitorOn();

	switch (s_state) {
	case FM_PLAY:
		if (busy) {
			hold();
			break;
		}
		if (s_seek && s_open) {     /* one step a tick; stops on a station, or once round the band */
			uint32_t f = FM_Khz(), org;
			if (f % SEEK_KHZ)       /* onto the steps */
				f = f / SEEK_KHZ * SEEK_KHZ + (s_seek < 0 ? SEEK_KHZ : 0u);
			if (s_seek > 0)
				f = f + SEEK_KHZ > SEEK_HI || f < SEEK_LO ? SEEK_LO : f + SEEK_KHZ;
			else
				f = f < SEEK_LO + SEEK_KHZ || f > SEEK_HI ? SEEK_HI : f - SEEK_KHZ;
			gOwn.fm_code = FM_KhzToCode(f);
			org = f == SEEK_LO || f == SEEK_HI ? f : s_seek_org;   /* round the band's end: a new origin */
			s_seek_org = 0;
			if (FMRX_Seek(f, org) || f == s_seek_from || !--s_seek_n) {
				s_seek = 0;
				vol_put();
				APP_SaveSoon();
			}
		}
		break;
	case FM_HELD:
		if (busy)
			s_quiet = 0;
		else if ((s_quiet += WX_TICK_MS) >= RESUME_MS)
			play();
		break;
	case FM_TX:
		if (busy)
			s_quiet = 0;
		else if ((s_quiet += WX_TICK_MS) >= RESUME_MS) {
			WR_Mute(true);
			if (rx_open())
				play();
			else {
				WR_Mute(false);
				s_state = FM_OFF;
				UI_Note("FM didn't start", C_RED);
			}
		}
		break;
	default:
		break;
	}
}

/* ------------------------------------------------------------------------------------------- the app's controls */
bool    FM_On(void) { return s_state != FM_OFF; }
uint8_t FM_State(void) { return s_state; }
bool    FM_Failed(void) { return s_failed; }
bool    FM_Seeking(void) { return s_seek != 0; }

void FM_Tune(uint32_t khz)
{
	uint16_t c = FM_KhzToCode(khz);
	if (!c)
		return;
	gOwn.fm_code = c;
	s_seek = 0;
	if (s_state == FM_PLAY)
		vol_put();
	if (s_open)
		(void)FMRX_Tune(FM_Khz());
	APP_SaveSoon();
}

void FM_Seek(int dir)
{
	if (s_state != FM_PLAY || !s_open)
		return;
	if (s_seek)
		s_seek = 0;                 /* a second press stops the search */
	else {
		s_seek = dir > 0 ? 1 : -1;
		s_seek_from = s_seek_org = FM_Khz();
		s_seek_n = (SEEK_HI - SEEK_LO) / SEEK_KHZ + 1u;
	}
	vol_put();
}

void FM_SetVolume(uint8_t v)
{
	gOwn.fm_vol = v < 1 ? 1 : v > 15 ? 15 : v;
	if (s_state == FM_PLAY)
		vol_put();
	APP_SaveSoon();
}

bool FM_Stereo(void) { return s_open && s_state == FM_PLAY && FMRX_Stereo(); }

int FM_Rssi(void) { return s_open ? FMRX_Rssi() : 0; }

/* the station's RDS name, once heard (8 characters, trailing spaces cut), or 0 */
const char *FM_Station(void)
{
	static char ps[9];
	const RdsInfo_t *r;
	int n;

	if (!s_open || s_state != FM_PLAY || s_seek)
		return 0;
	r = RDS_Info();
	if (!r || !r->pi)
		return 0;
	for (n = 0; n < 8 && r->ps[n]; n++)
		ps[n] = r->ps[n] >= ' ' && r->ps[n] < 0x7F ? r->ps[n] : ' ';
	while (n > 0 && ps[n - 1] == ' ')
		n--;
	ps[n] = 0;
	return n ? ps : 0;
}

/* RDS: what the FM interrupt gathered, decoded in the main loop (only while it plays and nothing else is going on) */
void FM_Poll(void)
{
	if (s_open && s_state == FM_PLAY && !s_seek) {
		(void)RDS_Poll();
		WXT_Rds();                  /* a clock time decoded: the radio's time of day (wxtime.c) */
	}
}

uint32_t FM_Preset(uint8_t i) { return i < FM_PRESETS ? FM_CodeToKhz(gOwn.fm_preset[i]) : 0; }

void FM_SavePreset(uint8_t i)
{
	if (i >= FM_PRESETS)
		return;
	gOwn.fm_preset[i] = gOwn.fm_code ? gOwn.fm_code : FM_KhzToCode(FM_Khz());
	APP_SaveSoon();
}
