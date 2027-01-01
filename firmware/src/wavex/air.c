/* WaveX Mini / wavexradio.com: the names heard, a position in a text, the relay's rules (air.h). Our own code; no
 * hardware here. */
#include "wavex/air.h"
#include "wavex/aprs.h"

#define AFTER(a, b) ((int32_t)((uint32_t)(a) - (uint32_t)(b)) >= 0)

static char *put(char *b, const char *s)
{
	while (*s)
		*b++ = *s++;
	*b = 0;
	return b;
}

static void copy(char *d, const char *s, unsigned max)
{
	unsigned i;

	for (i = 0; i < max && s[i]; i++)
		d[i] = s[i];
	d[i] = 0;
}

static unsigned len(const char *s)
{
	unsigned n = 0;

	while (s[n])
		n++;
	return n;
}

static bool same(const char *a, const char *b)
{
	while (*a && *a == *b) {
		a++;
		b++;
	}
	return *a == *b;
}

/* ------------------------------------------------------------------------------------------- the names heard */
void WHO_Add(WhoList *l, const char *name, const char *call, uint32_t f, uint32_t now)
{
	unsigned i;

	for (i = 0; i < l->n; i++)             /* the same station there again: its line moves up */
		if (l->it[i].f == f && same(l->it[i].call, call) && same(l->it[i].name, name))
			break;
	if (i == l->n && l->n < WHO_N)
		l->n++;
	if (i == WHO_N)
		i--;
	for (; i; i--)
		l->it[i] = l->it[i - 1];
	copy(l->it[0].name, name, TXT_NAME);
	copy(l->it[0].call, call, TXT_NAME);
	l->it[0].f = f;
	l->it[0].t = now;
}

char *WHO_Text(char *b, const WhoOne *w)
{
	char *p = put(b, w->name);

	if (w->name[0] && w->call[0])
		p = put(p, " ");
	put(p, w->call);
	return b;
}

const WhoOne *WHO_Find(const WhoList *l, uint32_t f, uint32_t t0, uint32_t t1)
{
	for (unsigned i = 0; i < l->n; i++)    /* the tag ends the transmission: inside it, or a moment after */
		if (l->it[i].f == f && AFTER(l->it[i].t, t0) && AFTER(t1 + 2000u, l->it[i].t))
			return &l->it[i];
	return 0;
}

/* ------------------------------------------------------------------------------------------- a position in a text */
static char *deg(char *b, int32_t v)
{
	uint32_t a = (uint32_t)(v < 0 ? -v : v), d = a / 100000u, f = a % 100000u;

	if (v < 0)
		*b++ = '-';
	if (d >= 100u)
		*b++ = (char)('0' + d / 100u);
	if (d >= 10u)
		*b++ = (char)('0' + d / 10u % 10u);
	*b++ = (char)('0' + d % 10u);
	*b++ = '.';
	for (uint32_t k = 10000u; k; k /= 10u)
		*b++ = (char)('0' + f / k % 10u);
	*b = 0;
	return b;
}

char *POS_Put(char *b, int32_t la, int32_t lo)
{
	char *p = deg(put(b, "POS "), la);

	*p++ = ',';
	deg(p, lo);
	return b;
}

static bool dig(char c) { return c >= '0' && c <= '9'; }
static char up(char c) { return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c; }

/* the end of a number of degrees that starts at i: an optional sign or letter, 1-3 digits, a point, three decimals or
 * more, an optional letter; 0: there is none */
static unsigned number(const char *s, unsigned i, char pos, char neg)
{
	unsigned n;

	if (s[i] == '+' || s[i] == '-' || up(s[i]) == pos || up(s[i]) == neg)
		i++;
	for (n = 0; dig(s[i]); i++)
		n++;
	if (!n || n > 3u || s[i] != '.')
		return 0;
	i++;
	for (n = 0; dig(s[i]); i++)
		n++;
	if (n < 3u)
		return 0;
	if (up(s[i]) == pos || up(s[i]) == neg)
		i++;
	return i;
}

