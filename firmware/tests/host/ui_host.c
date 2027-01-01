/* WaveX Mini / wavexradio.com: the screens on a PC. src/wavex/{gfx,ui,apps,assets}.c with the radio, the app and the
 * stores replaced by settable stand-ins; every state of every screen drawn and written out as a 128 x 128 picture
 * (build/ui/NAME.ppm), through the same tile diff and window writes as on the radio (a model of the panel).
 * Also checks: the panel's picture equals the frame after every present; a frame with nothing changed sends nothing.
 *
 *     ./build/ui_host [build/ui]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wavex/wx.h"
#include "wavex/txp.h"
#include "wavex/txt.h"
#include "driver/bk4819.h"
#include "driver/keyboard.h"
#include "radio/tones.h"
#include "store/calib.h"
#include "store/channels.h"
#include "store/settings.h"
#include "variant.h"

/* ------------------------------------------------------------------------------------------- the panel */
static uint16_t lcd[128 * 128];
static int wx0, wy0, ww, wh, wn, sent_px;
static uint8_t pend;
static int pend_n;
void ST7735S_SetWindow(uint8_t x, uint8_t y, uint8_t w, uint8_t h) { wx0 = x; wy0 = y; ww = w; wh = h; wn = 0; pend_n = 0; }
static void put_px(uint16_t c)
{
	if (wn < ww * wh) {
		lcd[(wy0 + wn / ww) * 128 + wx0 + wn % ww] = c;
		sent_px++;
	}
	wn++;
}
void ST7735S_PushPixel(uint16_t c) { put_px(c); }
void ST7735S_End(void) {}
bool SPI1_Ok(void) { return getenv("UI_NO_DMA") == 0; }
void SPI1_Send(const uint8_t *p, uint32_t n)
{
	for (uint32_t i = 0; i < n; i++) {
		if (!pend_n) {
			pend = p[i];
			pend_n = 1;
		} else {
			put_px((uint16_t)(pend << 8 | p[i]));
			pend_n = 0;
		}
	}
}

/* ------------------------------------------------------------------------------------------- time, keys */
static uint32_t now_ms = 1000;
uint32_t SYSTEM_Ms(void) { return now_ms; }
uint32_t SYSTEM_Raw(void) { return now_ms * 375u; }   /* (0.1.3) APRS's AFSK clock */
void SYSTEM_DelayMs(uint32_t ms) { now_ms += ms; }

/* ------------------------------------------------------------------------------------------- the radio */
static bool r_open, r_carrier, r_mon, r_tx, r_calib = true, r_mem = true;
static int r_dbm = -130;
static uint8_t r_txside;
static uint8_t r_batt = 84;
static uint16_t r_cv = 792;
uint8_t gWxSqKind, gWxVolume = 10;
bool WR_Open(void) { return r_open; }
bool WR_Carrier(void) { return r_carrier || r_open; }
int WR_Dbm(void) { return r_dbm; }
uint16_t WR_Rssi(void) { return (uint16_t)((r_dbm + 160) * 2); }
bool WR_MonitorOn(void) { return r_mon; }
void WR_Monitor(bool on) { r_mon = on; }
uint16_t WR_ChipId(void) { return 0x4829; }
static uint8_t m_range = TXRANGE_HAM;           /* (0.1.1) the TX range, and sample factory limits */
uint8_t WR_TxRange(void) { return m_range; }
void WR_SetTxRange(uint8_t r) { m_range = r; }
static bool m_lim_one;                      /* one factory pair of 18-1300 MHz (the TX bands display nit) */
uint8_t WR_FactoryLimit(uint8_t i, uint32_t *lo, uint32_t *hi)
{
	static const uint32_t L[3][2] = { { 13600000u, 17400000u }, { 40000000u, 52000000u }, { 22000000u, 26000000u } };
	if (m_lim_one) {
		if (i)
			return 0;
		*lo = 1800000u;
		*hi = 130000000u;
		return 1;
	}
	if (i >= 3)
		return 0;
	*lo = L[i][0];
	*hi = L[i][1];
	return 1;
}
bool WR_TxPath(uint32_t f) { return (f >= 13600000u && f <= 17400000u) || (f >= 40000000u && f <= 52000000u); }
bool WR_TxCap(uint32_t *lo, uint32_t *hi)   /* as radio.c (0.1.1, review S2) */
{
	static const uint32_t P[2][2] = { { 13600000u, 17400000u }, { 40000000u, 52000000u } };
	for (unsigned c = 0; c < 2; c++) {
		uint32_t a = *lo > P[c][0] ? *lo : P[c][0], z = *hi < P[c][1] ? *hi : P[c][1];
		if (z > a) {
			*lo = a;
			*hi = z;
			return true;
		}
	}
	return false;
}
bool WR_TxCapPath(uint8_t c, uint32_t *lo, uint32_t *hi)   /* as radio.c */
{
	static const uint32_t P[2][2] = { { 13600000u, 17400000u }, { 40000000u, 52000000u } };
	uint32_t a, z;
	if (c > 1u)
		return false;
	a = *lo > P[c][0] ? *lo : P[c][0];
	z = *hi < P[c][1] ? *hi : P[c][1];
	if (z <= a)
		return false;
	*lo = a;
	*hi = z;
	return true;
}
void WR_SetMic(uint8_t level) { (void)level; }
static uint32_t m_tuned;                    /* where the newer apps put the receiver (WR_Tune) */
static int (*m_air)(uint32_t f);            /* made-up signals by frequency, for SCOPE and the finder (0: r_dbm) */
void WR_Tune(const WxTune *t) { m_tuned = t->rx; }
void WR_Mute(bool on) { (void)on; }
uint16_t WR_Tunes(void) { return 1; }
uint32_t WR_TunedRx(void) { return m_tuned; }
/* (0.1.2) the receiver's gain (radio.c's ladder, as there): the measured reading falls by the attenuation */
static int8_t m_gain = -1;
static const uint8_t M_ATT[16] = { 0, 2, 4, 7, 12, 17, 22, 25, 28, 30, 33, 36, 42, 48, 54, 60 };
void WR_Gain(int8_t step) { m_gain = step < -1 ? -1 : step > 15 ? 15 : step; }
int8_t WR_GainStep(void) { return m_gain; }
int8_t WR_GainSteps(void) { return 16; }
uint8_t WR_GainAtt(int8_t step) { return step >= 0 && step < 16 ? M_ATT[step] : 0; }
uint16_t WR_RawRssi(void) { return (uint16_t)((r_dbm - WR_GainAtt(m_gain) + 160) * 2); }
uint16_t BK4819_GetRSSI(void) { return m_air ? (uint16_t)((m_air(m_tuned) + 160) * 2) : WR_Rssi(); }
static uint16_t (*m_tone)(uint32_t f);      /* the made-up tone heard there (radio/tones.h), 0 none */
void BK4819_CssScanStart(void) {}
BK4819_Tone_t BK4819_CssScanRead(uint32_t *v)
{
	uint16_t t = m_tone ? m_tone(m_tuned) : 0;
	if (!t || TONE_Kind(t) != TONE_CTCSS)
		return BK4819_TONE_OFF;
	*v = t;                                  /* 0.1 Hz, as the scan gives it */
	return BK4819_TONE_CTCSS;
}
/* the external flash: two models, one per owner (ui_uniq.inc: TIME MACHINE's space and the kept scores; ui_zones.inc:
 * the channels, the zone table, the journal); a write anywhere else counts as outside in ZONES' model */
void uq_flash_read(uint32_t a, uint8_t *b, uint32_t n);
void uz_flash_read(uint32_t a, uint8_t *b, uint32_t n);
int uq_owns(uint32_t a);
int so_owns(uint32_t a);                    /* ui_sound.inc: the pictures' slots, a weather warning at the modem */
void so_read(uint32_t a, uint8_t *b, uint32_t n);
int so_bk_read(uint8_t r);
uint16_t so_flags(uint16_t mask);
static int sg_owns(uint32_t a) { return a >= 0x1FC000u && a < 0x1FD000u; }   /* the signalling apps' settings: blank, writes dropped */
static uint8_t h_pic[0x8000];
static bool h_pic_on;
void EXTFLASH_Read(uint32_t a, uint8_t *b, uint32_t n)
{
	if (a >= 0x0C0000u && a + n <= 0x0C8000u) {      /* the power-on picture (0.2.0) */
		if (h_pic_on) memcpy(b, h_pic + (a - 0x0C0000u), n); else memset(b, 0xFF, n);
		return;
	}
	if (so_owns(a)) {
		so_read(a, b, n);
		return;
	}
	for (uint32_t i = 0; i < n; i++) {
		if (sg_owns(a + i))
			b[i] = 0xFF;
		else
			(uq_owns(a + i) ? uq_flash_read : uz_flash_read)(a + i, b + i, 1);
	}
}
/* (0.1.2) COUNTER: a radio keyed close by (10 Hz; 0 none), counted through the front end of its band, as the emulator */
uint16_t sg_bk_read(uint8_t r);
void sg_bk_write(uint8_t r, uint16_t v);
static uint32_t m_count_f;
static uint16_t m_r32;
static int m_cnt_n;
uint16_t BK4819_ReadRegister(uint8_t r)
{
	if (so_bk_read(r) >= 0)
		return (uint16_t)so_bk_read(r);
	if (r == 0x0D || r == 0x0E) {
		uint32_t f = m_count_f;
		if (!(m_r32 & 1u) || !f || (f >= 30000000u) != (m_tuned >= 30000000u))
			return r == 0x0D ? 0x8000u : 0;
		if (r == 0x0D)
			m_cnt_n++;
		f += (uint32_t)(m_cnt_n % 3) * 20u;               /* the counter wanders a little */
		return r == 0x0D ? (uint16_t)(f >> 16 & 0x7FFu) : (uint16_t)f;
	}
	return sg_bk_read(r);            /* the rest: the signalling apps' register file and modem (ui_sig.inc) */
}
void BK4819_WriteRegister(uint8_t r, uint16_t v) { if (r == 0x32) m_r32 = v; sg_bk_write(r, v); }
int CHANNEL_Save(uint16_t n, const Channel_t *c) { (void)n; (void)c; return 0; }
void BK4819_SetVolume(uint8_t v) { (void)v; }
bool CALIB_Present(void) { return r_calib; }
static bool m_lamp;                          /* the flashlight LED, as io.c keeps it */
void IO_Lamp(bool on) { m_lamp = on; }
bool IO_LampIsOn(void) { return m_lamp; }
uint8_t BATT_Percent(void) { return r_batt; }
bool BATT_Empty(void) { return r_batt == 0; }
static int r_cv_n;                          /* times asked: the voice says the battery */
uint16_t BATT_CentiVolts(void) { r_cv_n++; return r_cv; }

