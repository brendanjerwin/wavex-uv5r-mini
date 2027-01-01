/* WaveX Mini / wavexradio.com: multi-tap typing (mtap.h). Our own code. */
#include "wavex/mtap.h"

#define AFTER(a, b) ((int32_t)((uint32_t)(a) - (uint32_t)(b)) >= 0)

static const char *const s_keys[10] = {
	" 0", ".,?!-/@':1", "ABC2", "DEF3", "GHI4", "JKL5", "MNO6", "PQRS7", "TUV8", "WXYZ9"
};

const char *MTAP_Chars(uint8_t d) { return d < 10u ? s_keys[d] : ""; }

static unsigned len(const char *s)
{
	unsigned n = 0;

	while (s[n])
		n++;
	return n;
}

void MTAP_Init(Mtap *m)
{
	MTAP_Clear(m);
	m->mode = MTAP_ABC;
}

void MTAP_Clear(Mtap *m)
{
	for (unsigned i = 0; i <= MTAP_MAX; i++)
		m->s[i] = 0;
	m->n = 0;
	m->key = -1;
	m->idx = 0;
}

void MTAP_Commit(Mtap *m) { m->key = -1; }

bool MTAP_Choosing(const Mtap *m) { return m->key >= 0; }

void MTAP_Mode(Mtap *m, uint8_t mode)
{
	MTAP_Commit(m);
	m->mode = mode == MTAP_123 ? MTAP_123 : MTAP_ABC;
}

static void add(Mtap *m, char c)
{
	if (m->n < MTAP_MAX) {
		m->s[m->n++] = c;
		m->s[m->n] = 0;
	}
}

void MTAP_Key(Mtap *m, uint8_t d, uint32_t now)
{
	const char *set;

	if (d > 9u)
		return;
	if (m->mode == MTAP_123) {
		MTAP_Commit(m);
		add(m, (char)('0' + d));
		return;
	}
	set = s_keys[d];
	if (m->key == (int8_t)d && !AFTER(now, m->t + MTAP_WAIT_MS) && m->n) {
		m->idx = (uint8_t)((m->idx + 1u) % len(set));   /* the same key soon after: its next character */
		m->s[m->n - 1u] = set[m->idx];
		m->t = now;
		return;
	}
	MTAP_Commit(m);
	if (m->n >= MTAP_MAX)
		return;
	add(m, set[0]);
	m->key = (int8_t)d;
	m->idx = 0;
	m->t = now;
}

void MTAP_Tick(Mtap *m, uint32_t now)
{
	if (m->key >= 0 && AFTER(now, m->t + MTAP_WAIT_MS))
		MTAP_Commit(m);
}

void MTAP_Del(Mtap *m)
{
	MTAP_Commit(m);
	if (m->n)
		m->s[--m->n] = 0;
}

void MTAP_Set(Mtap *m, const char *s)
{
	MTAP_Clear(m);
	while (*s && m->n < MTAP_MAX)
		add(m, *s++);
}