static bool grid_at(const char *s, int32_t *la, int32_t *lo)   /* "POS FN31PR" (4, 6 or 8 characters) */
{
	char g[9];
	unsigned i = 0;

	if (up(s[0]) != 'P' || up(s[1]) != 'O' || up(s[2]) != 'S' || s[3] != ' ')
		return false;
	for (s += 4; *s && *s != ' '; s++) {
		if (i == 8u)
			return false;
		g[i++] = up(*s);
	}
	g[i] = 0;
	return APRS_FromGrid(g, la, lo);
}

bool POS_Find(const char *s, int32_t *la, int32_t *lo)
{
	char t[40];

	for (unsigned i = 0; s[i]; i++) {
		unsigned a, b, n = 0;

		if (i && (dig(s[i - 1]) || s[i - 1] == '.' || s[i - 1] == '-' || s[i - 1] == '+'))
			continue;                      /* inside a number */
		a = number(s, i, 'N', 'S');
		if (!a)
			continue;
		b = a;
		while (s[b] == ' ' || s[b] == ',')
			b++;
		if (b == a || !(b = number(s, b, 'E', 'W')) || b - i >= sizeof t || dig(s[b]) || s[b] == '.')
			continue;
		for (unsigned k = i; k < b; k++)
			t[n++] = up(s[k]);
		t[n] = 0;
		if (APRS_ParseLatLon(t, la, lo))
			return true;
	}
	for (unsigned i = 0; s[i]; i++)
		if ((!i || s[i - 1] == ' ') && grid_at(s + i, la, lo))
			return true;
	return false;
}

/* ------------------------------------------------------------------------------------------- the relay's rules */
static uint32_t rnd(Rly *r, uint32_t n)
{
	uint32_t x = r->rnd;

	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	r->rnd = x;
	return x % n;
}

void RLY_Init(Rly *r, uint32_t seed, uint32_t now)
{
	uint8_t *p = (uint8_t *)r;

	for (unsigned i = 0; i < sizeof *r; i++)
		p[i] = 0;
	r->rnd = seed | 1u;
	r->air = RLY_AIR_MS;
	r->air_t = now;
	r->out = 0xFFu;
}

void RLY_Forget(Rly *r)
{
	for (unsigned i = 0; i < RLY_Q; i++)
		r->q[i].on = false;
	r->col = r->rp_on = false;             /* (what was passed on stays known: never twice) */
	r->out = 0xFFu;
}

static void leave(Rly *r, uint8_t why)
{
	r->left++;
	r->why = why;
}

static int seen(const Rly *r, uint8_t id, uint8_t num, uint32_t now)
{
	for (unsigned i = 0; i < RLY_SEEN_N; i++)
		if (r->seen[i].on && r->seen[i].id == id && r->seen[i].num == num && now - r->seen[i].t < RLY_SEEN_MS)
			return (int)i;
	return -1;
}

static void remember(Rly *r, uint8_t id, uint8_t num, uint32_t now)
{
	unsigned k = 0;

	for (unsigned i = 0; i < RLY_SEEN_N; i++) {        /* a free place, or the oldest */
		if (!r->seen[i].on) {
			k = i;
			break;
		}
		if (now - r->seen[i].t > now - r->seen[k].t)
			k = i;
	}
	r->seen[k].on = true;
	r->seen[k].sent = false;
	r->seen[k].back = 0;
	r->seen[k].id = id;
	r->seen[k].num = num;
	r->seen[k].t = now;
}

/* the receipts due 250 ms after a text get the channel first (they are heard as busy); then a random moment, so two
 * relays seldom start together. The parts of a try still to come: a second each */
static uint32_t wait_text(Rly *r, const TxtPkt *p) { return 500u + rnd(r, 700u) + 1000u * (uint32_t)(p->parts - 1u - p->part); }