/* ------------------------------------------------------------------------------------------- the app */
WxSide  gSide[2];
uint8_t gActive, gListen;
WxOwn   gOwn;
bool    gLocked;
char    gEntry[10];
uint8_t gEntryN;
StockSettings_t gStock;
bool    gWxReverse, gWxTalkaround;
static const uint16_t STEPS[] = { 250, 500, 625, 1000, 1250, 2000, 2500, 5000, 10000 };
bool APP_Transmitting(void) { return r_tx; }
uint8_t APP_TxSide(void) { return r_txside; }
uint32_t APP_TotMs(void) { return 180000u; }
uint16_t APP_Step(uint8_t s) { return STEPS[gSide[s].step < 9 ? gSide[s].step : 4]; }
uint8_t APP_StepCount(void) { return 9; }
uint16_t APP_StepAt(uint8_t i) { return STEPS[i < 9 ? i : 4]; }
bool APP_MemoryOk(void) { return r_mem; }
void APP_SetLocked(bool on) { gLocked = on; }
bool APP_PttRaw(uint8_t w) { (void)w; return false; }
void APP_SaveNow(void) {}
void APP_SaveSoon(void) {}
#include "wavex/ext.h"
uint8_t APP_LightStep(void) { uint8_t bl = gStock.raw[SET_BACKLIGHT]; return bl > 4u ? 0 : bl == 4u && gX.light_long ? (uint8_t)(4u + gX.light_long) : bl; }
uint8_t APP_BrightPct(void) { static const uint8_t P[5] = { 100, 50, 25, 10, 75 }; return P[gOwn.bright]; }   /* as app.c */
void APP_BrightStep(int dir)
{
	static const uint8_t O[5] = { 3, 2, 1, BRIGHT_75, 0 };
	unsigned i = 0;
	while (i < 4u && O[i] != gOwn.bright)
		i++;
	gOwn.bright = O[(i + (dir > 0 ? 1u : 4u)) % 5u];
}
void WR_CssScan(void) {}                     /* the waits are in radio_host.c; here every reading is a fresh one */
uint16_t WR_CssTake(bool there)
{
	uint32_t v = 0;
	if (!there)
		return 0;
	switch (BK4819_CssScanRead(&v)) {
	case BK4819_TONE_CTCSS: return TONE_FromCtcss(v);
	case BK4819_TONE_DCS_N:
	case BK4819_TONE_DCS_I: return TONE_FromDcsWord(v);
	default: return 0;
	}
}
uint16_t WR_Probe(uint32_t f, int8_t gain) { (void)f; (void)gain; return 100; }
void APP_Retune(void) {}
static bool kt_ptt[2];

/* channels: the emulator's test set (tests/mk_test_ext.py), plus a long name and a three-digit number */
static const struct { uint16_t n; uint32_t rx, tx; uint16_t rt, tt; bool low, nar, scan; const char *name; } CH[] = {
	{ 0, 14652000, 14652000, 0, 0, 0, 0, 0, "CALL 2M" },     { 1, 44600000, 44600000, 0, 0, 0, 1, 0, "CALL 70CM" },
	{ 2, 46256250, 46256250, 0, 0, 1, 1, 0, "FRS 1" },       { 3, 46258750, 46258750, 0, 0, 1, 1, 0, "FRS 2" },
	{ 4, 16255000, 0, 0, 0, 0, 0, 0, "NOAA 1" },             { 5, 14700000, 14760000, 0, 1000, 1, 0, 1, "RPT TEST" },
	{ 6, 11830000, 0, 0, 0, 0, 0, 0, "AIR TWR" },            { 7, 46267500, 46767500, 1413, 1413, 1, 1, 1, "GMRS 20" },
	{ 107, 44612500, 44612500, 0, 0, 1, 1, 0, "LONG NAME HERE" },
	/* (0.1.1c) names that 0.1.1b cut short next to the FULL chip ("079 GMR...") */
	{ 78, 46260000, 46260000, 0, 0, 0, 1, 0, "GMRS 15" },     { 79, 46270000, 46770000, 0, 0, 0, 1, 0, "GMRS RPT 16" },
	/* channels with no name, as many radios have them (made-up frequencies) */
	{ 200, 14525000, 14525000, 0, 0, 0, 0, 1, "" },            { 201, 43912500, 43412500, 0, 1000, 0, 1, 1, "" },
	{ 202, 14660000, 14660000, 0, 0, 1, 0, 1, "" },
};
#define CH_N (int)(sizeof CH / sizeof CH[0])
static int ch_i(uint16_t n) { for (int i = 0; i < CH_N; i++) if (CH[i].n == n) return i; return -1; }
bool CHANNEL_Filled(uint16_t n) { return ch_i(n) >= 0; }
bool CHANNEL_Load(uint16_t n, Channel_t *c)
{
	int i = ch_i(n);
	if (i < 0)
		return false;
	memset(c, 0, sizeof *c);
	c->rx = CH[i].rx; c->tx = CH[i].tx; c->rx_tone = CH[i].rt; c->tx_tone = CH[i].tt; c->low_power = CH[i].low;
	c->narrow = CH[i].nar; c->scan = CH[i].scan;
	strncpy(c->name, CH[i].name, 12);
	return true;
}
int CHANNEL_Next(int n, int dir)
{
	for (int k = 1; k <= 999; k++) {
		int m = ((n + dir * k) % 999 + 999) % 999;
		if (ch_i((uint16_t)m) >= 0)
			return m;
	}
	return -1;
}

/* the FM radio (fm.c), settable; made-up stations */
static uint8_t m_fm = FM_OFF;
static uint32_t m_fm_khz = 100700;
static bool m_fm_stereo = true, m_fm_seek, m_fm_failed;
static int m_fm_rssi = 41;
static const char *m_fm_name;
static uint32_t m_fm_pre[FM_PRESETS] = { 93300, 100700, 0, 105300, 0 };
void FM_Start(void) { m_fm = FM_PLAY; }
void FM_Stop(void) { m_fm = FM_OFF; }
bool FM_On(void) { return m_fm != FM_OFF; }
uint8_t FM_State(void) { return m_fm; }
bool FM_Failed(void) { return m_fm_failed; }
uint32_t FM_Khz(void) { return m_fm_khz; }
void FM_Tune(uint32_t k) { if (k >= 64000u && k <= 108000u) m_fm_khz = k; }
void FM_Seek(int d) { (void)d; m_fm_seek = !m_fm_seek; }
bool FM_Seeking(void) { return m_fm_seek && m_fm == FM_PLAY; }
bool FM_Stereo(void) { return m_fm_stereo && m_fm == FM_PLAY; }
int FM_Rssi(void) { return m_fm == FM_PLAY ? m_fm_rssi : 0; }
const char *FM_Station(void) { return m_fm == FM_PLAY && !m_fm_seek ? m_fm_name : 0; }
uint32_t FM_Preset(uint8_t i) { return i < FM_PRESETS ? m_fm_pre[i] : 0; }
void FM_SavePreset(uint8_t i) { if (i < FM_PRESETS) m_fm_pre[i] = m_fm_khz; }

/* TEXT (txtradio.c), settable: a made-up conversation between two made-up radios */
TxrSet gTxr;
static TxrMsg m_msg[TXR_MSGS];
static uint8_t m_n, m_unread, m_state = TXR_LISTEN;
static const char *m_cansend;
static bool m_banner;
static uint16_t m_syncs = 14, m_good = 12;
static void msg(bool mine, uint8_t id, uint8_t st, uint8_t tries, const char *t)
{
	TxrMsg *m = &m_msg[m_n++];
	memset(m, 0, sizeof *m);
	strncpy(m->text, t, 50);
	m->mine = mine; m->id = id; m->st = st; m->tries = tries; m->dbm = -80;
	m->max = mine ? 8 : 0;
	m->ms = now_ms > 95000u ? now_ms - 95000u : 0;   /* a minute and a half ago */
}
void TXR_App(bool open) { (void)open; }
const char *TXR_Send(const char *t) { msg(true, 0x57, TXM_SENDING, 1, t); return 0; }
uint8_t TXR_MaxChars(void) { return TXP_Service(TXR_Freq()) == SVC_GMRS ? 25 : 50; }
bool TXR_Stop(void) { return false; }
const char *TXR_CanSend(void) { return m_cansend; }
uint8_t TXR_State(void) { return m_state; }
uint8_t TXR_Count(void) { return m_n; }
const TxrMsg *TXR_At(uint8_t i) { return i < m_n ? &m_msg[i] : 0; }
uint8_t TXR_Unread(void) { return m_unread; }
void TXR_Seen(void) { m_unread = 0; m_banner = false; }
const TxrMsg *TXR_Banner(void) { return m_banner && m_n ? &m_msg[m_n - 1] : 0; }
bool TXR_Hold(void) { return false; }
void TXR_SaveSoon(void) {}
void TXR_SaveNow(void) {}
uint16_t TXR_Heard(uint16_t *g, uint16_t *b) { *g = m_good; *b = 1; return m_syncs; }
uint8_t TXR_Try(void) { return 0; }
static char m_by[11];
const char *TXR_By(uint8_t i) { return i + 1u == m_n ? m_by : ""; }
uint32_t TXR_Freq(void) { return gSide[gActive].t.rx; }
uint32_t TXR_Where(void) { return 0; }

/* made-up signals: a few stations on 2 m over a noise floor that wanders a little */
static int air_2m(uint32_t f)
{
	static const struct { uint32_t f; int dbm; uint32_t on; } S[] = {
		{ 14652000, -58, 0 }, { 14694000, -82, 3 }, { 14712000, -96, 2 }, { 14580000, -101, 5 }, { 14670000, -88, 4 },
	};
	int best = -128 + (int)((f / 1667u * 2654435761u) >> 29) - 3;
	for (unsigned i = 0; i < sizeof S / sizeof S[0]; i++) {
		uint32_t d = f > S[i].f ? f - S[i].f : S[i].f - f;
		int v;
		if (S[i].on && (now_ms / 1500u) % S[i].on == 0)
			continue;                        /* this one talks now and then: the waterfall shows it */
		v = S[i].dbm - (int)(d / 250u) * 6;
		if (v > best)
			best = v;
	}
	return best;
}

/* made-up repeaters for the finder: outputs, their levels and tones */
static int air_rpt(uint32_t f)
{
	static const uint32_t R[3] = { 14523000, 14694000, 14730000 };
	static const int L[3] = { -92, -78, -99 };
	for (int i = 0; i < 3; i++)
		if (f == R[i])
			return L[i];
	return -126;
}
static uint16_t tone_rpt(uint32_t f) { return f == 14523000 ? 1000 : f == 14694000 ? 1035 : 0; }
static uint16_t tone_gmrs(uint32_t f) { return f == 46256250 ? 1413 : 0; }        /* (0.1.2) COUNTER */

