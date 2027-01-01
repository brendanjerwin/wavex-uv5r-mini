/* WaveX Mini / wavexradio.com: the scanner (scan.c) against a receiver whose squelch says "signal" some time after a
 * step is tuned (1.0.4, a tester: a signal seen only the second time round). Our own code. */
#include <stdio.h>
#include <string.h>
#include "../../src/wavex/scan.c"

static uint32_t now_ms, tuned_ms;
static uint32_t sig_f, sig_delay;
static uint16_t sig_lv = 160, noise_lv = 70;
static int tunes, fails;
WxSide gSide[2]; uint8_t gActive, gListen, gEntryN, gWxSqKind; WxOwn gOwn; StockSettings_t gStock; WxX gX;
uint32_t SYSTEM_Ms(void) { return now_ms; }
void WR_Tune(const WxTune *t) { (void)t; tuned_ms = now_ms; tunes++; }
static bool here(void) { return gSide[0].t.rx == sig_f; }
uint16_t WR_Rssi(void) { return now_ms - tuned_ms < 40u ? 0 : here() ? sig_lv : (uint16_t)(noise_lv + tunes % 5); }
bool WR_Carrier(void) { return here() && now_ms - tuned_ms >= sig_delay; }
bool WR_Open(void) { return false; }
bool WR_MonitorOn(void) { return false; }
uint16_t APP_Step(uint8_t s) { (void)s; return 1250u; }
void APP_SideChanged(uint8_t s) { (void)s; } void APP_Retune(void) {} void APP_ChPowerDrop(uint8_t s) { (void)s; }
bool APP_Transmitting(void) { return false; }
void UI_Draw(bool f) { (void)f; } Screen_t UI_Now(void) { return SCR_MAIN; } void FM_Stop(void) {}
bool CHANNEL_Load(uint16_t n, Channel_t *c) { (void)n; (void)c; return false; } bool CHANNEL_Filled(uint16_t n) { (void)n; return false; }
int ZN_Next(uint8_t s, int n, int d) { (void)s; (void)n; (void)d; return -1; } bool ZN_InScan(uint8_t s, uint16_t c) { (void)s; (void)c; return false; }
bool SIMPLE_On(void) { return false; } static uint8_t h_fm; uint8_t FM_State(void) { return h_fm; } bool RELAY_On(void) { return false; } bool APPS2_HoldsRadio(void) { return false; }
bool APPS_OnTones(void) { return false; } bool TXR_Out(void) { return false; }
void wx_strcpy(char *d, const char *s, int n) { (void)d; (void)s; (void)n; }

/* a VFO scan from 146.000, a signal steps further on: found on the first pass? */
static bool first_pass(uint32_t delay, uint16_t lv)
{
	now_ms += 1000; tunes = 0;
	sig_f = 14600000u + 20u * 1250u; sig_delay = delay; sig_lv = lv;
	gSide[0].mode = MODE_VFO; gSide[0].freq = 14600000u;
	SCAN_Start(0);
	for (int i = 0; i < 400 && !SCAN_Paused(); i++) { now_ms += 10; SCAN_Tick(); if (SCAN_Freq() > sig_f) break; }
	{ bool r = SCAN_Paused() && SCAN_Freq() == sig_f; SCAN_Stop(); return r; }
}
#define CHECK(c, what) do { bool k_ = (c); printf("%s %s\n", k_ ? "ok  " : "FAIL", what); fails += !k_; } while (0)
int main(void)
{
	uint32_t t0;
	int d, last = 0;
	for (d = 40; d <= 200; d += 5) if (first_pass((uint32_t)d, 160)) last = d;
	printf("     (the slowest squelch still caught the first time: %d ms after tuning)\n", last);
	CHECK(last >= 130, "a clear signal whose squelch opens up to 130 ms after the step is found on the first pass");
	CHECK(first_pass(80, 74), "a weak one, one yes at the last look: waited for");
	CHECK(!first_pass(500, 160), "a level without a squelch: the scan goes on");
	sig_f = 0; tunes = 0; gSide[0].freq = 14600000u; now_ms += 1000; SCAN_Start(0); t0 = now_ms;
	for (int i = 0; i < 1000; i++) { now_ms += 10; SCAN_Tick(); }
	printf("     (empty: %u ms a step)\n", (unsigned)((now_ms - t0) / (unsigned)tunes));
	CHECK((now_ms - t0) / (unsigned)tunes <= 80u, "empty steps as fast as before (80 ms)");
	SCAN_Stop();
	{	/* 1.0.5: dual watch rests while the FM radio plays, and goes on after it */
		int away = 0; gStock.raw[SET_DUAL_WATCH] = 1; gSide[0].t.rx = 14652000u; gSide[1].t.rx = 44600000u; gActive = gListen = 0; DW_Reset();
		h_fm = FM_PLAY; for (int i = 0; i < 500; i++) { now_ms += 10; DW_Tick(); away += gListen != 0; }
		CHECK(DW_On() && !away, "FM plays: no looks at the other side (each a tick in the speaker)");
		h_fm = FM_OFF; for (int i = 0; i < 500; i++) { now_ms += 10; DW_Tick(); away += gListen != 0; }
		CHECK(away > 50, "FM off: dual watch as before");
	}
	printf("%s\n", fails ? "FAILED" : "all ok");
	return fails != 0;
}
