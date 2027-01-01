/* WaveX Mini / wavexradio.com: RECENT's log (recent.h). Our own code. */
#include "wavex/recent.h"

void RECENT_Init(Recent *r)
{
	uint8_t *p = (uint8_t *)r;

	for (unsigned i = 0; i < sizeof *r; i++)
		p[i] = 0;
}

static RecentItem *newest(Recent *r) { return r->n ? &r->it[r->head] : 0; }

void RECENT_Open(Recent *r, uint8_t side, uint32_t f, uint32_t now)
{
	RecentItem *it = newest(r);

	if (r->open)
		RECENT_Close(r, now);
	r->open = true;
	if (it && it->f == f && it->side == side && now - it->t1 < RECENT_MERGE_MS) {
		it->t1 = now;                       /* the same conversation, heard again */
		if (it->count < 0xFFFFu)
			it->count++;
		r->fresh = false;
		return;
	}
	r->head = r->n ? (uint8_t)((r->head + 1u) % RECENT_N) : 0;
	if (r->n < RECENT_N)
		r->n++;
	it = &r->it[r->head];
	it->f = f;
	it->side = side;
	it->t0 = it->t1 = now;
	it->tone = 0;
	it->peak = -128;
	it->count = 1;
	r->fresh = true;
}

void RECENT_Level(Recent *r, int dbm, uint16_t tone, uint32_t now)
{
	RecentItem *it = newest(r);

	if (!r->open || !it)
		return;
	if (dbm > it->peak)
		it->peak = (int8_t)(dbm > 0 ? 0 : dbm < -127 ? -127 : dbm);
	if (tone && tone != 0xFFFFu)
		it->tone = tone;
	it->t1 = now;
}

void RECENT_Close(Recent *r, uint32_t now)
{
	RecentItem *it = newest(r);

	if (!r->open || !it)
		return;
	r->open = false;
	it->t1 = now;
	if (r->fresh && now - it->t0 < RECENT_MIN_MS) {    /* a blip: forget it */
		r->n--;
		r->head = r->n ? (uint8_t)((r->head + RECENT_N - 1u) % RECENT_N) : 0;
	}
	r->fresh = false;
}

uint8_t RECENT_Count(const Recent *r) { return r->n; }

const RecentItem *RECENT_At(const Recent *r, uint8_t i)
{
	if (i >= r->n)
		return 0;
	return &r->it[(r->head + RECENT_N - i) % RECENT_N];
}

static char *num(char *b, uint32_t v)
{
	char t[11];
	int n = 0, i = 0;

	do {
		t[n++] = (char)('0' + v % 10u);
		v /= 10u;
	} while (v && n < 10);
	while (n)
		b[i++] = t[--n];
	b[i] = 0;
	return b + i;
}

char *RECENT_Ago(char *b, uint32_t now, uint32_t t)
{
	uint32_t s = (now - t) / 1000u;
	char *e;

	if (s < 5u) {
		b[0] = 'n'; b[1] = 'o'; b[2] = 'w'; b[3] = 0;
		return b;
	}
	if (s < 60u) {
		e = num(b, s);
		e[0] = ' '; e[1] = 's'; e[2] = 0;
	} else if (s < 3600u) {
		e = num(b, s / 60u);
		e[0] = ' '; e[1] = 'm'; e[2] = 'i'; e[3] = 'n'; e[4] = 0;
	} else if (s < 86400u) {
		e = num(b, s / 3600u);
		e[0] = ' '; e[1] = 'h'; e[2] = 0;
	} else {
		e = num(b, s / 86400u);
		e[0] = ' '; e[1] = 'd'; e[2] = 0;
	}
	return b;
}