/* scan and dual watch */
static bool s_scan, s_scan_paused, s_dw;
static uint32_t s_scan_f;
void SCAN_Start(uint8_t side) { (void)side; s_scan = true; }
void SCAN_Stop(void) { s_scan = false; }
bool SCAN_On(void) { return s_scan; }
bool SCAN_Paused(void) { return s_scan && s_scan_paused; }
uint32_t SCAN_Freq(void) { return s_scan_f; }
void SCAN_Skip(void) {}
void SCAN_Dir(int d) { (void)d; }
bool DW_On(void) { return s_dw && !s_scan && !r_tx; }
void DW_Reset(void) {}
const Variant_t gVariant = { "test", 0x95000u, 0xFD000u, 0x9D1Fu, 0x3Fu };

static void side_tune(uint8_t s)
{
	WxSide *d = &gSide[s];
	Channel_t c;
	d->name[0] = 0;
	d->ch_ok = d->mode == MODE_CH && CHANNEL_Filled(d->ch);
	if (d->mode == MODE_CH && CHANNEL_Load(d->ch, &c)) {
		d->t.rx = c.rx; d->t.tx = c.tx; d->t.rx_tone = c.rx_tone; d->t.tx_tone = c.tx_tone;
		d->t.power = c.low_power; d->t.narrow = c.narrow;
		strncpy(d->name, c.name, 12);
	} else {
		d->mode = MODE_VFO;
		d->t.rx = d->freq;
		d->t.tx = d->shift > 0 ? d->freq + d->offset : d->shift < 0 ? d->freq - d->offset : d->freq;
		d->t.rx_tone = d->rx_tone; d->t.tx_tone = d->tx_tone; d->t.power = d->power; d->t.narrow = d->narrow;
	}
	d->t.am = d->t.rx >= 10800000u && d->t.rx < 13600000u;
	d->rx_only = d->t.tx == 0;
	if (d->mode == MODE_VFO && d->rxo_f) {           /* (0.1.2) as app.c: a receive-only preset (LISTS) */
		if (d->rxo_f != d->freq)
			d->rxo_f = 0;
		else {
			d->t.tx = 0;
			d->rx_only = true;
			if (d->rxo_am)
				d->t.am = true;
		}
	}
	d->t.squelch = gStock.raw[SET_SQUELCH] > 9 ? 3 : gStock.raw[SET_SQUELCH];
	if (d->t.tx && d->t.tx != d->t.rx) {
		if (gWxTalkaround)
			d->t.tx = d->t.rx;
		else if (gWxReverse) {
			uint32_t f = d->t.rx;
			d->t.rx = d->t.tx;
			d->t.tx = f;
		}
	}
}
void APP_SideChanged(uint8_t s) { side_tune(s); }
/* (0.1.7) as app.c: a channel's tones, or the VFO's */
static uint16_t cht_rx, cht_tx; static int cht_on;
void APP_ToneFlush(void) {}
void APP_Tones(uint8_t s, uint16_t *rx, uint16_t *tx)
{
	const WxSide *d = &gSide[s];
	*rx = d->mode == MODE_CH ? cht_on ? cht_rx : d->t.rx_tone : d->rx_tone;
	*tx = d->mode == MODE_CH ? cht_on ? cht_tx : d->t.tx_tone : d->tx_tone;
}
void APP_SetTones(uint8_t s, uint16_t rx, uint16_t tx)
{
	if (gSide[s].mode == MODE_CH) { cht_on = 1; cht_rx = rx; cht_tx = tx; }
	else { gSide[s].rx_tone = rx; gSide[s].tx_tone = tx; }
	APP_SideChanged(s);
}
static uint8_t why_v = 64; static uint16_t why_r, why_t;
uint8_t WR_ToneWhy(uint16_t *r, uint16_t *t) { *r = why_r; *t = why_t; return why_v; }
static int range_chosen = -1;
void APP_RangeChosen(uint8_t r) { range_chosen = r; gOwn.tx_range = m_range = r; gOwn.range_set = 1; }

/* ------------------------------------------------------------------------------------------- the run */
static const char *out = "build/ui";
static int fails;

static void reset(void)
{
	memset(gSide, 0, sizeof gSide);
	gSide[0].freq = 14652000; gSide[0].offset = 60000; gSide[0].step = 4; gSide[0].power = 1;
	gSide[1].freq = 44600625; gSide[1].offset = 500000; gSide[1].step = 2; gSide[1].power = 1; gSide[1].narrow = 1;
	gActive = gListen = 0;
	gStock.raw[SET_SQUELCH] = 3;
	gStock.raw[SET_BACKLIGHT] = 2;
	gOwn.scan_resume = 1;
	gOwn.tot = 12;
	gOwn.mic = 3;
	r_open = r_carrier = r_mon = r_tx = false;
	r_dbm = -130;
	s_scan = s_scan_paused = s_dw = false;
	gLocked = false;
	gEntryN = 0;
	r_batt = 84;
	side_tune(0);
	side_tune(1);
}

int UI_HostIslandW(void);
/* (0.1.1c) the status bar: nothing drawn within 4 pixels of the island's edge (rows 0-12) */
static void bar_check(const char *what)
{
	int w, il, ir, bad = 0;
	UI_Draw(true);
	w = UI_HostIslandW();
	il = 64 - w / 2 - 1;
	ir = il + w + 1;
	for (int y = 0; y < 13; y++)
		for (int k = 1; k <= 4; k++) {
			if (il - k >= 0 && lcd[y * 128 + il - k])
				bad = 1;
			if (ir + k < 128 && lcd[y * 128 + ir + k])
				bad = 1;
		}
	if (bad) {
		printf("FAIL the status bar, %s: something within 4 pixels of the island (%d px wide)\n", what, w);
		fails++;
	} else
		printf("ok   the status bar, %s: 4 clear pixels each side of the island (%d px wide)\n", what, w);
}

static void shot(const char *name)
{
	char path[256];
	FILE *f;
	/* what is shown now (idle screens are drawn every 250 ms; a slide is caught mid-way; boot and the full-screen
	 * messages are drawn once, as the radio does, and must not be drawn over) */
	if (!strstr(name, "slide") && !strstr(name, "boot") && !strstr(name, "pc-link") && !strstr(name, "empty"))
		UI_Draw(true);
	snprintf(path, sizeof path, "%s/%s.ppm", out, name);
	f = fopen(path, "wb");
	fprintf(f, "P6\n128 128\n255\n");
	for (int i = 0; i < 128 * 128; i++) {
		uint16_t v = lcd[i];
		fputc((v >> 11) * 255 / 31, f);
		fputc((v >> 5 & 63) * 255 / 63, f);
		fputc((v & 31) * 255 / 31, f);
	}
	fclose(f);
}

/* text drawn past the screen's edges (gfx.c, built with WX_HOST_TEXT_CHECK): a FAIL, once for each text */
void wx_host_text_off(const char *s, int x0, int x1, int y)
{
	static char seen[32][40];
	static int n;
	for (int i = 0; i < n; i++)
		if (!strncmp(seen[i], s, 39))
			return;
	if (n < 32)
		snprintf(seen[n++], 40, "%s", s);
	printf("FAIL text off the screen: \"%s\" from x %d to %d (baseline %d)\n", s, x0, x1, y);
	fails++;
}

/* (0.1.2) an icon drawn in a size that wasn't made (tools/gen_assets.py): a FAIL, once for each */
void wx_host_icon_missing(uint8_t id, uint8_t size)
{
	static uint16_t seen[32];
	static int n;
	for (int i = 0; i < n; i++)
		if (seen[i] == (uint16_t)(id << 8 | size))
			return;
	if (n < 32)
		seen[n++] = (uint16_t)(id << 8 | size);
	printf("FAIL icon %u has no %u px size\n", id, size);
	fails++;
}

/* (0.1.2) the MCU's DAC sounds (Open's fmrx.c beeps, which snd.c uses): what was played, recorded */
static int      m_tones, m_tone_hz, m_dac_open, m_dac_closed;
static uint16_t m_beep_ms;
void (*gBeepFeed)(bool on);
void FMRX_BeepPump(void) {}
bool FMRX_BeepPrepare(void) { m_dac_open = 1; return true; }
bool FMRX_Tone2(uint16_t hz1, uint16_t hz2, uint16_t ms)
{
	(void)hz2;
	if (!ms) {
		if (m_beep_ms > 25)
			m_beep_ms = 25;
		return true;
	}
	m_dac_open = 1;
	m_tones++;
	m_tone_hz = hz1;
	m_beep_ms = (uint16_t)(ms + 25u);
	return true;
}
void FMRX_BeepTick(uint16_t dt) { m_beep_ms = dt >= m_beep_ms ? 0 : (uint16_t)(m_beep_ms - dt); }
void FMRX_BeepOff(void) { m_dac_open = 0; m_dac_closed++; }
bool FMRX_Beeping(void) { return m_beep_ms != 0; }
/* (0.2) the TEXT screens: no two texts overlap, none is cut by a clip box, none is cut short with an ellipsis (a test's
 * report on 0.1.1b: names cut off, words drawn over each other at the top). Recorded during one drawing (tshot) */
static int box_on, nbox;
static struct { char s[40]; int x0, y0, x1, y1; } boxes[96];
void wx_host_text_box(const char *s, int x0, int y0, int x1, int y1, bool cut)
{
	if (!box_on)
		return;
	if (cut) {
		printf("FAIL text cut off by its box: \"%s\" (%d,%d)-(%d,%d)\n", s, x0, y0, x1, y1);
		fails++;
	}
	if (strchr(s, 0x7F) && strcmp(s, "Sending\x7f") && strcmp(s, "Sweeping\x7f") && strcmp(s, "Reading\x7f")) {
		printf("FAIL text cut short: \"%s\"\n", s);
		fails++;
	}
	if (y0 < 12)                          /* the status bar: not this screen's (ui.c) */
		return;
	for (int i = 0; i < nbox; i++)
		if (x0 < boxes[i].x1 && boxes[i].x0 < x1 && y0 < boxes[i].y1 && boxes[i].y0 < y1) {
			printf("FAIL texts overlap: \"%s\" (%d,%d)-(%d,%d) and \"%s\" (%d,%d)-(%d,%d)\n", s, x0, y0, x1, y1,
			       boxes[i].s, boxes[i].x0, boxes[i].y0, boxes[i].x1, boxes[i].y1);
			fails++;
		}
	if (nbox < 96) {
		snprintf(boxes[nbox].s, sizeof boxes[nbox].s, "%s", s);
		boxes[nbox].x0 = x0; boxes[nbox].y0 = y0; boxes[nbox].x1 = x1; boxes[nbox].y1 = y1;
		nbox++;
	}
}

