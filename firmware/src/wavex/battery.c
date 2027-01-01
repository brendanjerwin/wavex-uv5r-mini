/* WaveX Mini / wavexradio.com: the battery. Our own code.
 *
 * Facts from Open UV-5R Mini's notes on the stock firmware: the battery is ADC channel 6 (PB3); the stock 8-bit value
 * is the 10-bit result without its two low bits, and value x 435 / 10000 is the voltage; the radio's own six
 * thresholds are calibration bytes 0xF200-0xF205 (0xFF = blank). The percentage here is ours (percent(), below).
 *
 * Empty (as Open UV-5R Mini does it, app/flat.h): 6.0 V or less, two cells at 3.0 V. Counted once a second while
 * nothing is sent (sending pulls the voltage down for a moment): FLAT_WARN_S seconds of it and the radio says so,
 * as long again and it goes off (app.c). Readings under 4.0 V aren't a battery that could run the radio (no reading,
 * or a bench supply) and don't count. While the battery reads empty nothing is written to the flash. */
#include "wavex/wx.h"
#include "driver/adc.h"
#include "driver/system.h"
#include "store/calib.h"

static uint32_t s_ms;
static uint16_t s_raw16;          /* the 8-bit value x 16, smoothed */
static uint8_t  s_pct = 0xFF;
static uint8_t  s_flat_s;         /* seconds empty in a row */
static bool     s_sent;           /* something was sent since the last count */

/* 0.1.9 (three radios: 75 and 76 % with the charger's green light on): a full pack reads
 * about 7.8 V on this radio (raw 179-180, and a little less once the charger is out), not the 8.2 V 0.1.8 took. So
 * full is 7.7 V (raw 177), or the radio's fifth threshold where that is lower; the sixth (near 8.9 V) is never reached
 * and isn't used. A quarter between each two of the first four thresholds and full, straight lines. */
#define FULL_RAW  177u

static uint8_t percent(uint16_t raw)
{
	uint8_t t[5];
	bool ok = CALIB_Present();

	for (int i = 0; i < 5; i++) {
		t[i] = CALIB_Byte((uint16_t)(0x200 + i));
		if (t[i] == 0xFF || (i && t[i] <= t[i - 1]))
			ok = false;
	}
	if (ok && t[4] > FULL_RAW)
		t[4] = FULL_RAW;
	if (!ok || t[4] <= t[3]) {     /* none, or none that fit: 6.0 V .. 7.7 V */
		if (raw <= 138u)
			return 0;
		return raw >= FULL_RAW ? 100 : (uint8_t)((raw - 138u) * 100u / (FULL_RAW - 138u));
	}
	if (raw <= t[0])
		return 0;
	for (int i = 0; i < 4; i++)
		if (raw < t[i + 1])
			return (uint8_t)(i * 25 + (raw - t[i]) * 25u / (unsigned)(t[i + 1] - t[i]));
	return 100;
}

/* once a second: the smoothed voltage (centivolts, 0 = none) and whether anything was sent since the last time */
uint8_t BATT_FlatStep(uint16_t cv, bool sent)
{
	if (sent || cv < FLAT_MIN_CV || cv > FLAT_CV) {
		s_flat_s = 0;
		return FLAT_NONE;
	}
	if (s_flat_s < 255u)
		s_flat_s++;
	if (s_flat_s >= 2u * FLAT_WARN_S)
		return FLAT_OFF;
	return s_flat_s >= FLAT_WARN_S ? FLAT_WARN : FLAT_NONE;
}

bool BATT_Empty(void)
{
	uint16_t cv = BATT_CentiVolts();
	return cv >= FLAT_MIN_CV && cv <= FLAT_CV;
}

/* one reading now (the empty battery's wait, app.c): centivolts, 0 if none */
uint16_t BATT_ReadNow(void)
{
	uint16_t v = ADC_Read(ADC_CH_BATTERY, 8);
	return v == 0xFFFF ? 0 : (uint16_t)((uint32_t)(v >> 2) * 435u / 100u);
}

uint8_t BATT_Tick(void)
{
	uint16_t v;

	if (APP_Transmitting()) {
		s_sent = true;
		return FLAT_NONE;          /* not while sending: the voltage sags */
	}
	if (SYSTEM_Ms() - s_ms < 1000u)
		return FLAT_NONE;
	s_ms = SYSTEM_Ms();
	v = ADC_Read(ADC_CH_BATTERY, 8);
	if (v == 0xFFFF)
		return FLAT_NONE;
	v >>= 2;
	s_raw16 = s_raw16 ? (uint16_t)(s_raw16 - s_raw16 / 8u + v * 2u) : (uint16_t)(v * 16u);
	s_pct = percent((uint16_t)(s_raw16 / 16u));
	v = BATT_FlatStep(BATT_CentiVolts(), s_sent);
	s_sent = false;
	return (uint8_t)v;
}

uint8_t BATT_Percent(void) { return s_pct; }

uint16_t BATT_CentiVolts(void)
{
	return s_raw16 ? (uint16_t)((uint32_t)s_raw16 * 435u / 1600u) : 0;
}
