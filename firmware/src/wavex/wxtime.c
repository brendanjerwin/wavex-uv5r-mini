/* WaveX Mini / wavexradio.com: the time of day from RDS clock time, and RadioText (wxtime.h). Our own code. */
#include "wavex/wxtime.h"
#include "wavex/wx.h"
#include "driver/system.h"
#include "radio/rds.h"

static bool     s_valid;
static int32_t  s_day;          /* UTC days since 1970-01-01 at s_ms */
static uint32_t s_sec;          /* UTC seconds of that day at s_ms */
static uint32_t s_ms;           /* SYSTEM_Ms when it was set */
static int8_t   s_off;          /* half hours */
static uint8_t  s_last[6];      /* the clock time last taken (year - 2000, month, day, hour, minute, offset) */

/* days since 1970-01-01 for a date, and back (the proleptic Gregorian calendar) */
static int32_t days_of(int32_t y, int32_t m, int32_t d)
{
	int32_t era, yoe, doy, doe;
	y -= m <= 2;
	era = (y >= 0 ? y : y - 399) / 400;
	yoe = y - era * 400;
	doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
	doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	return era * 146097 + doe - 719468;
}

static void date_of(int32_t z, uint16_t *y, uint8_t *m, uint8_t *d)
{
	int32_t era, doe, yoe, doy, mp, yy;
	z += 719468;
	era = (z >= 0 ? z : z - 146096) / 146097;
	doe = z - era * 146097;
	yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	yy = yoe + era * 400;
	doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
	mp = (5 * doy + 2) / 153;
	*d = (uint8_t)(doy - (153 * mp + 2) / 5 + 1);
	*m = (uint8_t)(mp < 10 ? mp + 3 : mp - 9);
	*y = (uint16_t)(yy + (*m <= 2));
}

bool WXT_Set(uint16_t y, uint8_t mo, uint8_t d, uint8_t h, uint8_t mi, int8_t off, uint32_t ms)
{
	static const uint8_t DAYS[12] = { 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	if (y < 2020u || y > 2099u || mo < 1u || mo > 12u || d < 1u || d > DAYS[mo - 1u] || h > 23u || mi > 59u
	    || off < -28 || off > 28)
		return false;
	if (mo == 2u && d == 29u && (y % 4u))
		return false;
	s_day = days_of(y, mo, d);
	s_sec = (uint32_t)h * 3600u + mi * 60u;
	s_off = off;
	s_ms = ms;
	s_valid = true;
	return true;
}

/* the local time now: days since 1970 and seconds of the day */
static void local_now(int32_t *day, uint32_t *sec)
{
	uint32_t el = (SYSTEM_Ms() - s_ms) / 1000u;
	int32_t s = (int32_t)(s_sec + el % 86400u) + s_off * 1800;
	int32_t dd = s_day + (int32_t)(el / 86400u);
	while (s < 0) {
		s += 86400;
		dd--;
	}
	while (s >= 86400) {
		s -= 86400;
		dd++;
	}
	*day = dd;
	*sec = (uint32_t)s;
}

bool WXT_TimeValid(void) { return s_valid; }
int8_t WXT_Offset(void) { return s_valid ? s_off : 0; }
uint32_t WXT_Age(void) { return s_valid ? (SYSTEM_Ms() - s_ms) / 1000u : 0; }

uint32_t WXT_Seconds(void)
{
	int32_t day;
	uint32_t sec;
	if (!s_valid)
		return 0;
	local_now(&day, &sec);
	return sec;
}

void WXT_Date(uint16_t *y, uint8_t *m, uint8_t *d)
{
	int32_t day;
	uint32_t sec;
	if (!s_valid) {
		*y = 0;
		*m = *d = 0;
		return;
	}
	local_now(&day, &sec);
	date_of(day, y, m, d);
}

char *WXT_Format(char *b)
{
	uint32_t s = WXT_Seconds(), h = s / 3600u, mi = s / 60u % 60u;
	b[0] = 0;
	if (!s_valid)
		return b;
	wx_dec(b, h % 12u ? h % 12u : 12u, 0);
	wx_cat(b, ":");
	wx_dec(b + wx_strlen(b), mi, 2);
	wx_cat(b, h < 12u ? " AM" : " PM");
	return b;
}

/* FM_Poll, after the decoder ran: a clock time it has decoded (only from blocks that needed no correction) that differs
 * from the one taken last is the next minute's: taken. (The decoder starts again on a new station: one with the same
 * minute isn't taken twice.) */
void WXT_Rds(void)
{
	const RdsInfo_t *r = RDS_Info();
	uint8_t now[6];

	if (!r || !r->ct)
		return;
	now[0] = (uint8_t)(r->ct_year - 2000u);
	now[1] = r->ct_month;
	now[2] = r->ct_day;
	now[3] = r->ct_hour;
	now[4] = r->ct_min;
	now[5] = (uint8_t)r->ct_offset;
	for (unsigned i = 0; i < 6u; i++)
		if (now[i] != s_last[i]) {
			if (WXT_Set(r->ct_year, r->ct_month, r->ct_day, r->ct_hour, r->ct_min, r->ct_offset, SYSTEM_Ms()))
				for (unsigned k = 0; k < 6u; k++)
					s_last[k] = now[k];
			break;
		}
}

/* ------------------------------------------------------------------------------------------- RadioText */
int WXT_Text(char *out, int max)
{
	const RdsInfo_t *r = RDS_Info();
	int n = 0;

	out[0] = 0;
	if (!r || !FM_Station())                     /* (the FM radio playing a station whose RDS is decoded) */
		return 0;
	for (int i = 0; i < 64 && r->rt[i] && n < max - 1; i++) {
		char c = r->rt[i];
		if (c == ' ' && (!n || out[n - 1] == ' '))
			continue;
		out[n++] = c;
	}
	while (n && out[n - 1] == ' ')
		n--;
	out[n] = 0;
	return n;
}
