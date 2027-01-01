/* WaveX Mini / wavexradio.com: TEXT packets and the link's rules (txt.h).
 *
 * Our own code, written from research/TEXT-PROTOCOL.md (sections 3, 4 and 6.2 for what WaveX Mini must do to work
 * with the WaveX UV-32, the WaveX DM-32 and the AR-5RM TEXT app), with the send timing and the results of the WaveX
 * DM-32 1.7 and UV-32 9.2b (txt.h). No hardware here. */
#include "wavex/txt.h"

#define AFTER(a, b) ((int32_t)((uint32_t)(a) - (uint32_t)(b)) >= 0)    /* time a is at or after time b */

static void zero(void *d, unsigned n)
{
	uint8_t *p = (uint8_t *)d;

	while (n--)
		*p++ = 0;
}

static char printable(uint8_t c) { return c >= 0x20u && c <= 0x7Eu ? (char)c : '?'; }

/* ------------------------------------------------------------------------------------------- packets */
/* The whitening sequence: an 8-bit register from 0xA5; each byte takes the register, then the register moves one bit
 * left and, when a 1 fell out, takes 0x1D (TEXT-PROTOCOL.md 3.3). */
void TXT_Whiten(uint8_t *p)
{
	uint8_t r = 0xA5u;

	for (unsigned i = 0; i < TXT_LEN; i++) {
		p[i] ^= r;
		r = (uint8_t)((uint8_t)(r << 1) ^ ((r & 0x80u) ? 0x1Du : 0u));
	}
}

uint8_t TXT_Sum(const uint8_t *p)
{
	unsigned s = 0x5Au;

	for (unsigned i = 0; i < 29u; i++)
		s += p[i];
	return (uint8_t)s;
}

static void seal(uint8_t *p)
{
	p[29] = TXT_Sum(p);
	p[30] = 0x55u;
	p[31] = 0x55u;
	TXT_Whiten(p);
}

uint8_t TXT_BuildMsg(uint8_t pkt[2][TXT_LEN], uint8_t id, uint8_t num, const char *text)
{
	unsigned n = 0, parts;

	while (n < TXT_MAX_CHARS && text[n])
		n++;
	if (!n)
		return 0;
	parts = n > TXT_PART_CHARS ? 2u : 1u;
	for (unsigned k = 0; k < parts; k++) {
		uint8_t *p = pkt[k];

		zero(p, TXT_LEN);
		p[0] = 0xB5u;
		p[1] = id;
		p[2] = num;
		p[3] = (uint8_t)(k << 4 | parts);
		for (unsigned i = 0; i < TXT_PART_CHARS && k * TXT_PART_CHARS + i < n; i++)
			p[4 + i] = (uint8_t)printable((uint8_t)text[k * TXT_PART_CHARS + i]);
		seal(p);
	}
	return (uint8_t)parts;
}

void TXT_BuildReply(uint8_t p[TXT_LEN], uint8_t id, uint8_t to_id, uint8_t to_num)
{
	zero(p, TXT_LEN);
	p[0] = 0xB5u;
	p[1] = id;
	p[4] = to_id;
	p[5] = to_num;
	seal(p);
}

/* the relay mark's place: a receipt has bytes 26-28 free; a text's last packet too when its text there is 21 characters
 * or shorter (byte 25 is then a zero, where every receiver stops reading). A longer one has only the two filler bytes:
 * a pair of its own there instead of 55 55, each pair 8 bits or more from the others, so two wrong bits don't matter
 * (nobody checks the filler but Open UV-5R Mini's TEXT, which drops such a packet) */
static const uint8_t FILL[3][2] = { { 0x99, 0x66 }, { 0xAA, 0xAA }, { 0x66, 0x99 } };

void TXT_Mark(uint8_t *p, uint8_t hop)
{
	if (hop > TXT_HOPS_MAX)
		return;
	TXT_Whiten(p);
	p[30] = p[31] = 0x55u;
	if (p[3] == 0 || p[25] == 0) {
		p[26] = 'W';
		p[27] = 'R';
		p[28] = hop;
		p[29] = TXT_Sum(p);
	} else {
		p[30] = FILL[hop][0];
		p[31] = FILL[hop][1];
	}
	TXT_Whiten(p);
}