/* draw (as the radio does every 100 ms), then check the panel matches the frame */
static void frame(void)
{
	now_ms += 100;
	UI_Tick();
	for (int y = 0; y < 128; y++)
		for (int x = 0; x < 128; x++)
			if (lcd[y * 128 + x] != gfx_get(x, y)) {
				printf("FAIL the panel differs from the frame at %d,%d\n", x, y);
				fails++;
				return;
			}
}

static void settle(int n) { while (n--) frame(); }

static void key(uint8_t k) { UI_Key(k, false, false); settle(1); }
static void key_long(uint8_t k) { UI_Key(k, true, false); settle(1); }

/* a TEXT screen: drawn once with every text's box checked, then written out */
static void tshot(const char *name)
{
	int before = fails;
	nbox = 0;
	box_on = 1;
	UI_Draw(true);
	box_on = 0;
	if (fails != before)
		printf("     (in %s)\n", name);
	else
		printf("ok   %s: %d texts, none overlapping, cut off or cut short\n", name, nbox);
	shot(name);
}

#include "ui_uniq.inc"          /* the newer tool apps (uniq.h) */
/* ------------------------------------------------------------------------------------------- the apps of 0.1.2 */
#include "wavex/apps3.h"
#include "wavex/g2048.h"
#include "wavex/tetris.h"
extern volatile uint32_t gUiWhere[4];             /* ui.c: the screen, the app chosen, its page ... */

/* the main loop's 10 ms work for the 0.1.2 apps (app.c calls APPS3_Background), for ms */
static void bg(uint32_t ms)
{
	for (uint32_t t = 0; t < ms; t += 10) {
		now_ms += 10;
		APPS3_Background();
	}
}

/* CLOCK: the stopwatch with laps, the timer typed, the 10-minute ID; the alarm through the DAC, held over a transmission */
static void clock_shots(void)
{
	int tones;

	UI_Go(SCR_CLOCK);
	settle(1);
	shot("97-clock-stopwatch");
	key(KEY_MENU);                                    /* start */
	bg(5230);
	key(KEY_STAR);                                    /* laps */
	bg(7410);
	key(KEY_STAR);
	bg(3020);
	key(KEY_STAR);
	bg(1340);
	shot("97a-clock-stopwatch-laps");
	key(KEY_MENU);                                    /* stop */
	settle(1);
	shot("97b-clock-stopwatch-stopped");
	key(KEY_DOWN);                                    /* the timer */
	shot("97c-clock-timer");
	key(KEY_1); key(KEY_3); key(KEY_0);               /* 1:30 */
	shot("97d-clock-timer-typed");
	key(KEY_MENU);
	bg(41000);
	settle(1);
	shot("97e-clock-timer-running");
	tones = m_tones;
	UI_Go(SCR_MAIN);                                  /* it goes on counting at home */
	r_tx = true;                                      /* sending when it reaches 0: no sound over it */
	bg(50000);
	if (m_tones != tones) { printf("FAIL CLOCK: a sound while sending\n"); fails++; }
	r_tx = false;
	bg(1200);
	settle(4);
	shot("97f-home-timer-done");
	if (m_tones != tones + 3 || m_tone_hz != 1000)
		{ printf("FAIL CLOCK: the timer should beep 3 times at 1 kHz once the sending ended (%d)\n", m_tones - tones); fails++; }
	else
		printf("ok   CLOCK: the timer reached 0 while sending: no sound over it, 3 beeps on the DAC right after\n");
	bg(3000);                                         /* 0.2.2: three times three */
	if (m_tones != tones + 9) { printf("FAIL CLOCK: nine beeps in all (%d)\n", m_tones - tones); fails++; }
	bg(4000);
	if (m_dac_open) { printf("FAIL CLOCK: the DAC should close 3 s after the last sound\n"); fails++; }
	else printf("ok   CLOCK: the DAC closed again 3 s after the alarm\n");
	UI_Go(SCR_CLOCK);
	settle(1);
	key(KEY_HASH); key(KEY_HASH); key(KEY_HASH);      /* the presets: 1 min, 5 min, the ID */
	shot("97g-clock-id-preset");
	key(KEY_MENU);
	bg(600000 - 300);                                 /* (the key press took 100 ms of it) */
	tones = m_tones;
	bg(1000);
	settle(4);
	shot("97h-clock-time-to-id");
	if (m_tones != tones + 2 || m_tone_hz != 1400)
		{ printf("FAIL CLOCK: the ID reminder should beep twice at 1.4 kHz at 10:00 (%d)\n", m_tones - tones); fails++; }
	else
		printf("ok   CLOCK: the 10-minute ID reminder beeps twice (1.4 kHz) and counts again from 10:00\n");
	bg(600000);
	if (m_tones != tones + 4) { printf("FAIL CLOCK: the ID reminder should repeat\n"); fails++; }
	key(KEY_MENU);                                    /* paused */
	key(KEY_STAR);                                    /* reset */
	key(KEY_EXIT);
	UI_Go(SCR_MAIN);
	settle(2);
}

/* FOX: the level, its trend and peak, the pitch rising with it, the attenuator; the gain back when it closes */
static void fox_run(int ms)                       /* the main loop's 10 ms passes with FOX shown */
{
	for (int t = 0; t < ms; t += 10) {
		bg(10);
		APPS_Tick(SCR_FOX);
	}
}

static void fox_shots(void)
{
	int hz_weak, hz_strong, c1, c2, t0 = m_tones;

	r_dbm = -131;
	UI_Go(SCR_FOX);
	settle(1);
	fox_run(1500);
	shot("98-fox-quiet");
	if (m_tones != t0) { printf("FAIL FOX: no sound under the noise floor (%d)\n", m_tones - t0); fails++; }
	for (int i = 0; i <= 24; i++) {                   /* walking towards it: -110 dBm up to -86, 10 dB a second */
		r_dbm = -110 + i;
		fox_run(100);
	}
	settle(1);
	shot("98a-fox-stronger");
	hz_weak = m_tone_hz;
	r_dbm = -62;
	fox_run(1200);
	hz_strong = m_tone_hz;
	settle(1);
	shot("98b-fox-strong-s9");
	if (!(hz_weak > 300 && hz_strong > hz_weak))
		{ printf("FAIL FOX: the pitch should rise with the signal (%d, then %d Hz)\n", hz_weak, hz_strong); fails++; }
	else
		printf("ok   FOX: the pitch rises with the signal (%d Hz at -86 dBm, %d Hz at -62 dBm), on the DAC\n", hz_weak, hz_strong);
	key(KEY_STAR); key(KEY_STAR); key(KEY_STAR);       /* the attenuator: -30 dB */
	fox_run(1200);
	settle(1);
	shot("98c-fox-attenuated");
	if (m_gain != 9) { printf("FAIL FOX: * three times should be the gain's step 9 (-30 dB), is %d\n", m_gain); fails++; }
	key(KEY_HASH);                                    /* clicks */
	fox_run(300);
	c1 = m_tones;
	fox_run(2000);
	c1 = m_tones - c1;                               /* -62 dBm, measured -92 under the attenuator */
	r_dbm = -40;
	fox_run(300);
	c2 = m_tones;
	fox_run(2000);
	c2 = m_tones - c2;                               /* -40 dBm, measured -70 */
	settle(1);
	shot("98d-fox-clicks");
	if (!(c1 >= 3 && c2 > 2 * c1)) { printf("FAIL FOX: clicks faster when stronger (%d, then %d in 2 s)\n", c1, c2); fails++; }
	else printf("ok   FOX: clicks: %d in 2 s at -92 dBm measured, %d at -70 (the attenuator at -30 dB)\n", c1, c2);
	key(KEY_HASH);                                    /* silent */
	c1 = m_tones;
	fox_run(1000);
	if (m_tones != c1) { printf("FAIL FOX: silent should make no sound\n"); fails++; }
	settle(1);
	shot("98e-fox-silent");
	key(KEY_HASH);                                    /* back to pitch */
	key(KEY_EXIT);
	if (m_gain != -1) { printf("FAIL FOX: leaving should give the chip's AGC back (%d)\n", m_gain); fails++; }
	else printf("ok   FOX: leaving gives the chip's AGC back\n");
	r_dbm = -130;
	UI_Go(SCR_MAIN);
	settle(2);
}