static void text(Rly *r, const TxtPkt *p, uint32_t now)
{
	uint8_t hop;
	unsigned k, i;

	int s = seen(r, p->id, p->num, now);

	if (s >= 0) {                                      /* a later try, or another relay's copy: ours waits it out */
		for (i = 0; i < RLY_Q; i++)
			if (r->q[i].on && r->q[i].id == p->id && r->q[i].num == p->num) {
				uint32_t t = now + wait_text(r, p);
				if (AFTER(t, r->q[i].due))
					r->q[i].due = t;
			}
		/* the sender tries again although its receipt was passed back: it missed that, so the receipt once more
		 * (twice at most; the text itself is never repeated again) */
		if (r->seen[s].back && r->seen[s].back < 3u && !r->rp_on && r->rp_id == p->id && r->rp_num == p->num
		    && (p->hop == 0 || p->hop == TXT_NO_MARK) && p->part + 1u == p->parts) {
			r->seen[s].back++;
			r->rp_on = true;
			r->rp_due = now + 150u + rnd(r, 350u);
		}
		return;
	}
	if (!r->col || r->c_id != p->id || r->c_num != p->num || r->c_parts != p->parts || now - r->c_t > TXT_JOIN_MS) {
		r->col = true;
		r->c_id = p->id;
		r->c_num = p->num;
		r->c_parts = p->parts;
		r->c_got = 0;
		r->c_hop = TXT_NO_MARK;
		r->c_t = now;
		for (i = 0; i < sizeof r->c_text; i++)
			r->c_text[i] = 0;
	}
	for (i = 0; i < TXT_PART_CHARS; i++)               /* (the rest of text[] is zeros: TXT_Parse) */
		r->c_text[p->part * TXT_PART_CHARS + i] = p->text[i];
	r->c_got |= (uint8_t)(1u << p->part);
	if (p->part + 1u == p->parts)
		r->c_hop = p->hop;                         /* the last packet has the mark */
	if (r->c_got != (uint8_t)((1u << p->parts) - 1u))
		return;
	r->col = false;
	hop = r->c_hop;
	for (k = 0; k < RLY_Q && r->q[k].on; k++)
		;
	remember(r, p->id, p->num, now);
	if (hop == TXT_NO_MARK || hop >= TXT_HOPS_MAX) {
		leave(r, hop == TXT_NO_MARK ? RLY_WHY_OLD : RLY_WHY_HOPS);
		return;
	}
	if (k == RLY_Q) {
		leave(r, RLY_WHY_BUSY);
		return;
	}
	r->q[k].on = true;
	r->q[k].id = p->id;
	r->q[k].num = p->num;
	r->q[k].hop = (uint8_t)(hop + 1u);
	r->q[k].due = now + wait_text(r, p);
	copy(r->q[k].text, r->c_text, TXT_MAX_CHARS);
}

/* a receipt goes back when it is for a text this radio repeated: the first one (the sender needs one) */
static void receipt(Rly *r, const uint8_t *wire, const TxtPkt *p, uint32_t now)
{
	int k = seen(r, p->to_id, p->to_num, now);
	uint8_t hop = p->hop == TXT_NO_MARK ? 0 : p->hop;

	if (k < 0 || !r->seen[k].sent || r->seen[k].back || r->rp_on || hop >= TXT_HOPS_MAX)
		return;
	r->seen[k].back = 1;
	r->rp_id = p->to_id;
	r->rp_num = p->to_num;
	for (unsigned i = 0; i < TXT_LEN; i++)             /* as the chip sends it, whichever way it came */
		r->rp[i] = (uint8_t)(wire[p->how & TXT_HOW_SWAP ? i ^ 1u : i] ^ (p->how & TXT_HOW_INV ? 0xFFu : 0u));
	TXT_Mark(r->rp, (uint8_t)(hop + 1u));
	r->rp_on = true;
	r->rp_due = now + 150u + rnd(r, 350u);
}