static uint8_t bits(uint8_t v)
{
	uint8_t n = 0;

	for (; v; v &= (uint8_t)(v - 1u))
		n++;
	return n;
}

static uint8_t mark_of(const uint8_t *p)
{
	if (p[3] == 0 || p[25] == 0) {
		if (p[26] == 'W' && p[27] == 'R' && p[28] <= TXT_HOPS_MAX)
			return p[28];
		return TXT_NO_MARK;
	}
	for (uint8_t k = 0; k <= TXT_HOPS_MAX; k++)
		if (bits(p[30] ^ FILL[k][0]) + bits(p[31] ^ FILL[k][1]) <= 2)
			return k;
	return TXT_NO_MARK;
}

static void put_name(uint8_t *p, const char *s)
{
	for (unsigned i = 0; s && i < TXT_NAME && s[i]; i++)
		p[i] = (uint8_t)printable((uint8_t)s[i]);
}

static void get_name(char *d, const uint8_t *p)
{
	unsigned i;

	for (i = 0; i < TXT_NAME && p[i]; i++)
		d[i] = printable(p[i]);
	d[i] = 0;
}

/* a receipt with a report: 6-7 "WX", 8 version 1, 9 the level (dBm + 200; 0 not said), 10 the try, 11-20 who, 21 the
 * relays the text came through (26-28: the mark, when a relay repeats the receipt) */
void TXT_BuildReport(uint8_t p[TXT_LEN], uint8_t id, uint8_t to_id, uint8_t to_num, const TxtRpt *r)
{
	int v = r->dbm + 200;

	zero(p, TXT_LEN);
	p[0] = 0xB5u;
	p[1] = id;
	p[4] = to_id;
	p[5] = to_num;
	p[6] = 'W';
	p[7] = 'X';
	p[8] = 1;
	p[9] = r->dbm >= 0 ? 0 : (uint8_t)(v < 1 ? 1 : v);
	p[10] = r->seen;
	put_name(p + 11, r->call);
	p[21] = r->hops;
	seal(p);
}

/* the name tag: "part 0 of 15" (byte 3), which every receiver so far drops as no packet of a text; 4-13 the name, 14-23
 * the call sign, 24 version 1 */
#define TAG_KIND 0x0Fu
void TXT_BuildTag(uint8_t p[TXT_LEN], uint8_t id, const char *name, const char *call)
{
	zero(p, TXT_LEN);
	p[0] = 0xB5u;
	p[1] = id;
	p[3] = TAG_KIND;
	put_name(p + 4, name);
	put_name(p + 14, call);
	p[24] = 1;
	seal(p);
}

void TXT_Words(const uint8_t *p, uint16_t w[16])
{
	for (unsigned k = 0; k < 16u; k++)
		w[k] = (uint16_t)((unsigned)p[2 * k + 1] << 8 | p[2 * k]);
}

void TXT_Unwords(const uint16_t w[16], uint8_t *p)
{
	for (unsigned k = 0; k < 16u; k++) {
		p[2 * k] = (uint8_t)w[k];
		p[2 * k + 1] = (uint8_t)(w[k] >> 8);
	}
}

/* A packet is looked at four ways, the first that checks counts: as the chip sends it; every bit inverted (the UV-32
 * 9.2b: a packet that came the other way up, from another make's FSK); the byte pairs swapped (a software modem that
 * sends the bytes in the order they are numbered: the DM-32 before it has heard a WaveX radio); both. The magic and the
 * checksum together pass a wrong way once in 65536 packets. */
