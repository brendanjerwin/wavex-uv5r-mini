/* WaveX Mini / wavexradio.com: the FM radio's state machine (src/wavex/fm.c) on a PC, with Open UV-5R Mini's FM
 * receiver glue (fmrx.c), the radio and the screens replaced by stand-ins that record what was asked of them.
 *
 * Checks: the side key's start and stop; the FM watch (a signal or the monitor: FM quiet, the radio heard, home shown;
 * FM again 3 s after the radio is quiet, not before; a new signal starts the 3 s again); a transmission (the receiver
 * closed before it, opened again 3 s after it, never while it lasts); a start that fails; seeking (up, down, the band's
 * ends, once round, a second press stops it); typed and stepped frequencies in and out of range; presets; the station
 * name (RDS) only when one was decoded; the stored code.
 *
 *     ./build/fm_host
 */
#include <stdio.h>
#include <string.h>
#include "wavex/wx.h"
#include "platform/jl_sdk/fmrx.h"
#include "radio/rds.h"

/* ------------------------------------------------------------------------------------------- stand-ins */
static bool f_open, f_open_ok = true, f_stereo;
static int f_opens, f_closes, f_rssi = 30;
static uint32_t f_khz, f_mode;
static uint8_t f_vol = 99;
static uint32_t f_station_khz = 0;      /* FMRX_Tune finds a station here (0: nowhere) */
static bool r_open, r_mon, r_tx, r_muted;
static int heard, saves, notes, scan_stops;
static RdsInfo_t rds;

bool FMRX_Open(uint32_t khz, uint32_t mode)
{
	f_opens++;
	f_khz = khz;
	f_mode = mode;
	f_open = f_open_ok;
	return f_open;
}
void FMRX_Close(void) { f_closes++; f_open = false; }
bool FMRX_Tune(uint32_t khz) { f_khz = khz; return f_station_khz && khz == f_station_khz; }
static uint32_t f_org; static int f_orgs;
bool FMRX_Seek(uint32_t khz, uint32_t o) { if (o) { f_org = o; f_orgs++; } return FMRX_Tune(khz); }
void FMRX_SetVolume(uint8_t v) { f_vol = v; }
bool FMRX_Stereo(void) { return f_stereo; }
int FMRX_Rssi(void) { return f_rssi; }
const RdsInfo_t *RDS_Info(void) { return &rds; }
bool RDS_Poll(void) { return false; }
void WXT_Rds(void) {}                    /* (the clock time from RDS: tests/host/rds_host.c) */

void WR_Mute(bool on) { r_muted = on; }
bool WR_Open(void) { return r_open; }
bool WR_MonitorOn(void) { return r_mon; }
bool APP_Transmitting(void) { return r_tx; }
void APP_SaveSoon(void) { saves++; }
void SCAN_Stop(void) { scan_stops++; }
void UI_FmHeard(void) { heard++; }
void UI_Note(const char *m, uint16_t c) { (void)c; (void)m; notes++; }
WxOwn gOwn;

/* ------------------------------------------------------------------------------------------- the run */
static int fails;
static void check(const char *what, bool ok)
{
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok)
		fails++;
}

static void ticks(uint32_t ms) { for (uint32_t t = 0; t < ms; t += WX_TICK_MS) FM_Tick(); }

void PHONE_ForFm(void) { }                 /* (0.2.0) phone.c: Bluetooth stops first (tests/phone_emu.py) */

