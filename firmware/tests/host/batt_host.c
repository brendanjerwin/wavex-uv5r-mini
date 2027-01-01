/* WaveX Mini / wavexradio.com: src/wavex/battery.c on a PC: when the battery counts as empty, when the radio warns and
 * when it goes off; readings while sending and under 4.0 V; no flash writes while it reads empty. */
#include <stdio.h>
#include <string.h>
#include "wavex/wx.h"
#include "driver/adc.h"
#include "store/calib.h"

static uint32_t now_ms = 5000;
static uint16_t adc = 0xFFFF;               /* the 10-bit reading, 0xFFFF none */
static bool sending;
uint32_t SYSTEM_Ms(void) { return now_ms; }
uint16_t ADC_Read(uint8_t ch, uint8_t n) { (void)ch; (void)n; return adc; }
bool APP_Transmitting(void) { return sending; }
static const uint8_t *cal;                  /* six thresholds, or none */
bool CALIB_Present(void) { return cal != 0; }
uint8_t CALIB_Byte(uint16_t off) { return cal && off >= 0x200 && off < 0x206 ? cal[off - 0x200] : 0xFF; }

static int fails;
#define CHECK(c, what) do { if (c) printf("ok   %s\n", what); else { printf("FAIL %s\n", what); fails++; } } while (0)

static void volts(unsigned cv) { adc = (uint16_t)((cv * 100u / 435u) << 2); }   /* the 10-bit value for cv centivolts */

/* n seconds of readings; returns the last result, and the first second a warning or off came */
static uint8_t seconds(int n, int *warn_at, int *off_at)
{
	uint8_t r = FLAT_NONE;
	for (int i = 1; i <= n; i++) {
		for (int k = 0; k < 100; k++) {          /* every 10 ms, as the main loop */
			now_ms += 10;
			uint8_t x = BATT_Tick();
			if (x != FLAT_NONE)
				r = x;
			if (x == FLAT_WARN && warn_at && !*warn_at)
				*warn_at = i;
			if (x == FLAT_OFF && off_at && !*off_at)
				*off_at = i;
		}
	}
	return r;
}

int main(void)
{
	int w = 0, o = 0;

	/* the pure count */
	for (int i = 1; i < 30; i++)
		if (BATT_FlatStep(590, false) != FLAT_NONE) { printf("FAIL warned at %d s\n", i); fails++; }
	CHECK(BATT_FlatStep(590, false) == FLAT_WARN, "count: 5.90 V for 30 s: the warning");
	for (int i = 31; i < 60; i++)
		BATT_FlatStep(590, false);
	CHECK(BATT_FlatStep(590, false) == FLAT_OFF, "count: 60 s: off");
	CHECK(BATT_FlatStep(601, false) == FLAT_NONE, "count: 6.01 V starts again");
	for (int i = 0; i < 29; i++)
		BATT_FlatStep(600, false);
	CHECK(BATT_FlatStep(600, true) == FLAT_NONE, "count: sending starts it again (6.00 V at 29 s, then a transmission)");
	for (int i = 0; i < 40; i++)
		BATT_FlatStep(390, false);
	CHECK(BATT_FlatStep(390, false) == FLAT_NONE, "count: 3.90 V never counts (no battery: a bench supply, no reading)");
	BATT_FlatStep(700, false);

	/* through BATT_Tick: the readings smoothed, once a second */
	volts(780);
	seconds(10, 0, 0);
	CHECK(!BATT_Empty() && BATT_CentiVolts() >= 770 && BATT_CentiVolts() <= 790, "7.8 V: not empty");
	volts(590);
	{
		int empty_at = 0;
		w = o = 0;
		for (int i = 1; i <= 120; i++) {
			seconds(1, &w, &o);
			if (w && w == 1)
				w = i;
			if (o && o == 1)
				o = i;
			if (!empty_at && BATT_Empty())
				empty_at = i;
		}
		CHECK(empty_at > 0 && BATT_Empty(), "5.9 V: reads empty (no flash writes)");
		CHECK(w == empty_at + 29, "5.9 V: the warning 30 s after the readings (smoothed) reach 6.0 V");
		CHECK(o == w + 30, "5.9 V: off 30 s after the warning");
		printf("     (empty from %d s after the drop, the smoothing taking the first seconds; warning at %d s, off at %d s)\n",
		       empty_at, w, o);
	}
	/* a transmission in the middle starts the count again */
	volts(780);
	seconds(20, 0, 0);
	volts(590);
	w = o = 0;
	seconds(25, &w, &o);
	sending = true;
	seconds(2, &w, &o);
	sending = false;
	seconds(25, &w, &o);
	CHECK(!w && !o, "empty readings with a transmission between: no warning yet (the count starts again)");
	/* 0.1.9: the percentage. A full pack reads about 7.8 V on this radio. Made-up thresholds, the shape of a real radio's */
	{
		static const uint8_t real[6] = { 138, 146, 156, 166, 182, 206 }, low[6] = { 130, 140, 150, 160, 170, 180 },
		                     odd[6] = { 150, 160, 170, 180, 190, 200 };
		volts(783); seconds(40, 0, 0);
		CHECK(BATT_Percent() == 100, "no thresholds: 7.83 V is 100 %");
		volts(690); seconds(40, 0, 0);
		CHECK(BATT_Percent() > 40 && BATT_Percent() < 60, "... 6.9 V about half");
		cal = real;
		volts(783); seconds(40, 0, 0);
		CHECK(BATT_Percent() == 100, "charged, 7.83 V (0.1.8: 76 %): 100 %");
		volts(774); seconds(40, 0, 0);
		CHECK(BATT_Percent() == 100, "... and with the charger out, 7.74 V");
		volts(830); seconds(40, 0, 0);
		CHECK(BATT_Percent() == 100, "8.3 V: 100 %");
		volts(750); seconds(40, 0, 0);
		CHECK(BATT_Percent() >= 80 && BATT_Percent() < 95, "7.5 V: between 80 and 95 %");
		volts(700); seconds(40, 0, 0);
		CHECK(BATT_Percent() >= 45 && BATT_Percent() <= 70, "7.0 V: the middle");
		volts(605); seconds(40, 0, 0);
		CHECK(BATT_Percent() <= 5, "6.05 V: 5 % or less");
		int last = 0, down = 0;
		for (unsigned v = 600; v <= 840; v += 4) {
			volts(v); seconds(40, 0, 0);
			if (BATT_Percent() < last) down++;
			last = BATT_Percent();
		}
		CHECK(!down && last == 100, "6.0 to 8.4 V: never goes back");
		cal = low;
		volts(745); seconds(40, 0, 0);
		CHECK(BATT_Percent() == 100, "a fifth threshold at 7.4 V: full there");
		cal = odd;
		volts(783); seconds(40, 0, 0);
		CHECK(BATT_Percent() == 100, "a fourth threshold above full: the plain line");
		cal = 0;
	}
	/* no reading at all: nothing */
	adc = 0xFFFF;
	w = o = 0;
	seconds(100, &w, &o);
	CHECK(!o, "no battery reading: never off");
	printf(fails ? "%d FAILED\n" : "all passed\n", fails);
	return fails ? 1 : 0;
}