uint8_t TXT_Parse(const uint8_t *wire, TxtPkt *o)
{
	uint8_t p[TXT_LEN];
	unsigned i, how;

	zero(o, sizeof *o);
	for (how = 0; how < 4u; how++) {
		for (i = 0; i < TXT_LEN; i++)
			p[i] = (uint8_t)(wire[how & TXT_HOW_SWAP ? i ^ 1u : i] ^ (how & TXT_HOW_INV ? 0xFFu : 0u));
		TXT_Whiten(p);
		if (p[0] == 0xB5u && p[29] == TXT_Sum(p))      /* bytes 30-31 are only filler: not checked */
			break;
	}
	if (how == 4u)
		return TXT_BAD;
	o->how = (uint8_t)how;
	o->id = p[1];
	o->num = p[2];
	o->hop = mark_of(p);
	if (p[3] == TAG_KIND && p[24] == 1u) {
		o->hop = TXT_NO_MARK;
		get_name(o->text, p + 4);
		get_name(o->rpt.call, p + 14);
		o->kind = TXT_TAG;
		return TXT_TAG;
	}
	if (p[3] == 0) {
		o->kind = TXT_REPLY;
		o->to_id = p[4];
		o->to_num = p[5];
		if (p[6] == 'W' && p[7] == 'X' && p[8]) {      /* (a later version keeps these places) */
			o->said = true;
			o->rpt.dbm = p[9] ? (int16_t)(p[9] - 200) : 0;
			o->rpt.seen = p[10];
			o->rpt.hops = p[21];
			get_name(o->rpt.call, p + 11);
		}
		return TXT_REPLY;
	}
	o->parts = p[3] & 0x0Fu;
	o->part = p[3] >> 4;
	if (o->parts < 1u || o->parts > 2u || o->part >= o->parts)
		return TXT_BAD;
	for (i = 0; i < TXT_PART_CHARS && p[4 + i]; i++)    /* the text ends at its first zero */
		o->text[i] = printable(p[4 + i]);
	o->text[i] = 0;
	o->kind = TXT_MSG;
	return TXT_MSG;
}

/* ------------------------------------------------------------------------------------------- the link */
/* While waiting for the receipt of try n, the receiver listens n-th entry Hz away from the learned offset; any good
 * packet makes the offset in use the learned one (TEXT-PROTOCOL.md 9.3). */
static const int16_t s_search[TXT_TRIES] = { 0, -400, 400, -800, 800, -200, 200, -600 };

static uint32_t rnd(TxtLink *l)
{
	uint32_t x = l->rnd ? l->rnd : 0x2545F491u;

	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	l->rnd = x;
	return x;
}

static int16_t limit(int v) { return (int16_t)(v > 1200 ? 1200 : v < -1200 ? -1200 : v); }

void TXT_Init(TxtLink *l, uint8_t my_id, uint32_t seed, int16_t learned)
{
	zero(l, sizeof *l);
	l->rnd = seed | 1u;
	l->my_id = my_id;
	if (!(my_id & 1u))
		TXT_NewId(l);
	l->out_num = (uint8_t)rnd(l);               /* a random start, +1 for each new message */
	l->learned = limit(learned);
	l->offset = l->learned;
}

uint8_t TXT_NewId(TxtLink *l)
{
	uint8_t id;

	do
		id = (uint8_t)(rnd(l) | 1u);
	while (id == l->my_id);
	l->my_id = id;
	l->clash = false;
	return id;
}

bool TXT_OutOpen(const TxtLink *l) { return l->out_st == TXS_SENDING || l->out_st == TXS_WAITING; }

bool TXT_Send(TxtLink *l, const char *text, uint32_t now, uint8_t tries)
{
	uint8_t num = (uint8_t)(l->out_num + 1u);

	if (TXT_OutOpen(l))
		return false;
	if (l->clash)                               /* another radio uses our ID: a new one before we send */
		TXT_NewId(l);
	l->out_parts = TXT_BuildMsg(l->out_pkt, l->my_id, num, text);
	if (!l->out_parts)
		return false;
	if (l->mark)
		TXT_Mark(l->out_pkt[l->out_parts - 1u], 0);
	l->out_via = 0;
	l->out_said = false;
	l->out_num = num;
	l->sent_num[l->sent_n & 3u] = num;
	l->sent_n = (uint8_t)(l->sent_n < 4u ? l->sent_n + 1u : 4u + ((l->sent_n + 1u) & 3u));
	l->out_try = 0;
	l->out_max = (uint8_t)(tries < 1u ? 1u : tries > TXT_TRIES ? TXT_TRIES : tries);
	l->out_t0 = now;
	l->out_sync0 = l->syncs;
	l->held = false;
	l->out_st = TXS_SENDING;                     /* try 1 goes at once (TXT_Next) */
	return true;
}