static void apps3_shots(void)
{
	bool kept;

	/* the grid's pages, grouped (each group a page of its own) */
	UI_Go(SCR_APPS);
	settle(2);
	while (((gUiWhere[0] >> 16) & 255u) != 0)
		key(KEY_0);
	for (int p = 0; p < 8; p++) {
		char name[32];
		snprintf(name, sizeof name, "90-grid-page%d", p + 1);
		shot(name);
		key(KEY_0);
		if (((gUiWhere[0] >> 16) & 255u) == 0)
			break;
	}
	/* GAMES: the list, then each game */
	UI_Go(SCR_GAMES);
	settle(2);
	shot("91-games");
	key(KEY_DOWN);
	shot("91b-games-tetris-chosen");
	key(KEY_1);
	if (UI_Now() != SCR_SNAKE) { printf("FAIL GAMES: 1 opens Snake\n"); fails++; }
	settle(1);
	shot("92-snake-ready");
	key(KEY_MENU);
	settle(12);
	key(KEY_8);
	settle(4);
	shot("92b-snake-playing");
	key(KEY_EXIT);
	if (UI_Now() != SCR_GAMES) { printf("FAIL Snake: EXIT goes back to GAMES\n"); fails++; }
	key(KEY_1);
	settle(1);
	shot("92c-snake-paused-kept");
	if (UI_Now() != SCR_SNAKE) { printf("FAIL GAMES: Snake again\n"); fails++; }
	key(KEY_EXIT);
	key(KEY_2);
	settle(1);
	shot("93-tetris-ready");
	key(KEY_MENU);
	for (int i = 0; i < 9; i++) {
		for (int m = 0; m < i % 5; m++)
			key(i & 1 ? KEY_4 : KEY_6);
		if (i % 3 == 1)
			key(KEY_2);
		key(KEY_0);
	}
	key(KEY_8);
	settle(3);
	shot("93b-tetris-playing");
	key(KEY_MENU);
	shot("93c-tetris-paused");
	key(KEY_MENU);
	{
		Tetris *t = (Tetris *)A3_Mem(A3M_TETRIS, &kept);
		for (int i = 0; i < 200 && t->state == TR_RUN; i++)
			key(KEY_0);
		if (t->state != TR_OVER) { printf("FAIL Tetris: dropping without end never ends\n"); fails++; }
		settle(1);
		shot("93d-tetris-over");
		t->score = 123456; t->lines = 128; t->level = 12; t->best = 1234567;
		t->state = TR_PAUSE;
		shot("93e-tetris-big-numbers");
	}
	key(KEY_EXIT);
	key(KEY_3);
	settle(1);
	shot("94-2048-ready");
	key(KEY_MENU);
	{
		static const uint8_t K[4] = { KEY_2, KEY_6, KEY_8, KEY_4 };
		for (int i = 0; i < 40; i++)
			key(K[(i * 7 + i / 3) % 4]);
	}
	settle(1);
	shot("94b-2048-playing");
	{
		G2048 *g = (G2048 *)A3_Mem(A3M_2048, &kept);
		static const uint8_t B[16] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };
		memcpy(g->v, B, 16);
		g->score = 3932156; g->best = 3932156;
		shot("94c-2048-every-tile");
		g->state = G4_OVER;
		shot("94d-2048-over");
	}
	key(KEY_EXIT);
	key(KEY_EXIT);
	if (UI_Now() != SCR_APPS) { printf("FAIL GAMES: EXIT goes back to the grid\n"); fails++; }
	else printf("ok   GAMES: the list opens each game, EXIT back to the list, then to the grid\n");
	UI_Go(SCR_MAIN);
	settle(2);

	/* COUNTER: nothing near; then GMRS 1 keyed close by (the UHF front end after the VHF one), its tone; MENU copies it */
	UI_Go(SCR_COUNTER);
	settle(3);
	shot("95-counter-looking");
	m_count_f = 46256210;                              /* 462.5625 MHz, the counter reading it 40 Hz low */
	settle(12);
	shot("95a-counter-uhf");
	r_open = true; r_dbm = -61;
	settle(6);
	shot("95b-counter-reading-tone");
	m_tone = tone_gmrs;
	settle(4);
	shot("95c-counter-found");
	key(KEY_MENU);
	if (UI_Now() != SCR_MAIN || gSide[0].freq != 46256250u || gSide[0].rx_tone != 1413u || gSide[0].tx_tone != 1413u
	    || gSide[0].mode != MODE_VFO || gSide[0].shift) {
		printf("FAIL COUNTER: MENU should put 462.5625 and 141.3 Hz on VFO A (%u, %u)\n", gSide[0].freq, gSide[0].rx_tone);
		fails++;
	} else
		printf("ok   COUNTER: 462.56210 counted, 462.5625 found (6.25 kHz grid), 141.3 Hz read; MENU puts both on VFO A\n");
	settle(3);
	shot("95d-counter-copied-home");
	/* again: 146.520 with no tone, then # saves it as a channel */
	m_tone = 0;
	m_count_f = 14652000;
	UI_Go(SCR_COUNTER);
	settle(70);
	shot("95e-counter-no-tone");
	key(KEY_HASH);
	shot("95f-counter-saved");
	r_open = false; r_dbm = -130; m_count_f = 0;
	UI_Go(SCR_MAIN);
	gSide[0].freq = 14652000; gSide[0].rx_tone = gSide[0].tx_tone = 0; side_tune(0);
	settle(2);

	/* LISTS: the lists, marine by channel number (1 6: channel 16), receive only; CB 19 in AM; FRS / GMRS */
	UI_Go(SCR_LISTS);
	settle(2);
	shot("96-lists");
	key(KEY_5);                                       /* Marine */
	settle(1);
	shot("96a-lists-marine");
	key(KEY_1); key(KEY_6);
	settle(1);
	shot("96b-lists-marine-16-typed");
	key(KEY_MENU);
	if (UI_Now() != SCR_MAIN || gSide[0].freq != 15680000u || gSide[0].t.tx != 0 || gSide[0].mode != MODE_VFO) {
		printf("FAIL LISTS: marine 16 should tune VFO A to 156.800, receive only (%u, tx %u)\n", gSide[0].freq, gSide[0].t.tx);
		fails++;
	} else
		printf("ok   LISTS: 1 6 finds marine channel 16; MENU tunes VFO A to 156.800, receive only\n");
	settle(3);
	shot("96c-home-marine-16-rx-only");
	gSide[0].freq = 15681250; side_tune(0);          /* stepped off it: as any VFO frequency again */
	if (gSide[0].rxo_f || !gSide[0].t.tx) { printf("FAIL LISTS: off the preset, the VFO should be itself again\n"); fails++; }
	else printf("ok   LISTS: a step off the preset: the VFO sends again as the gate says\n");
	UI_Go(SCR_LISTS);                                 /* it opens where it was left: Marine */
	settle(1);
	shot("96h-lists-reopened-marine");
	key(KEY_EXIT);                                    /* the lists */
	key(KEY_8);                                       /* CB */
	key(KEY_1); key(KEY_9);
	settle(1);
	shot("96d-lists-cb-19");
	key(KEY_MENU);
	if (gSide[0].freq != 2718500u || !gSide[0].t.am || gSide[0].t.tx) {
		printf("FAIL LISTS: CB 19 should be 27.185 in AM, receive only\n");
		fails++;
	} else
		printf("ok   LISTS: CB 19, 27.185 MHz, AM, receive only\n");
	settle(3);
	shot("96e-home-cb-19-am");
	UI_Go(SCR_LISTS);                                 /* CB, CB 19 chosen */
	settle(1);
	key(KEY_HASH);
	if (gSide[0].freq != 2718500u || gSide[0].t.am || gSide[0].t.tx) { printf("FAIL LISTS: CB 19 with #: FM, receive only\n"); fails++; }
	else printf("ok   LISTS: CB 19 with #: FM, still receive only\n");
	UI_Go(SCR_LISTS);
	settle(1);
	key(KEY_EXIT);
	key(KEY_2);                                       /* FRS / GMRS */
	for (int i = 0; i < 7; i++)
		key(KEY_DOWN);
	shot("96f-lists-gmrs-8");
	key(KEY_EXIT);
	for (int i = 0; i < 5; i++)
		key(KEY_DOWN);
	shot("96g-lists-scrolled");
	key(KEY_EXIT);
	gSide[0].freq = 14652000; gSide[0].rxo_f = 0; gSide[0].rxo_am = false; side_tune(0);
	UI_Go(SCR_MAIN);
	settle(2);
	clock_shots();
	fox_shots();
}
#include "ui_zones.inc"          /* ZONES, the channel menu and editor (0.1.2) */
int uq_program(uint32_t a, const uint8_t *b, uint32_t n);
int uq_erase(uint32_t a);
int uz_program(uint32_t a, const uint8_t *b, uint32_t n);
int uz_erase(uint32_t a);
int EXTFLASH_Program(uint32_t a, const uint8_t *b, uint32_t n) { return sg_owns(a) ? 0 : uq_owns(a) ? uq_program(a, b, n) : uz_program(a, b, n); }
int EXTFLASH_Erase4K(uint32_t a) { return sg_owns(a) ? 0 : uq_owns(a) ? uq_erase(a) : uz_erase(a); }

#include "ui_sig.inc"                  /* the signalling apps (sig.h, 0.1.2) */
#include "ui_look.inc"
#include "ui_core.inc"                 /* 0.2.0: can't talk?, doctor, simple mode ... */
#include "ui_ext.inc"                  /* 0.2.0 (ext.h) */
#include "ui_sound.inc"                /* 0.2.0: Pictures, Warnings, the voice */
#include "ui_air.inc"

const uint32_t gVariantKind = 2;              /* fup.c (0.2.7), not used here */
bool SPI1_Init(void) { return true; }
void EXTFLASH_Init(void) {}
bool APP_ChPower(uint8_t s) { return gSide[s].mode == MODE_CH && !gSide[s].rx_only ? (gSide[s].t.power ^= 1u, true) : false; }
void FUP_Go(void) {}