int main(void)
{
	/* off: nothing open, the radio not muted */
	check("off at first", !FM_On() && FM_State() == FM_OFF && f_opens == 0);
	check("100.0 MHz when nothing is stored", FM_Khz() == 100000u);
	FM_TxBegin();
	check("a transmission with FM off touches nothing", f_opens == 0 && f_closes == 0 && FM_State() == FM_OFF);

	/* not while sending */
	r_tx = true;
	FM_Start();
	check("FM_Start while sending: refused, nothing opened, a note", !FM_On() && f_opens == 0 && notes == 1);
	r_tx = false;
	notes = 0;

	/* the side key: on */
	FM_Start();
	check("start: the receiver open, DAC and receiver at the fast clock", f_opens == 1 && f_open
	      && f_mode == (FMRX_DAC | FMRX_RX | FMRX_FAST) && f_khz == 100000u);
	check("start: playing, the radio's audio off, the FM volume up", FM_State() == FM_PLAY && r_muted && f_vol == 10);
	check("start: a scan stops", scan_stops == 1);
	FM_Start();
	check("a second start does nothing", f_opens == 1);

	/* the FM watch: a signal */
	r_open = true;
	FM_Tick();
	check("a signal: FM quiet (volume 0), the radio heard, home shown", FM_State() == FM_HELD && f_vol == 0 && !r_muted
	      && heard == 1 && f_open);
	ticks(5000);
	check("held while the signal lasts (5 s)", FM_State() == FM_HELD && f_vol == 0);
	r_open = false;
	ticks(2990);
	check("not back before 3 s of quiet", FM_State() == FM_HELD);
	r_open = true;
	FM_Tick();
	r_open = false;
	ticks(2990);
	check("a new signal starts the 3 s again", FM_State() == FM_HELD);
	ticks(20);
	check("3 s after: FM plays again, the radio muted", FM_State() == FM_PLAY && r_muted && f_vol == 10);
	check("held and back without closing the receiver", f_closes == 0 && f_opens == 1);
	/* the monitor counts as a signal */
	r_mon = true;
	FM_Tick();
	check("the monitor: FM quiet, the radio heard", FM_State() == FM_HELD && !r_muted);
	r_mon = false;
	ticks(3000);
	check("monitor off, 3 s: FM again", FM_State() == FM_PLAY);

	/* a transmission */
	FM_TxBegin();
	r_tx = true;
	check("PTT: the receiver closed before sending, the radio's audio back", f_closes == 1 && !f_open && !r_muted
	      && FM_State() == FM_TX);
	ticks(60000);
	check("never opened again while sending (60 s)", f_opens == 1 && FM_State() == FM_TX);
	r_tx = false;
	ticks(2990);
	check("not before 3 s after the transmission", f_opens == 1);
	ticks(20);
	check("3 s after: opened again and playing", f_opens == 2 && f_open && FM_State() == FM_PLAY && r_muted);
	/* a transmission, then a signal: the 3 s count from the end of both */
	FM_TxBegin();
	r_tx = true;
	ticks(1000);
	r_tx = false;
	r_open = true;
	ticks(4000);
	r_open = false;
	ticks(2990);
	check("after a transmission and then a signal: still closed until 3 s of quiet", f_opens == 2 && FM_State() == FM_TX);
	ticks(20);
	check("then open again", f_opens == 3 && FM_State() == FM_PLAY);

	/* the side key: off */
	FM_Stop();
	check("stop: closed, off, the radio's audio back, saved", f_closes == 3 && !f_open && FM_State() == FM_OFF
	      && !r_muted && saves > 0);
	FM_Stop();
	check("a second stop does nothing", f_closes == 3);
	ticks(5000);
	check("off stays off", f_opens == 3);

	/* a start that fails */
	f_open_ok = false;
	notes = 0;
	FM_Start();
	check("a failed start: off, the radio's audio back, a note", FM_State() == FM_OFF && !r_muted && notes == 1
	      && FM_Failed());
	f_open_ok = true;
	FM_Start();
	check("then a good one", FM_State() == FM_PLAY && !FM_Failed());
	/* reopening after a transmission fails */
	FM_TxBegin();
	f_open_ok = false;
	ticks(3010);
	check("reopening after TX fails: off, the radio's audio back", FM_State() == FM_OFF && !r_muted);
	f_open_ok = true;
	FM_Start();

	/* frequencies: typed, stepped, out of range */
	FM_Tune(100700u);
	check("100.7 tuned", FM_Khz() == 100700u && f_khz == 100700u);
	FM_Tune(63950u);
	check("below 64 MHz: refused", FM_Khz() == 100700u);
	FM_Tune(108050u);
	check("above 108 MHz: refused", FM_Khz() == 100700u);
	FM_Tune(64000u);
	check("64.0 MHz: the receiver's lowest", FM_Khz() == 64000u);
	FM_Tune(108000u);
	check("108.0 MHz: the highest", FM_Khz() == 108000u);
	check("the stored code round trip", FM_CodeToKhz(FM_KhzToCode(93300u)) == 93300u && FM_KhzToCode(63000u) == 0
	      && FM_KhzToCode(64000u) == 1);

	/* seeking: up to a station */
	FM_Tune(100000u);
	f_station_khz = 100700u;
	FM_Seek(1);
	check("seek up: seeking", FM_Seeking());
	check("seek: silent meanwhile", f_vol == 0);
	FM_SetVolume(9);
	check("seek: the volume key keeps it silent", f_vol == 0);
	f_orgs = 0;
	FM_Tick();
	FM_Tick();
	check("seek: the library is told once where it began", f_orgs == 1 && f_org == 100000u);
	ticks(100);
	check("seek up: stops on the station (100.7)", !FM_Seeking() && FM_Khz() == 100700u);
	check("seek done: the sound is back", f_vol == 9);
	f_station_khz = 99100u;
	FM_Seek(-1);
	ticks(200);
	check("seek down: 99.1", !FM_Seeking() && FM_Khz() == 99100u);
	/* round the band's ends */
	FM_Tune(107900u);
	f_station_khz = 88100u;
	FM_Seek(1);
	ticks(200);
	check("seek up past 108: from 87.5 on, stops on 88.1", !FM_Seeking() && FM_Khz() == 88100u);
	FM_Tune(87900u);
	f_station_khz = 107500u;
	FM_Seek(-1);
	ticks(200);
	check("seek down past 87.5: from 108 down, stops on 107.5", !FM_Seeking() && FM_Khz() == 107500u);
	/* nothing anywhere: once round, then stop where it began */
	f_station_khz = 0;
	FM_Tune(95000u);
	FM_Seek(1);
	ticks(3000);
	check("no station: once round the band, back where it began", !FM_Seeking() && FM_Khz() == 95000u);
	/* from between two steps (99.25): still ends after one round, and stops on the steps' stations */
	FM_Tune(99250u);
	FM_Seek(1);
	ticks(3000);
	check("no station, from 99.25: it ends", !FM_Seeking());
	FM_Tune(99250u);
	f_station_khz = 99200u;
	FM_Seek(-1);
	ticks(20);
	check("seek down from 99.25: 99.2", !FM_Seeking() && FM_Khz() == 99200u);
	f_station_khz = 0;
	FM_Tune(95000u);
	FM_Seek(1);
	ticks(50);
	FM_Seek(1);
	check("a second press stops the search, the sound is back", !FM_Seeking() && f_vol == 9);
	/* a signal while seeking: held, the search stopped */
	FM_Tune(95000u);
	FM_Seek(1);
	r_open = true;
	FM_Tick();
	check("a signal while seeking: held, no more seeking", FM_State() == FM_HELD && !FM_Seeking());
	r_open = false;
	ticks(3000);
	FM_Seek(1);
	FM_Stop();
	check("seek when off: nothing", (FM_Seek(1), !FM_Seeking()));
	FM_Start();

	/* presets */
	FM_Tune(93300u);
	FM_SavePreset(0);
	FM_Tune(105300u);
	FM_SavePreset(4);
	check("presets kept", FM_Preset(0) == 93300u && FM_Preset(4) == 105300u && FM_Preset(1) == 0);
	FM_SavePreset(5);
	check("no sixth preset", FM_Preset(5) == 0);

	/* the station name: only when the decoder has one */
	memset(&rds, 0, sizeof rds);
	memcpy(rds.ps, "        ", 8);
	check("no PI yet: no name", FM_Station() == 0);
	rds.pi = 0x1234;
	check("PI but no name yet: no name", FM_Station() == 0);
	memcpy(rds.ps, "WAVE FM ", 8);
	check("a name: as heard, the trailing space cut", FM_Station() && strcmp(FM_Station(), "WAVE FM") == 0);
	r_open = true;
	FM_Tick();
	check("held: no name shown", FM_Station() == 0);
	r_open = false;
	ticks(3000);

	/* stereo and level only while playing */
	f_stereo = true;
	check("stereo while playing", FM_Stereo());
	FM_TxBegin();
	check("no stereo while closed", !FM_Stereo() && FM_Rssi() == 0);
	FM_Stop();

	printf(fails ? "FAILED %d\n" : "ok   all FM checks passed\n", fails);
	return fails != 0;
}