uint8_t TXT_Tries(const TxtLink *l, uint32_t now)
{
	return l->rcpt && l->rcpt_f == l->f && now - l->rcpt_t < TXT_RCPT_MS ? TXT_TRIES : TXT_TRIES_NEW;
}

static void finish(TxtLink *l, uint8_t st)
{
	l->out_st = st;
	l->held = false;
	l->offset = l->learned;
}

/* no receipt for any try: was anything heard at all since the text was sent (UV-32 9.2b)? */
static uint8_t no_receipt(const TxtLink *l) { return l->syncs != l->out_sync0 ? TXS_NOTCONF : TXS_NOREPLY; }

void TXT_Stop(TxtLink *l)
{
	if (TXT_OutOpen(l))
		finish(l, TXS_STOPPED);
}

static void out_check(TxtLink *l, uint32_t now)
{
	if (!TXT_OutOpen(l))
		return;
	if (AFTER(now, l->out_t0 + TXT_CAP_MS)) {    /* a minute after the press, whatever the channel does: over */
		finish(l, l->held ? TXS_BUSY : no_receipt(l));
		return;
	}
	/* the last try's receipt has had its time; a packet still coming in gets up to TXT_HOLD_MS more */
	if (l->out_st == TXS_WAITING && l->out_try >= l->out_max && AFTER(now, l->out_due)
	    && (!l->busy || AFTER(now, l->out_due + TXT_HOLD_MS)))
		finish(l, no_receipt(l));
}

void TXT_Reset(TxtLink *l, uint32_t now) { l->quiet_t = now; }

void TXT_Channel(TxtLink *l, bool busy, bool sq_open, uint32_t now)
{
	l->sq = sq_open;
	l->busy = busy || sq_open;
	if (l->busy && AFTER(now, l->quiet_t))
		l->quiet_t = now;
	else if (AFTER(now, l->quiet_t + 60000u))
		l->quiet_t = now - 60000u;               /* kept within a minute, so it never reads wrong across the clock's wrap */
	if (l->col && AFTER(now, l->col_t + TXT_JOIN_MS))
		l->col = false;                          /* parts not joined within 40 s are dropped */
	out_check(l, now);
}

void TXT_Sync(TxtLink *l) { l->syncs++; }

bool TXT_Quiet(const TxtLink *l, uint32_t now, uint32_t ms) { return !l->sq && AFTER(now, l->quiet_t + ms); }
static bool quiet(const TxtLink *l, uint32_t now) { return TXT_Quiet(l, now, TXT_QUIET_MS); }

static bool in_list(const uint8_t *ids, const uint8_t *nums, uint8_t n, uint8_t id, uint8_t num, bool any_id)
{
	unsigned k = n < 4u ? n : 4u;

	for (unsigned i = 0; i < k; i++)
		if (nums[i] == num && (any_id || ids[i] == id))
			return true;
	return false;
}

static void reply_due(TxtLink *l, uint8_t id, uint8_t num, uint8_t part, uint8_t parts, uint8_t hop, int16_t dbm, uint32_t now)
{
	if (!l->replies)
		return;
	/* the report: the level is the sender's only when the text came directly; the tries are counted while they last */
	l->rep_seen = l->rep_id == id && l->rep_num == num && l->rep_seen ? (uint8_t)(l->rep_seen + (l->rep_seen < 8u)) : 1u;
	l->rep_hops = hop == TXT_NO_MARK ? 0 : hop;
	l->rep_dbm = l->rep_hops ? 0 : dbm;
	l->rep = true;
	l->rep_id = id;
	l->rep_num = num;
	/* 250 ms, and a second for every part still to come of that try: the sender is still sending them */
	l->rep_t = now + 250u + 1000u * (uint32_t)(parts - 1u - part);
}