void RLY_Heard(Rly *r, const uint8_t *wire, uint8_t my_id, uint32_t now)
{
	TxtPkt p;
	uint8_t k = TXT_Parse(wire, &p);

	if (k == TXT_REPLY)
		receipt(r, wire, &p, now);
	else if (k == TXT_MSG && p.id != my_id)            /* (our own text back from another relay: no) */
		text(r, &p, now);
}

/* may this much go out now? */
static bool within(Rly *r, uint32_t ms, uint32_t now)
{
	uint32_t back = (now - r->air_t) / 10u;
	unsigned n = 0;

	if (back) {
		r->air = back >= RLY_AIR_MS - r->air ? RLY_AIR_MS : r->air + back;
		r->air_t += back * 10u;
	}
	for (unsigned i = 0; i < RLY_PER_MIN; i++) {
		if (r->at[i] && now - r->at[i] >= 60000u)
			r->at[i] = 0;
		n += r->at[i] != 0;
	}
	return n < RLY_PER_MIN && r->air >= ms;
}

bool RLY_Next(Rly *r, uint32_t quiet, uint32_t now, uint8_t pkt[2][TXT_LEN], uint8_t *n)
{
	r->out = 0xFFu;
	if (r->rp_on && AFTER(now, r->rp_due)) {
		bool ok = within(r, 1200u, now);
		if (quiet >= TXT_QUIET_MS && ok) {
			for (unsigned i = 0; i < TXT_LEN; i++)
				pkt[0][i] = r->rp[i];
			*n = 1;
			r->out = 2;
			return true;
		}
		if (AFTER(now, r->rp_due + 3000u)) {       /* the sender's next try is on its way: too late */
			r->rp_on = false;
			leave(r, ok ? RLY_WHY_BUSY : RLY_WHY_LIMIT);
		}
	}
	for (unsigned k = 0; k < RLY_Q; k++) {
		RlyText *q = &r->q[k];
		bool ok;
		if (!q->on || !AFTER(now, q->due))
			continue;
		ok = within(r, len(q->text) > TXT_PART_CHARS ? 2200u : 1200u, now);
		if (quiet >= 2u * TXT_QUIET_MS && ok && !r->rp_on) {
			*n = TXT_BuildMsg(pkt, q->id, q->num, q->text);
			if (*n) {
				TXT_Mark(pkt[*n - 1u], q->hop);
				r->out = (uint8_t)k;
				return true;
			}
			q->on = false;                      /* (an empty text: nothing to pass on) */
		} else if (AFTER(now, q->due + RLY_HOLD_MS)) {
			q->on = false;
			leave(r, ok ? RLY_WHY_BUSY : RLY_WHY_LIMIT);
		}
	}
	return false;
}

void RLY_Sent(Rly *r, bool went, uint32_t ms, uint32_t now)
{
	uint8_t o = r->out;
	unsigned k = 0;
	int s;

	r->out = 0xFFu;
	if (o > 2u)
		return;
	if (ms) {                                          /* (one cut short was on the air too) */
		for (unsigned i = 1; i < RLY_PER_MIN; i++)     /* a free place, or the oldest */
			if (r->at[k] && (!r->at[i] || now - r->at[i] > now - r->at[k]))
				k = i;
		r->at[k] = now ? now : 1u;
		r->air = r->air > ms ? r->air - ms : 0;
	}
	if (!went)
		leave(r, RLY_WHY_REFUSED);
	if (o == 2u) {
		r->rp_on = false;
		r->receipts += went;
		return;
	}
	s = seen(r, r->q[o].id, r->q[o].num, now);
	if (s >= 0 && went) {
		r->seen[s].sent = true;
		r->seen[s].t = now;                            /* its receipt has this long again */
	}
	r->q[o].on = false;
	r->texts += went;
}