int main(int argc, char **argv)
{
	if (argc > 1)
		out = argv[1];
	reset();
	if (argc > 2 && !strcmp(argv[2], "sound")) {   /* only those */
		sound_shots();
		return fails != 0;
	}
	gfx_init();
	UI_Boot();
	shot("01-boot");
	/* (0.1.1 review S1) the first start: the TX range screen, this build's choice preselected; EXIT stays, MENU keeps */
	UI_Go(SCR_RANGE);
	settle(2);
	shot("01b-first-start-tx-range");
	key(KEY_DOWN);
	shot("01c-first-start-tx-range-ham");
	key(KEY_EXIT);
	if (UI_Now() != SCR_RANGE || range_chosen != -1) {
		printf("FAIL the TX range screen: EXIT must stay and keep nothing\n");
		fails++;
	}
	key(KEY_UP);
	key(KEY_MENU);
	if (UI_Now() != SCR_MAIN || range_chosen != (WX_PUBLIC ? -1 : TXRANGE_FULL)) {
		printf("FAIL the TX range screen: MENU on the preselected row (%d) should keep it and go home\n", range_chosen);
		fails++;
	} else
		printf("ok   the TX range screen: preselected %s, EXIT stays, MENU keeps it and goes home\n", WX_PUBLIC ? "Ham + GMRS" : "Full");
	gOwn.tx_range = m_range = TXRANGE_HAM;
	UI_Go(SCR_MAIN);
	settle(3);
	shot("02-home-a-vfo");
	bar_check("home");
	/* nothing changed: nothing goes to the panel */
	sent_px = 0;
	settle(2);
	if (sent_px) {
		printf("FAIL an unchanged frame sent %d pixels\n", sent_px);
		fails++;
	} else
		printf("ok   an unchanged frame sends nothing\n");

	/* receive */
	r_open = true; r_dbm = -53;
	settle(2);
	shot("03-home-receive-s9+20");
	bar_check("home, A heard");
	r_dbm = -95;
	settle(1);
	shot("04-home-receive-s5");
	r_dbm = -103;
	settle(1);
	shot("04b-home-receive-s4");
	r_open = false; r_dbm = -130;
	/* transmit on A */
	r_tx = true; r_txside = 0;
	settle(3);
	now_ms += 12000;
	settle(1);
	shot("05-home-transmit-a");
	/* (0.1.1 review B2) digits typed and not entered while it sends (TEXT's data can key from home): the card shows
	 * the frequency it sends on, the same as without the digits */
	{
		static uint16_t was[128 * 128];
		UI_Draw(true);
		memcpy(was, lcd, sizeof was);
		gEntryN = 4; memcpy(gEntry, "1462", 4);
		UI_Draw(true);
		if (memcmp(was, lcd, sizeof was)) {
			printf("FAIL sending with digits typed: the card shows the digits, not the frequency it sends on\n");
			fails++;
		} else
			printf("ok   sending with digits typed: the card shows the frequency it sends on\n");
		gEntryN = 0;
	}
	r_tx = false;
	settle(1);
	/* PTT B: B sends and comes up at once, in one frame (0.1.1: on the radio's panel 0.1's five-frame slide took 0.6 s);
	 * the main loop's passes are 10 ms apart, as on the radio */
	gActive = 1; gListen = 1; r_tx = true; r_txside = 1;
	{
		int big = 0, first = 0;
		for (int i = 0; i < 9; i++) {
			sent_px = 0;
			now_ms += 10;
			UI_Tick();
			if (i == 0)
				first = sent_px;
			if (sent_px > 4096)
				big++;
		}
		if (big != 1 || first < 4096) {
			printf("FAIL A to B: %d big frames in 9 passes, the first %d pixels (want one, at once)\n", big, first);
			fails++;
		} else
			printf("ok   A to B at once: one frame of %d pixels in the first pass, no slide after it\n", first);
	}
	shot("06-a-to-b-at-once");
	settle(6);
	shot("08-home-transmit-b");
	r_tx = false;
	settle(2);
	shot("09-home-b");
	/* (0.1.1) TX range Full, then Listen only: a chip on the card's top line */
	gOwn.tx_range = m_range = TXRANGE_FULL;
	settle(2);
	shot("09a-home-b-range-full");
	gOwn.tx_range = m_range = TXRANGE_LISTEN;
	settle(2);
	shot("09b-home-b-range-listen");
	/* (0.1.1) the chip's top, above 1000 MHz (the arrows go there): four digits of MHz on the card and in the island */
	{
		uint32_t f0 = gSide[1].freq;
		gSide[1].freq = 129600000u;
		side_tune(1);
		settle(2);
		shot("09c-home-b-1296-mhz");
		gActive = 0; gListen = 0;
		settle(2);
		shot("09d-island-b-1296-mhz");
		gActive = 1; gListen = 1;
		gSide[1].freq = f0;
		side_tune(1);
		settle(2);
	}
	gOwn.tx_range = m_range = TXRANGE_HAM;
	/* Settings > Display & sound > Slides on: A/B slides, one frame a pass (UI_Tick), five, then nothing more */
	gOwn.slides = 1;
	gActive = 0; gListen = 0;
	{
		int big = 0, most = 0;
		for (int i = 0; i < 12; i++) {
			sent_px = 0;
			now_ms += 10;
			UI_Tick();
			if (sent_px > 1024)
				big++;
			if (i == 1)
				shot("07-slides-on-b-to-a-2");
			if (sent_px > most)
				most = sent_px;
		}
		if (big != 5) {
			printf("FAIL Slides on: %d frames for B to A, want 5 (one a pass)\n", big);
			fails++;
		} else
			printf("ok   Slides on: B to A in 5 frames, one a pass (the largest %d pixels)\n", most);
	}
	gActive = 1; gListen = 1;                        /* and back to B, sliding */
	settle(8);
	gOwn.slides = 0;
	/* B in channel mode, GMRS 20 with tones */
	gSide[1].mode = MODE_CH; gSide[1].ch = 7; side_tune(1);
	settle(2);
	shot("10-home-b-channel-gmrs");
	/* dual watch on: A in the island; A heard */
	s_dw = true;
	settle(2);
	shot("11-home-dual-watch");
	bar_check("dual watch");
	gListen = 0; r_open = true; r_dbm = -79;
	settle(4);
	shot("12-island-a-heard");
	bar_check("dual watch, the other side heard S8");
	r_dbm = -53;
	settle(6);
	shot("12b-island-a-heard-s9+20");
	bar_check("dual watch, the other side heard S9+20");
	r_dbm = -79;
	gListen = 1; r_open = false; r_dbm = -130; s_dw = false;
	settle(4);
	/* back to A: a long name and a three-digit channel */
	gActive = 0; gListen = 0;
	gSide[0].mode = MODE_CH; gSide[0].ch = 107; side_tune(0);
	settle(8);
	shot("13-home-a-long-name");
	/* (0.1.1c) with the TX range chip (Full): a 7-letter name whole, the name not moving when a signal opens, a
	 * 12-letter one whole in a smaller font, and one beside the REV tag */
	gOwn.tx_range = m_range = TXRANGE_FULL;
	gSide[0].ch = 78; side_tune(0);
	settle(3);
	shot("13b-home-full-7-letters");
	{
		static uint16_t was[128 * 128];
		int moved = 0;
		UI_Draw(true);
		memcpy(was, lcd, sizeof was);
		r_open = true; r_dbm = -79;
		settle(3);
		shot("13c-home-full-7-letters-open");
		UI_Draw(true);
		for (int y = 14; y < 30 && !moved; y++)
			for (int x = 4; x < 70; x++)
				if (lcd[y * 128 + x] != was[y * 128 + x]) { moved = 1; break; }
		if (moved) {
			printf("FAIL the channel name moved when a signal opened\n");
			fails++;
		} else
			printf("ok   the channel name stays put when a signal opens (FULL chip)\n");
		r_open = false; r_dbm = -130;
		settle(3);
	}
	gSide[0].ch = 107; side_tune(0);
	settle(3);
	shot("13d-home-full-12-letters");
	gSide[0].ch = 79; side_tune(0); gWxReverse = true;
	settle(3);
	shot("13e-home-full-rev-11-letters");
	gWxReverse = false;
	gOwn.tx_range = m_range = TXRANGE_HAM;
	gSide[0].ch = 107; side_tune(0);
	settle(3);
	/* repeater channel, scan, monitor, lock, entry */
	gSide[0].ch = 5; side_tune(0);
	s_scan = true; s_scan_f = gSide[0].t.rx;
	settle(2);
	shot("14-home-scan");
	s_scan = false;
	r_mon = true; r_dbm = -118;
	settle(2);
	shot("15-home-monitor");
	r_mon = false; r_dbm = -130;
	gLocked = true;
	UI_Note("Locked: hold #", C_ORANGE);
	settle(3);
	shot("16-home-locked-note");
	now_ms += 2100;
	settle(3);
	shot("17-home-locked");
	gLocked = false;
	gSide[0].mode = MODE_VFO; side_tune(0);
	gEntryN = 6; memcpy(gEntry, "462562", 6);
	settle(1);
	shot("18a-home-entry-six-digits");
	gEntryN = 4; memcpy(gEntry, "1462", 4);
	settle(2);
	shot("18-home-entry");
	gEntryN = 0;
	r_batt = 12;
	gSide[0].freq = 44600625; side_tune(0);
	settle(2);
	shot("19-home-low-battery-6k25");
	/* the battery reads empty: a red battery, and after 30 s the warning in the island (app.c, FLAT_WARN) */
	r_batt = 0;
	UI_Note("Battery empty", C_RED);
	settle(5);                                   /* the island has grown */
	shot("19b-home-battery-empty");
	settle(25);                                  /* the note goes (2 s) */
	r_batt = 84;
	gSide[0].freq = 14652000; side_tune(0);
	/* reverse on a repeater */
	gWxReverse = true; gSide[0].mode = MODE_CH; gSide[0].ch = 5; side_tune(0);
	settle(2);
	shot("20-home-reverse");
	gWxReverse = false; gSide[0].mode = MODE_VFO; side_tune(0);

	/* the apps: DOWN in reading order, the page's apps, the dock, the next page */
	UI_Go(SCR_APPS);
	settle(2);
	shot("21-apps");
	key(KEY_DOWN); key(KEY_DOWN); key(KEY_DOWN);
	settle(1);
	shot("22-apps-row2");
	key(KEY_DOWN); key(KEY_DOWN); key(KEY_DOWN);
	settle(1);
	shot("23-apps-dock");
	key(KEY_DOWN);
	settle(1);
	shot("23b-apps-dock-fm");
	/* on to page 2: at once, one frame (Slides off) */
	key(KEY_DOWN); key(KEY_DOWN);
	UI_Key(KEY_DOWN, false, false);
	{
		int after = 0;
		for (int i = 0; i < 6; i++) {
			sent_px = 0;
			now_ms += 10;
			UI_Tick();
			after += sent_px;
		}
		if (after) {
			printf("FAIL apps: page 2 went on drawing after the key (%d pixels in 6 passes)\n", after);
			fails++;
		} else
			printf("ok   apps: page 2 drawn at once with the key, nothing after\n");
	}
	shot("25-apps-page2");
	/* settings */
	UI_Go(SCR_SETTINGS);
	settle(2);
	shot("30-settings");
	key(KEY_MENU);
	settle(1);
	shot("31-settings-channel");
	/* (0.1.1) the CTCSS and DCS pages (rows 9 and 10): On sends 100.0 / D023N, Receive and Transmit step their own
	 * kind only, a kind set on a row replaces the other, Off takes its kind off both rows */
	{
		WxSide *d = &gSide[gActive];
		uint16_t rx0 = d->rx_tone, tx0 = d->tx_tone;
		int bad = 0;
		d->rx_tone = d->tx_tone = 0;
		for (int i = 0; i < 8; i++)
			key(KEY_DOWN);
		key(KEY_MENU);                                   /* CTCSS */
		settle(1);
		key(KEY_MENU);                                   /* On */
		bad += d->tx_tone != 1000u || d->rx_tone != 0;
		key(KEY_DOWN); key(KEY_MENU); key(KEY_UP); key(KEY_MENU);   /* Receive: one step up from Off */
		bad += d->rx_tone != TONE_Ctcss[0];
		settle(1);
		shot("31a-settings-ctcss");
		key(KEY_EXIT); key(KEY_DOWN); key(KEY_MENU);     /* DCS */
		settle(1);
		key(KEY_MENU);                                   /* On: D023N sent, the CTCSS one replaced */
		bad += d->tx_tone != 1u || d->rx_tone != TONE_Ctcss[0];
		key(KEY_DOWN); key(KEY_DOWN); key(KEY_MENU); key(KEY_UP); key(KEY_MENU);   /* Transmit: D023I */
		bad += d->tx_tone != 1u + TONE_DCS_COUNT;
		settle(1);
		shot("31b-settings-dcs");
		key(KEY_UP); key(KEY_UP); key(KEY_MENU);         /* DCS Off: the DCS one goes, the CTCSS receive stays */
		bad += d->tx_tone != 0 || d->rx_tone != TONE_Ctcss[0];
		key(KEY_EXIT);
		settle(1);
		shot("31c-settings-channel-tones");
		/* 0.1.7: in channel mode the CTCSS and DCS pages change the channel, not the VFO */
		d->mode = MODE_CH;
		settle(1);
		shot("31d-settings-channel-mode-hint");
		key(KEY_MENU);                                   /* CTCSS (the cursor is on DCS's row above it? either page) */
		settle(1);
		{
			uint16_t v_rx = d->rx_tone, v_tx = d->tx_tone, r0, t0, r1, t1;
			APP_Tones(gActive, &r0, &t0);
			key(KEY_DOWN); key(KEY_MENU); key(KEY_UP); key(KEY_UP); key(KEY_MENU);     /* Receive: two steps */
			APP_Tones(gActive, &r1, &t1);
			bad += d->rx_tone != v_rx || d->tx_tone != v_tx || r1 == r0 || t1 != t0;
		}
		why_v = 1 | 8 | 2; why_r = 0x4402; why_t = 1;
		settle(1);
		shot("31e-settings-tones-channel-mode");
		why_v = 1; why_r = 0x0002;
		settle(1);
		shot("31f-settings-tones-wrong");
		key(KEY_EXIT);
		cht_on = 0; why_v = 64; why_t = 0;
		d->mode = MODE_VFO;
		settle(1);
		if (bad) {
			printf("FAIL the CTCSS / DCS pages: %d steps wrong\n", bad);
			fails++;
		} else
			printf("ok   the CTCSS / DCS pages: On, Receive, Transmit, Off as described\n");
		d->rx_tone = rx0;
		d->tx_tone = tx0;
		side_tune(gActive);
		for (int i = 0; i < 9; i++)
			key(KEY_UP);
	}
	key(KEY_DOWN); key(KEY_MENU);
	settle(1);
	shot("32-settings-channel-edit");
	key(KEY_UP); key(KEY_MENU); key(KEY_EXIT);
	key(KEY_DOWN); key(KEY_MENU);
	settle(1);
	shot("33-settings-display");
	key(KEY_EXIT); key(KEY_DOWN); key(KEY_MENU);
	settle(1);
	shot("34-settings-keys");
	key(KEY_EXIT); key(KEY_DOWN); key(KEY_DOWN); key(KEY_DOWN); key(KEY_MENU);
	settle(1);
	shot("35-settings-transmit");
	/* (0.1.1) TX range Full and its TX bands page: the factory limits, the ones with no path said so */
	gOwn.tx_range = m_range = TXRANGE_FULL;
	settle(1);
	shot("35a-settings-transmit-full");
	for (int i = 0; i < 6; i++)                  /* TX bands is the seventh row (Mic gain and Roger came in 0.1.1) */
		key(KEY_DOWN);
	key(KEY_MENU);
	settle(1);
	shot("35b-settings-tx-bands-full");
	/* (review's display nit) one factory pair of 18-1300 MHz: two rows, VHF 136-174 and UHF 400-520 */
	m_lim_one = true;                            /* (the rows are made as the TX range row is drawn: to the top first) */
	key(KEY_EXIT);
	for (int i = 0; i < 6; i++)
		key(KEY_UP);
	for (int i = 0; i < 6; i++)
		key(KEY_DOWN);
	key(KEY_MENU);
	settle(1);
	shot("35c-settings-tx-bands-one-pair");
	m_lim_one = false;
	key(KEY_EXIT);
	for (int i = 0; i < 6; i++)
		key(KEY_UP);
	gOwn.tx_range = m_range = TXRANGE_HAM;
	key(KEY_EXIT); key(KEY_DOWN); key(KEY_DOWN);
	settle(1);
	shot("36-settings-scrolled");
	UI_Go(SCR_TOOLS);
	settle(1);
	shot("37-tools");
	UI_Go(SCR_ABOUT);
	settle(1);
	shot("38-about");
	for (int i = 0; i < 7; i++)
		key(KEY_DOWN);
	key(KEY_MENU);
	settle(1);
	shot("39-credits");
	UI_Go(SCR_CHANNELS);
	settle(1);
	shot("40-channels");
	/* channels with no name: the list's rows and the home card */
	gSide[0].mode = MODE_CH; gSide[0].ch = 200; side_tune(0);
	UI_Go(SCR_CHANNELS);
	settle(1);
	shot("40b-channels-no-names");
	UI_Go(SCR_MAIN);
	settle(3);
	shot("40c-home-channel-no-name");
	gSide[0].ch = 201; side_tune(0);
	settle(3);
	shot("40d-home-channel-no-name-repeater");
	gSide[0].mode = MODE_VFO; side_tune(0);

	UI_Go(SCR_SCAN);
	s_scan_f = 14694000; settle(2);
	shot("41-scanner");
	gSide[0].mode = MODE_CH; settle(2);            /* (0.2.9) its label and the state side by side */
	shot("41b-scanner-channels");
	gSide[0].mode = MODE_VFO; settle(2);
	s_scan_paused = true; r_open = true; r_dbm = -70;
	settle(3);
	shot("42-scanner-found");
	s_scan_paused = false; r_open = false; r_dbm = -130; s_scan = false;
	UI_Go(SCR_WEATHER);
	r_open = true; r_dbm = -88;
	settle(2);
	shot("43-weather");
	r_open = false;
	UI_Go(SCR_SMETER);
	r_open = true; r_dbm = -70;
	settle(2);
	shot("44-s-meter");
	r_dbm = -45;
	settle(2);
	shot("45-s-meter-strong");
	/* 0.2.4: a frequency typed in the S-meter; the VFO's old tone doesn't go with it; 75 % */
	{
		WxSide was = gSide[gActive];
		uint8_t br = gOwn.bright;
		static const uint8_t K[6] = { KEY_1, KEY_1, KEY_8, KEY_1, KEY_0, KEY_0 };
		int bad = 0;
		gSide[gActive].mode = MODE_CH;
		gSide[gActive].rx_tone = gSide[gActive].tx_tone = 774;
		for (int i = 0; i < 4; i++)
			UI_Key(K[i], false, false);
		shot("smeter-typing");
		UI_Key(KEY_EXIT, false, false);
		UI_Key(K[3], false, false);
		for (int i = 4; i < 6; i++)
			UI_Key(K[i], false, false);
		bad += gSide[gActive].freq != 11810000u || gSide[gActive].mode != MODE_VFO || gSide[gActive].rx_tone || gSide[gActive].tx_tone;
		bad += UI_Now() != SCR_SMETER;
		gSide[gActive].rx_tone = 1000;
		UI_TypeVfo(&gSide[gActive], "1181", 4);
		bad += gSide[gActive].rx_tone != 1000;            /* the same frequency again: its tone stays */
		bad += UI_TypeVfo(&gSide[gActive], "700", 3) || gSide[gActive].freq != 11810000u;
		gOwn.bright = 3;
		static const uint8_t P[5] = { 25, 50, 75, 100, 10 };
		for (int i = 0; i < 5; i++) {
			APP_BrightStep(1);
			bad += APP_BrightPct() != P[i];
		}
		if (bad) { printf("FAIL typed frequency, tones, brightness (%d)\n", bad); fails++; }
		gSide[gActive] = was;
		gOwn.bright = br;
	}
	UI_Go(SCR_SIGNAL);
	for (int i = 0; i < 110; i++) {
		r_dbm = -125 + (i * 7 % 50) + (i > 60 ? 30 : 0);
		if (i > 90) r_dbm = -60;
		frame();
	}
	shot("46-signal");
	r_open = false; r_dbm = -130;
	UI_Go(SCR_LIGHT);
	settle(1);
	shot("47-light");
	key(KEY_DOWN);
	settle(1);
	shot("48-light-on");
	key(KEY_UP);
	UI_Go(SCR_KEYTEST);
	UI_Key(KEY_MENU, false, false);
	settle(1);
	shot("49-key-test");
	UI_Key(KEY_EQUALS, false, false);            /* the side key below B (three lines) */
	settle(1);
	shot("49b-key-test-below-b");
	UI_Key(KEY_LAMP, false, false);              /* the flashlight key */
	settle(1);
	shot("49c-key-test-flashlight");
	UI_Go(SCR_BATTERY);
	settle(1);
	shot("50-battery");
	/* the FM radio (made-up stations) */
	m_fm_name = "WAVE FM";
	UI_Go(SCR_FM);
	settle(2);
	shot("53-fm-playing");
	key(KEY_1); key(KEY_0);
	settle(1);
	shot("54-fm-typing");
	key(KEY_0); key(KEY_7);
	key(KEY_MENU);
	settle(1);
	shot("55-fm-presets");
	key(KEY_EXIT);
	/* (1.0.4) 0 with nothing typed: off, and back; a 0 inside a number isn't */
	{
		bool typed = m_fm == FM_PLAY && UI_Now() == SCR_FM, off;
		key(KEY_0);
		off = m_fm == FM_OFF && UI_Now() != SCR_FM;
		printf("%s FM: 0 inside a number types, 0 alone switches off and leaves\n", typed && off ? "ok  " : "FAIL");
		if (!typed || !off) fails++;
		m_fm = FM_PLAY;
		UI_Go(SCR_FM);
		settle(1);
	}
	m_fm_name = 0; m_fm_stereo = false; m_fm_rssi = 12; m_fm_khz = 88500;
	settle(1);
	shot("56-fm-mono-no-name");
	m_fm_seek = true; m_fm_khz = 91200;
	settle(1);
	shot("57-fm-searching");
	m_fm_seek = false; m_fm_khz = 100700; m_fm_stereo = true; m_fm_rssi = 41; m_fm_name = "WAVE FM";
	m_fm = FM_HELD;
	settle(1);
	shot("58-fm-radio-first");
	m_fm = FM_TX;
	settle(1);
	shot("59-fm-off-for-tx");
	m_fm = FM_OFF; m_fm_failed = true;
	settle(1);
	shot("60-fm-didnt-start");
	m_fm_failed = false; m_fm = FM_PLAY;
	UI_Go(SCR_MAIN);
	settle(6);
	shot("61-home-fm-playing");
	gListen = 0; r_open = true; r_dbm = -79; m_fm = FM_HELD;
	settle(4);
	shot("62-home-fm-held-a-heard");
	r_open = false; r_dbm = -130; m_fm = FM_OFF;
	settle(4);

	/* TEXT (0.2), with a made-up conversation (radio 57 is this one, 5A the other) */
	gTxr.receipts = false;
	gTxr.asked = false;
	strcpy(gTxr.call, "N0CALL");
	strcpy(gTxr.quick[0], "OK"); strcpy(gTxr.quick[1], "YES"); strcpy(gTxr.quick[2], "NO");
	strcpy(gTxr.quick[3], "ON MY WAY"); strcpy(gTxr.quick[4], "CALL ME"); strcpy(gTxr.quick[5], "WHERE ARE YOU?");
	strcpy(gTxr.quick[6], "BACK SOON"); strcpy(gTxr.quick[7], "73");
	gTxr.id = 0x57; gTxr.learned = -550;
	now_ms = 200000;
	m_syncs = 0;
	UI_Go(SCR_TEXT);
	settle(2);
	tshot("70-text-ask-receipts");               /* the first opening: receipts? No chosen */
	if (APPS2_TextView() != 4) { printf("FAIL the first opening doesn't ask about receipts\n"); fails++; }
	key(KEY_DOWN);
	tshot("70a-text-ask-yes");
	key(KEY_UP);
	key(KEY_MENU);                               /* No */
	if (!gTxr.asked || gTxr.receipts || APPS2_TextView() != 0) {
		printf("FAIL the question answered No: receipts must stay off\n");
		fails++;
	} else
		printf("ok   the receipts question: No chosen at first, MENU keeps receipts off, asked once\n");
	settle(25);                                  /* (the island's note gone) */
	tshot("70b-text-empty");
	{                                            /* 1.0.6: A/B and V/M inside TEXT */
		uint8_t side = gActive, was = m_state;
		key(KEY_AB);
		if (gActive == side || UI_Now() != SCR_TEXT) { printf("FAIL TEXT: A/B doesn't change the side\n"); fails++; }
		m_state = TXR_SENDING;
		key(KEY_AB);
		if (gActive == side) { printf("FAIL TEXT: A/B while sending\n"); fails++; }
		m_state = was;
		key(KEY_AB);
		if (gActive != side) { printf("FAIL TEXT: A/B back\n"); fails++; }
		else printf("ok   TEXT: A/B changes the side without leaving, not while it sends\n");
		side = gSide[gActive].mode;
		key(KEY_VM); key(KEY_VM);
		if (gSide[gActive].mode != side || UI_Now() != SCR_TEXT) { printf("FAIL TEXT: V/M twice\n"); fails++; }
		settle(25);
	}
	m_syncs = 14;
	tshot("70c-text-empty-heard");
	msg(false, 0x5A, TXM_HEARD, 0, "ARE YOU ON THE CALLING FREQ?");
	msg(true, 0x57, TXM_DELIVERED, 1, "YES, LOUD AND CLEAR");
	msg(false, 0x5A, TXM_HEARD, 0, "MEET AT THE TRAILHEAD AT 5:30, BRING WATER");
	msg(true, 0x57, TXM_SENDING, 1, "ON MY WAY");
	settle(2);
	tshot("71-text-sending");
	m_msg[3].tries = 3;
	tshot("71a-text-sending-try-3");
	m_msg[3].st = TXM_DELIVERED;
	m_msg[3].tries = 1;
	tshot("71b-text-delivered");
	for (const char *k = "4433"; *k; k++)
		key((uint8_t)(*k == '4' ? KEY_4 : KEY_3));
	settle(1);
	tshot("72-text-typing");
	key(KEY_HASH); key(KEY_STAR);                /* # and * both delete */
	key(KEY_MENU);
	key(KEY_DOWN); key(KEY_DOWN); key(KEY_DOWN);
	settle(1);
	tshot("73-text-quick-texts");
	key(KEY_EXIT);
	m_msg[3].st = TXM_NOTCONF;
	m_msg[3].tries = 8;
	settle(2);
	tshot("74-text-not-confirmed");
	m_msg[3].st = TXM_NOREPLY;
	tshot("74a-text-no-reply-heard");
	key(KEY_UP);                                 /* browse: the newest chosen */
	tshot("74b-text-browse");
	key(KEY_UP); key(KEY_UP);
	tshot("74c-text-browse-older");
	key(KEY_MENU);
	tshot("74d-text-message-heard");
	key(KEY_DOWN);
	tshot("74e-text-message-delivered");
	key(KEY_DOWN);
	m_msg[2].how = 3;
	key(KEY_UP);
	tshot("74f-text-message-came-swapped");
	key(KEY_DOWN);
	tshot("74g-text-message-no-reply");
	key(KEY_MENU);                               /* send again: back in the line */
	tshot("74h-text-send-again-in-line");
	key_long(KEY_STAR);
	/* GMRS 1 (one try there): the next one in 23 s, the header and the line say so */
	m_cansend = "GMRS: wait 23 s";
	gSide[0].mode = MODE_CH; gSide[0].ch = 2; side_tune(0);
	m_msg[3].st = TXM_SENT;
	m_msg[3].max = 1;
	m_msg[3].tries = 1;
	settle(2);
	tshot("75-text-gmrs-sent-wait");
	m_cansend = 0;
	for (int i = 0; i < 22; i++)                 /* 22 letters, two keys in turn (one key again would pick its next letter) */
		key(i & 1 ? KEY_3 : KEY_2);
	settle(12);
	tshot("75a-text-gmrs-count");
	key_long(KEY_STAR);
	m_msg[3].st = TXM_DELIVERED;
	tshot("75b-text-gmrs-delivered");
	gSide[0].mode = MODE_VFO; side_tune(0);
	/* the worst cases: the longest name, fifty wide letters, a busy channel */
	strcpy(gSide[0].name, "LONGNAME 123");
	gSide[0].mode = MODE_CH;
	m_state = TXR_ID;
	tshot("75c-text-long-name-sending-id");
	gSide[0].mode = MODE_VFO; side_tune(0);
	m_state = TXR_LISTEN;
	msg(false, 0x5A, TXM_HEARD, 0, "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW");
	tshot("75d-text-fifty-wide-heard");
	msg(true, 0x57, TXM_BUSY, 8, "MMMMMMMMMM MMMMMMMMMM MMMMMMMMMM MMMMMMMMMM MMMMMMMM");
	tshot("75e-text-fifty-wide-mine-busy");
	key(KEY_UP);
	key(KEY_MENU);
	tshot("75f-text-message-fifty-wide");
	key(KEY_EXIT); key(KEY_EXIT);
	m_n = 4;
	UI_Go(SCR_SETTINGS);
	for (int i = 0; i < 6; i++)
		key(KEY_DOWN);
	key(KEY_MENU);
	settle(1);
	shot("76-text-settings");
	key(KEY_DOWN); key(KEY_DOWN); key(KEY_DOWN); key(KEY_DOWN);
	settle(1);
	shot("76b-text-settings-gmrs-send");
	key(KEY_DOWN); key(KEY_MENU);
	settle(1);
	shot("77-text-quick-texts-settings");
	key(KEY_EXIT); key(KEY_EXIT); key(KEY_EXIT);
	/* a text heard outside the app (background listening): the banner on home, the badge on the grid */
	msg(false, 0x5A, TXM_HEARD, 0, "RUNNING 10 MIN LATE, SORRY");
	m_unread = 1; m_banner = true;
	gTxr.background = true;
	UI_Go(SCR_MAIN);
	settle(4);
	shot("78-home-text-banner");
	m_banner = false;
	UI_Go(SCR_APPS);
	key(KEY_STAR);                                /* the first page (the grid was left on the second) */
	settle(8);
	shot("79-apps-text-badge");
	m_unread = 0; gTxr.background = false;

	/* SCOPE around 146.520 (made-up stations, some talking now and then) */
	m_air = air_2m;
	UI_Go(SCR_SCOPE);
	for (int i = 0; i < 34 * 121; i++) {
		now_ms += 10;
		APPS2_Tick(SCR_SCOPE);
	}
	settle(1);
	shot("80-scope");
	key(KEY_STAR); key(KEY_STAR);
	for (int i = 0; i < 20 * 121; i++) {
		now_ms += 10;
		APPS2_Tick(SCR_SCOPE);
	}
	settle(1);
	shot("81-scope-500k");
	/* the repeater finder on 2 m (made-up repeaters) */
	m_air = air_rpt; m_tone = tone_rpt;
	UI_Go(SCR_FINDER);
	for (int i = 0; i < 2600; i++) {
		now_ms += 10;
		APPS2_Tick(SCR_FINDER);
	}
	settle(1);
	shot("82-finder");
	m_air = 0; m_tone = 0;
	UI_Go(SCR_MAIN);
	/* RECENT: what the radio heard (made-up) */
	{
		static const struct { uint32_t f; int dbm; uint8_t side; uint32_t ms, gap; } H[] = {
			{ 14694000, -84, 0, 6000, 50000 }, { 44600625, -71, 1, 3000, 200000 }, { 14652000, -62, 0, 12000, 400000 },
			{ 46256250, -95, 0, 2500, 20000 },
		};
		for (unsigned k = 0; k < sizeof H / sizeof H[0]; k++) {
			gListen = H[k].side; m_tuned = H[k].f; r_open = true; r_dbm = H[k].dbm;
			for (uint32_t t = 0; t < H[k].ms; t += 10) { now_ms += 10; APPS2_Background(); }
			r_open = false;
			for (uint32_t t = 0; t < H[k].gap; t += 100) { now_ms += 100; APPS2_Background(); }
		}
		gListen = 0; r_dbm = -130;
	}
	UI_Go(SCR_RECENT);
	settle(2);
	shot("83-recent");
	/* TONE SCAN: a made-up station with 100.0 Hz */
	m_tone = tone_rpt; m_tuned = 14523000;
	gSide[0].freq = 14523000; side_tune(0);
	UI_Go(SCR_TONESCAN);
	m_tuned = 14523000;
	r_open = true; r_dbm = -77;
	for (int i = 0; i < 30; i++) {
		now_ms += 10;
		APPS2_Tick(SCR_TONESCAN);
	}
	settle(1);
	shot("84-tone-scan");
	r_open = false; m_tone = 0;
	gSide[0].freq = 14652000; side_tune(0);
	/* the line editor: the call sign */
	APPS2_Edit("Call sign", gTxr.call, TXR_CALL_MAX, ED_CALL, 0);
	settle(1);
	shot("85-call-sign-editor");
	UI_Go(SCR_MAIN);
	sig_shots();                         /* the signalling apps (ui_sig.inc) */

	uniq_shots();                       /* the newer tool apps (ui_uniq.inc) */
	phone_shots();                      /* PHONE (ui_phone.inc) */
	apps3_shots();
	air_shots();                         /* 0.2.0: the signal report, name tag, position, relay (ui_air.inc) */
	zones_shots();                       /* ZONES, the channel menu and editor (ui_zones.inc) */

	core_shots();                       /* 0.2.0 (ui_core.inc) */
	look_shots();                       /* 0.2.0 (ui_look.inc) */
	sound_shots();                      /* 0.2.0 (ui_sound.inc) */

	UI_Busy("PC link", "Reading");
	shot("51-pc-link");
	UI_Update(43);                       /* 0.2.7: a new WaveX is coming over the cable */
	shot("51b-pc-link-update");
	UI_Busy("Battery empty", "5.8 V");            /* 30 s after the warning: everything off (app.c flat_off) */
	shot("52-battery-empty-off");
	(void)kt_ptt;
	printf(fails ? "FAILED %d\n" : "ok   all frames matched the panel\n", fails);
	return fails != 0;
}