uint8_t TXT_Heard(TxtLink *l, const uint8_t *wire, int16_t dbm, uint32_t now, TxtMsg *done)
{
	TxtPkt p;
	unsigned n;

	l->heard++;
	if (TXT_Parse(wire, &p) == TXT_BAD) {
		l->bad++;
		return TXH_BAD;
	}
	l->good++;
	if (p.how)
		l->odd++;
	l->learned = l->offset;                      /* it was heard: this offset works */
	if (p.kind == TXT_TAG)
		return TXH_TAG;
	if (p.kind == TXT_REPLY) {
		l->rcpt = true;                          /* receipts are used here: the next text gets all its tries */
		l->rcpt_f = l->f;
		l->rcpt_t = now;
		/* the receipt of our latest message: Delivered, also when it comes after the result (late, or a one-try send) */
		if (l->out_st != TXS_NONE && l->out_st != TXS_DELIVERED && p.to_id == l->my_id && p.to_num == l->out_num) {
			l->out_said = p.said;
			l->out_rpt = p.rpt;
			l->out_by = p.id;
			finish(l, TXS_DELIVERED);
			return TXH_DELIVERED;
		}
		return TXH_OTHER;                        /* for another radio or another message */
	}
	if (p.id == l->my_id) {
		if (in_list(0, l->sent_num, l->sent_n, 0, p.num, true)) {
			/* our own packet heard again, from a relay: the text gets there later, and its receipt comes back the
			 * same way: the next try (or the result) waits for that */
			if (p.hop != TXT_NO_MARK && p.hop && p.num == l->out_num) {
				uint32_t t = now + TXT_VIA_MS + rnd(l) % TXT_RETRY_RND;
				if (p.hop > l->out_via)
					l->out_via = p.hop;
				if (l->out_st == TXS_WAITING && AFTER(t, l->out_due))
					l->out_due = t;
			}
			return TXH_OTHER;
		}
		l->clash = true;                         /* another radio has our ID */
	}
	if (in_list(l->done_id, l->done_num, l->done_n, p.id, p.num, false)) {
		if (p.part == p.parts - 1u)              /* our reply was missed: once more at the end of the try */
			reply_due(l, p.id, p.num, p.part, p.parts, p.hop, dbm, now);
		return TXH_REPEAT;
	}
	if (!l->col || l->col_id != p.id || l->col_num != p.num || l->col_parts != p.parts) {
		l->col = true;                           /* a new message: whatever was being joined is dropped */
		l->col_id = p.id;
		l->col_num = p.num;
		l->col_parts = p.parts;
		l->col_got = 0;
		l->col_how = 0;
		l->col_hop = 0;
		l->col_t = now;
		zero(l->col_text, sizeof l->col_text);
	}
	for (unsigned i = 0; i < TXT_PART_CHARS; i++)
		l->col_text[p.part * TXT_PART_CHARS + i] = p.text[i];
	l->col_got |= (uint8_t)(1u << p.part);
	l->col_how |= p.how;
	if (p.hop != TXT_NO_MARK && p.hop > l->col_hop)
		l->col_hop = p.hop;
	if (l->col_got != (uint8_t)((1u << p.parts) - 1u))
		return TXH_PART;
	l->col = false;
	done->id = p.id;
	done->num = p.num;
	done->how = l->col_how;
	done->dbm = dbm;
	done->hops = l->col_hop;
	for (n = 0; n < TXT_MAX_CHARS && l->col_text[n]; n++)
		done->text[n] = l->col_text[n];
	done->text[n] = 0;
	l->done_id[l->done_n & 3u] = p.id;
	l->done_num[l->done_n & 3u] = p.num;
	l->done_n = (uint8_t)(l->done_n < 4u ? l->done_n + 1u : 4u + ((l->done_n + 1u) & 3u));
	l->rep_seen = 0;
	reply_due(l, p.id, p.num, p.part, p.parts, l->col_hop, dbm, now);
	return TXH_MSG;
}

