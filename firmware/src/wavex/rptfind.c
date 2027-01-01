/* WaveX Mini / wavexradio.com: REPEATER FINDER's plan and decisions, and the tone vote (rptfind.h). Our own code.
 * The band plan is the common US one: 2 m outputs 145.10-145.50 (-600 kHz), 146.61-146.995 (-600) and 147.00-147.395
 * (+600); 1.25 m 223.85-224.98 (-1.6 MHz); 70 cm 442-445 (+5 MHz) and 447-450 (-5 MHz); GMRS 462.550-462.725 (+5 MHz).
 * 2 m and 220 are swept every 5 / 20 kHz, 70 cm every 12.5 kHz, GMRS every 25 kHz. */
#include "wavex/rptfind.h"

#define AFTER(a, b) ((int32_t)((uint32_t)(a) - (uint32_t)(b)) >= 0)

static const RfSeg s_segs[] = {
	{ 14510000u, 14550000u, 500u, -60000, RFB_2M },
	{ 14661000u, 14699500u, 500u, -60000, RFB_2M },
	{ 14700000u, 14739500u, 500u, 60000, RFB_2M },
	{ 44200000u, 44500000u, 1250u, 500000, RFB_70CM },
	{ 44700000u, 45000000u, 1250u, -500000, RFB_70CM },
	{ 46255000u, 46272500u, 2500u, 500000, RFB_GMRS },
	{ 22385000u, 22498000u, 2000u, -160000, RFB_220 },
};
#define NSEGS (sizeof s_segs / sizeof s_segs[0])

const char *RF_BandName(uint8_t b)
{
	static const char *const N[RFB_COUNT] = { "2 m", "70 cm", "GMRS", "1.25 m", "All" };
	return b < RFB_COUNT ? N[b] : "";
}

/* the segments of a band, in a small table of pointers kept for each band */
uint8_t RF_Segments(uint8_t band, const RfSeg **out)
{
	uint8_t n = 0;

	for (unsigned i = 0; i < NSEGS; i++)
		if (band == RFB_ALL || s_segs[i].band == band)
			out[n++] = &s_segs[i];
	return n;
}

int32_t RF_PlanOffset(uint32_t f)
{
	for (unsigned i = 0; i < NSEGS; i++)
		if (f >= s_segs[i].lo && f <= s_segs[i].hi)
			return s_segs[i].offset;
	return 0;
}

/* ------------------------------------------------------------------------------------------- the tone vote */
void TV_Reset(ToneVote *v)
{
	for (unsigned i = 0; i < 4u; i++) {
		v->tone[i] = 0;
		v->count[i] = 0;
	}
	v->n = 0;
}

uint16_t TV_Add(ToneVote *v, uint16_t t)
{
	unsigned i;

	if (!t || t == 0xFFFFu)
		return 0;
	for (i = 0; i < v->n; i++)
		if (v->tone[i] == t)
			break;
	if (i == v->n) {
		if (v->n < 4u)
			v->n++;
		else {                                   /* full: the one read least makes room */
			unsigned lo = 0;
			for (unsigned k = 1; k < 4u; k++)
				if (v->count[k] < v->count[lo])
					lo = k;
			i = lo;
		}
		v->tone[i] = t;
		v->count[i] = 0;
	}
	if (v->count[i] < 255u)
		v->count[i]++;
	return v->count[i] >= 2u ? t : 0;
}

uint16_t TV_Best(const ToneVote *v)
{
	unsigned best = 4u;

	for (unsigned i = 0; i < v->n; i++)
		if (best == 4u || v->count[i] > v->count[best])
			best = i;
	return best < 4u ? v->tone[best] : 0;
}

/* ------------------------------------------------------------------------------------------- the sweep */
static const RfSeg *seg_of(const RfScan *r, uint8_t *count)
{
	const RfSeg *list[NSEGS];
	uint8_t n = RF_Segments(r->band, list);

	*count = n;
	return n ? list[r->seg < n ? r->seg : 0] : 0;
}

void RF_Clear(RfScan *r)
{
	r->n = 0;
}

void RF_Start(RfScan *r, uint8_t band)
{
	uint8_t n;
	const RfSeg *s;

	r->band = band < RFB_COUNT ? band : RFB_2M;
	r->state = RFS_SWEEP;
	r->seg = 0;
	r->sweeps = 0;
	r->last_f = 0;
	s = seg_of(r, &n);
	r->f = s ? s->lo : 0;
	TV_Reset(&r->vote);
}

bool RF_Looking(const RfScan *r) { return r->state == RFS_LOOK; }

uint32_t RF_Freq(const RfScan *r)
{
	switch (r->state) {
	case RFS_PROBE:
		return r->probe_f;
	case RFS_LOOK:
		return r->best_f;
	default:
		return r->f;
	}
}

/* the sweep moves on to f (the next segment, and around, when past this one's end) */
static void move_to(RfScan *r, uint32_t f)
{
	uint8_t n;
	const RfSeg *s = seg_of(r, &n);

	if (!s)
		return;
	if (f > s->hi) {
		if (++r->seg >= n) {
			r->seg = 0;
			r->sweeps++;
		}
		s = seg_of(r, &n);
		f = s->lo;
	}
	r->f = f;
	r->state = RFS_SWEEP;
}

