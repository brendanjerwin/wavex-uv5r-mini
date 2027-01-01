/* WaveX Mini / wavexradio.com: SMART SCAN (smart.h). Our own code. */
#include "wavex/smart.h"

#define GAP      4u                   /* looks at others before the same busy one again */
#define FADE_MS  60000u

static SmartEnt *find(Smart *s, uint16_t key)
{
	for (unsigned i = 0; i < SM_N; i++)
		if (s->e[i].score && s->e[i].key == key)
			return &s->e[i];
	return 0;
}

void SM_Start(Smart *s, uint32_t sig, uint32_t now)
{
	if (s->sig != sig) {
		for (unsigned i = 0; i < SM_N; i++)
			s->e[i].score = 0;
		s->sig = sig;
		s->fade_ms = now;
	}
	s->was_hot = false;
	SM_Round(s);
}

void SM_Round(Smart *s) { s->plain_ms = s->hot_ms = 0; }

bool SM_Hot(Smart *s, uint16_t *key)
{
	SmartEnt *b = 0;
	unsigned best = 0;

	if (s->was_hot || s->hot_ms > 2u * s->plain_ms) {
		s->was_hot = false;
		return false;
	}
	for (unsigned i = 0; i < SM_N; i++) {
		SmartEnt *e = &s->e[i];
		unsigned w = (unsigned)e->score * e->age;
		if (e->score && e->age >= GAP && w > best) {
			best = w;
			b = e;
		}
	}
	if (!b)
		return false;
	*key = b->key;
	s->was_hot = true;
	return true;
}

void SM_Looked(Smart *s, uint16_t key, uint32_t ms)
{
	if (s->was_hot)
		s->hot_ms += ms;
	else
		s->plain_ms += ms;
	for (unsigned i = 0; i < SM_N; i++) {
		if (s->e[i].key == key)
			s->e[i].age = 0;
		else if (s->e[i].age < 255u)
			s->e[i].age++;
	}
}

void SM_Heard(Smart *s, uint16_t key, uint8_t more)
{
	SmartEnt *e = find(s, key);

	if (!e) {                             /* a free place, or the least busy one's */
		e = &s->e[0];
		for (unsigned i = 0; i < SM_N; i++)
			if (s->e[i].score < e->score)
				e = &s->e[i];
		e->key = key;
		e->score = 0;
		e->age = 0;
	}
	e->score = (uint8_t)(e->score + more > 240u ? 240u : e->score + more);
}

void SM_Skip(Smart *s, uint16_t key)
{
	SmartEnt *e = find(s, key);
	if (e)
		e->score /= 4u;
}

void SM_Fade(Smart *s, uint32_t now)
{
	if (now - s->fade_ms < FADE_MS)
		return;
	s->fade_ms = now;
	for (unsigned i = 0; i < SM_N; i++)
		if (s->e[i].score)
			s->e[i].score = (uint8_t)(s->e[i].score - (s->e[i].score + 7u) / 8u);
}

uint8_t SM_Busy(const Smart *s)
{
	uint8_t n = 0;
	for (unsigned i = 0; i < SM_N; i++)
		n = (uint8_t)(n + (s->e[i].score != 0));
	return n;
}