static uint8_t give(TxtLink *l, uint8_t pkt[2][TXT_LEN], uint8_t *n)
{
	for (unsigned k = 0; k < l->out_parts; k++)
		for (unsigned i = 0; i < TXT_LEN; i++)
			pkt[k][i] = l->out_pkt[k][i];
	*n = l->out_parts;
	l->held = false;
	return TXO_MSG;
}

uint8_t TXT_Next(TxtLink *l, uint32_t now, uint8_t pkt[2][TXT_LEN], uint8_t *n)
{
	*n = 0;
	out_check(l, now);
	if (l->rep && !l->replies)
		l->rep = false;
	if (l->rep && AFTER(now, l->rep_t)) {
		/* due: after 150 ms of quiet; or, 500 ms late, if only noise keeps it from looking quiet (the squelch is
		 * shut; not with busy lock); with the squelch open it waits, up to 3 s late, then the sender's next try gets
		 * a reply instead */
		if (quiet(l, now) || (!l->bcl && !l->sq && AFTER(now, l->rep_t + 500u))) {
			TxtRpt r = { l->rep_dbm, l->rep_seen, l->rep_hops, "" };
			put_name((uint8_t *)r.call, l->call);
			TXT_BuildReport(pkt[0], l->my_id, l->rep_id, l->rep_num, &r);
			*n = 1;
			return TXO_REPLY;
		}
		if (AFTER(now, l->rep_t + 3000u))
			l->rep = false;
	}
	if (l->out_st == TXS_SENDING) {              /* try 1 at once; with busy lock, not on a busy channel */
		if (!l->bcl || !l->busy)
			return give(l, pkt, n);
		l->held = true;
	} else if (l->out_st == TXS_WAITING && l->out_try < l->out_max && AFTER(now, l->out_due)) {
		if (quiet(l, now) || (!l->bcl && AFTER(now, l->out_due + TXT_LATE_MS)))
			return give(l, pkt, n);
		l->held = l->bcl;                        /* busy lock holds it (without it, it goes 2 s late anyway) */
	}
	return TXO_NONE;
}

void TXT_Sent(TxtLink *l, uint8_t what, uint32_t now)
{
	l->tx++;
	if (AFTER(now, l->quiet_t))
		l->quiet_t = now;                        /* our own sending counts as busy */
	if (what == TXO_REPLY) {
		l->rep = false;
		l->replied++;
		return;
	}
	if (what != TXO_MSG || !TXT_OutOpen(l))
		return;
	l->out_try++;
	if (l->out_max <= 1u) {                      /* a one-try send (GMRS): Sent; its receipt can still come */
		finish(l, TXS_SENT);
		return;
	}
	l->out_st = TXS_WAITING;
	l->out_due = now + (l->out_try >= l->out_max ? TXT_LAST_MS : TXT_RETRY_MS + rnd(l) % TXT_RETRY_RND);
	l->offset = limit(l->learned + s_search[l->out_try - 1u]);
}

void TXT_Refused(TxtLink *l, uint8_t what)
{
	if (what == TXO_REPLY)
		l->rep = false;
	else if (what == TXO_MSG && TXT_OutOpen(l))
		finish(l, TXS_REFUSED);
}

uint8_t TXT_OutState(const TxtLink *l) { return l->out_st; }
uint8_t TXT_OutTry(const TxtLink *l) { return l->out_try; }
uint8_t TXT_OutMax(const TxtLink *l) { return l->out_max; }
int16_t TXT_RxOffset(const TxtLink *l) { return l->offset; }

uint32_t TXT_Due(const TxtLink *l, uint32_t now)
{
	uint32_t best = 0xFFFFFFFFu;

	if (l->out_st == TXS_SENDING)
		return 0;
	if (l->rep)
		best = AFTER(now, l->rep_t) ? 0 : l->rep_t - now;
	if (l->out_st == TXS_WAITING && l->out_try < l->out_max) {
		uint32_t d = AFTER(now, l->out_due) ? 0 : l->out_due - now;
		if (d < best)
			best = d;
	}
	return best;
}