static void record(RfScan *r, uint32_t f, uint16_t tone, int dbm, uint32_t now)
{
	uint8_t n;
	const RfSeg *s = seg_of(r, &n);
	unsigned i;

	for (i = 0; i < r->n; i++) {
		uint32_t d = r->finds[i].f > f ? r->finds[i].f - f : f - r->finds[i].f;
		if (d <= 750u)                           /* within 7.5 kHz: the same repeater */
			break;
	}
	if (i == r->n) {
		if (r->n < RF_MAX)
			r->n++;
		else {                                   /* full: the one heard longest ago makes room */
			unsigned old = 0;
			for (unsigned k = 1; k < RF_MAX; k++)
				if (AFTER(r->finds[old].last, r->finds[k].last))
					old = k;
			i = old;
		}
		r->finds[i].f = f;
		r->finds[i].hits = 0;
		r->finds[i].tone = 0;
		r->finds[i].dbm = -128;
	}
	r->finds[i].offset = s ? s->offset : 0;
	if (tone)
		r->finds[i].tone = tone;
	if (dbm > r->finds[i].dbm)
		r->finds[i].dbm = (int8_t)(dbm < -127 ? -127 : dbm > 0 ? 0 : dbm);
	if (r->finds[i].hits < 255u)
		r->finds[i].hits++;
	r->finds[i].last = now;
}

static uint8_t look_done(RfScan *r, uint16_t tone, uint32_t now)
{
	uint8_t n;
	const RfSeg *s = seg_of(r, &n);

	record(r, r->best_f, tone ? tone : TV_Best(&r->vote), r->best_dbm, now);
	r->last_f = r->best_f;
	r->last_dbm = r->best_dbm;
	move_to(r, r->best_f + 2u * (s ? s->step : 500u));    /* past this one's neighbours */
	return RFR_MOVE;
}

uint8_t RF_Step(RfScan *r, int dbm, uint32_t now)
{
	uint8_t n;
	const RfSeg *s = seg_of(r, &n);

	if (!s)
		return RFR_STAY;
	switch (r->state) {
	case RFS_SWEEP:
		if (dbm >= RF_HIT_DBM && r->last_f && r->f >= r->last_f && r->f - r->last_f <= 1250u
		    && dbm < r->last_dbm - 10) {
			move_to(r, r->f + s->step);           /* the skirt of the repeater just found (within 12.5 kHz) */
			return RFR_MOVE;
		}
		if (dbm >= RF_HIT_DBM) {
			/* a carrier: the next two steps too, the strongest is the repeater's frequency */
			r->best_f = r->f;
			r->best_dbm = dbm;
			r->probe_k = 1;
			r->probe_f = r->f + s->step;
			r->state = r->probe_f <= s->hi ? RFS_PROBE : RFS_LOOK;
			if (r->state == RFS_LOOK)
				goto look;
			return RFR_MOVE;
		}
		move_to(r, r->f + s->step);
		return RFR_MOVE;
	case RFS_PROBE:
		if (dbm > r->best_dbm) {
			r->best_dbm = dbm;
			r->best_f = r->probe_f;
		}
		if (++r->probe_k < 3u && r->probe_f + s->step <= s->hi) {
			r->probe_f += s->step;
			return RFR_MOVE;
		}
		r->state = RFS_LOOK;
look:
		r->look_t = now;
		r->low = false;
		TV_Reset(&r->vote);
		return RFR_MOVE;
	default:                                     /* looking */
		if (dbm > r->best_dbm)
			r->best_dbm = dbm;
		if (dbm < RF_HIT_DBM - 6) {
			if (!r->low) {
				r->low = true;
				r->low_t = now;
			} else if (AFTER(now, r->low_t + RF_GONE_MS))
				return look_done(r, 0, now);    /* gone */
		} else
			r->low = false;
		if (AFTER(now, r->look_t + RF_LOOK_MS))
			return look_done(r, 0, now);        /* no tone read: carrier only, or not yet */
		return RFR_STAY;
	}
}

uint8_t RF_Tone(RfScan *r, uint16_t tone, uint32_t now)
{
	uint16_t t;

	if (r->state != RFS_LOOK)
		return RFR_STAY;
	t = TV_Add(&r->vote, tone);
	return t ? look_done(r, t, now) : RFR_STAY;
}

const RfFind *RF_At(const RfScan *r, uint8_t i)
{
	/* newest heard first: the i-th by "last", without sorting the list itself */
	uint8_t order[RF_MAX];
	uint8_t n = r->n;

	for (uint8_t k = 0; k < n; k++)
		order[k] = k;
	for (uint8_t a = 1; a < n; a++)
		for (uint8_t b = a; b > 0 && AFTER(r->finds[order[b]].last, r->finds[order[b - 1]].last)
		     && r->finds[order[b]].last != r->finds[order[b - 1]].last; b--) {
			uint8_t t = order[b];
			order[b] = order[b - 1];
			order[b - 1] = t;
		}
	return i < n ? &r->finds[order[i]] : 0;
}
