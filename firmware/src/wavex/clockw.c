/* WaveX Mini / wavexradio.com: CLOCK's stopwatch and countdown timer (clockw.h). Our own code. */
#include "wavex/clockw.h"

void CLK_Init(ClockW *c)
{
	for (unsigned i = 0; i < sizeof *c; i++)
		((uint8_t *)c)[i] = 0;
	c->cd_set = 5u * 60u;
	c->cd_left = 5u * 60u * 1000u;
}

uint32_t CLK_SwMs(const ClockW *c, uint32_t now) { return c->sw_acc + (c->sw_run ? now - c->sw_t0 : 0u); }

void CLK_SwStartStop(ClockW *c, uint32_t now)
{
	if (c->sw_run)
		c->sw_acc += now - c->sw_t0;
	else
		c->sw_t0 = now;
	c->sw_run = !c->sw_run;
}

void CLK_SwLapReset(ClockW *c, uint32_t now)
{
	if (c->sw_run) {
		uint32_t t = CLK_SwMs(c, now);
		for (unsigned i = CLK_LAPS - 1u; i > 0; i--)
			c->lap[i] = c->lap[i - 1u];
		c->lap[0] = t - c->sw_lap_at;
		c->sw_lap_at = t;
		c->laps++;
		return;
	}
	c->sw_acc = c->sw_lap_at = 0;
	c->laps = 0;
	for (unsigned i = 0; i < CLK_LAPS; i++)
		c->lap[i] = 0;
}

uint32_t CLK_CdLeftMs(const ClockW *c, uint32_t now)
{
	if (!c->cd_run)
		return c->cd_left;
	return (int32_t)(c->cd_end - now) > 0 ? c->cd_end - now : 0u;
}

void CLK_CdSet(ClockW *c, uint16_t secs, bool repeat, bool id)
{
	if (secs > CLK_CD_MAX)
		secs = CLK_CD_MAX;
	c->cd_set = secs;
	c->cd_left = (uint32_t)secs * 1000u;
	c->cd_run = false;
	c->cd_repeat = repeat;
	c->cd_id = id;
	c->rings = 0;
}

void CLK_CdStartStop(ClockW *c, uint32_t now)
{
	if (c->cd_run) {
		c->cd_left = CLK_CdLeftMs(c, now);
		c->cd_run = false;
		return;
	}
	if (!c->cd_left)
		c->cd_left = (uint32_t)c->cd_set * 1000u;
	if (!c->cd_left)
		return;                              /* nothing set */
	c->cd_end = now + c->cd_left;
	c->cd_run = true;
}

void CLK_CdReset(ClockW *c)
{
	c->rings = 0;
	c->cd_run = false;
	c->cd_left = (uint32_t)c->cd_set * 1000u;
}

bool CLK_CdTick(ClockW *c, uint32_t now)
{
	if (!c->cd_run || (int32_t)(c->cd_end - now) > 0)
		return false;
	c->rings++;
	if (c->cd_repeat && c->cd_set) {
		c->cd_end += (uint32_t)c->cd_set * 1000u;   /* again from the moment it rang: no drift */
		if ((int32_t)(c->cd_end - now) <= 0)        /* (far behind: from now) */
			c->cd_end = now + (uint32_t)c->cd_set * 1000u;
	} else {
		c->cd_run = false;
		c->cd_left = 0;
	}
	return true;
}

uint16_t CLK_Typed(uint16_t s, uint8_t d)
{
	/* the digits typed so far as MMSS, one more in from the right */
	uint32_t mmss = (uint32_t)(s / 60u) * 100u + s % 60u;
	mmss = (mmss * 10u + d) % 10000u;
	{
		uint32_t m = mmss / 100u, sec = mmss % 100u, v = m * 60u + (sec > 59u ? 59u : sec);
		return (uint16_t)(v > CLK_CD_MAX ? CLK_CD_MAX : v);
	}
}

static char *two(char *b, uint32_t v)
{
	b[0] = (char)('0' + v / 10u % 10u);
	b[1] = (char)('0' + v % 10u);
	return b + 2;
}

char *CLK_Fmt(char *b, uint32_t ms, bool hundredths)
{
	/* the stopwatch (hundredths) goes on into hours; the timer is minutes and seconds, as it is typed (up to 99:59) */
	uint32_t s = ms / 1000u, h = hundredths ? s / 3600u : 0u, m = hundredths ? s / 60u % 60u : s / 60u;
	char *p = b;

	if (h) {
		if (h >= 10u)
			*p++ = (char)('0' + h / 10u % 10u);
		*p++ = (char)('0' + h % 10u);
		*p++ = ':';
		p = two(p, m);
	} else if (m >= 10u)
		p = two(p, m);
	else
		*p++ = (char)('0' + m);
	*p++ = ':';
	p = two(p, s % 60u);
	if (hundredths) {
		*p++ = '.';
		if (h)
			*p++ = (char)('0' + ms / 100u % 10u);     /* past an hour: tenths (it must still fit) */
		else
			p = two(p, ms / 10u % 100u);
	}
	*p = 0;
	return b;
}
