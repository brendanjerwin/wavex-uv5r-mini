/* WaveX Mini / wavexradio.com: weather warnings without hardware (wxsame.h). Our own code. */
#include "wavex/wxsame.h"

#ifdef __PI32V2__
#define FL2 __attribute__((section(".flash2.wxs")))
#else
#define FL2
#endif

/* the National Weather Service's and the EAS's event codes (47 CFR 11.31(e), NWSI 10-1712) */
/* one after the other, each ended by a 0: the code, then its name */
static const char EV[] FL2 =
	"TORTornado Warning\0TOATornado Watch\0SVRSevere Thunderstorm Warning\0SVASevere Thunderstorm Watch\0"
	"SVSSevere Weather Update\0TOE911 Phone Outage\0FFWFlash Flood Warning\0FFAFlash Flood Watch\0"
	"FFSFlash Flood Update\0FLWFlood Warning\0FLAFlood Watch\0FLSFlood Statement\0SMWMarine Storm Warning\0"
	"SPSSpecial Weather Update\0SQWSnow Squall Warning\0EWWExtreme Wind Warning\0HWWHigh Wind Warning\0"
	"HWAHigh Wind Watch\0WSWWinter Storm Warning\0WSAWinter Storm Watch\0BZWBlizzard Warning\0HUWHurricane Warning\0"
	"HUAHurricane Watch\0HLSHurricane Update\0TRWTropical Storm Warning\0TRATropical Storm Watch\0"
	"SSWStorm Surge Warning\0SSAStorm Surge Watch\0TSWTsunami Warning\0TSATsunami Watch\0CFWCoastal Flood Warning\0"
	"CFACoastal Flood Watch\0DSWDust Storm Warning\0FRWFire Warning\0WFWWildfire Warning\0WFAWildfire Watch\0"
	"FZWFreeze Warning\0FSWFlash Freeze Warning\0AVWAvalanche Warning\0AVAAvalanche Watch\0EQWEarthquake Warning\0"
	"VOWVolcano Warning\0LSWLandslide Warning\0DBWDam Break Warning\0DBADam Watch\0IFWIndustrial Fire Warning\0"
	"IBWIceberg Warning\0CDWCivil Danger Warning\0CEMCivil Emergency\0EVIEvacuate Now\0EVAEvacuation Watch\0"
	"SPWShelter In Place\0LAELocal Area Emergency\0LEWLaw Enforcement Warning\0HMWHazardous Materials\0"
	"CHWChemical Hazard Warning\0BHWBiological Hazard\0BWWBoil Water Warning\0CWWContaminated Water\0"
	"FCWFood Contamination\0DEWContagious Disease\0NUWNuclear Plant Warning\0RHWRadiation Warning\0POSPower Outage\0"
	"CAEChild Abduction (AMBER)\0BLUBlue Alert\0MEPMissing Person Alert\0EANNational Emergency\0"
	"EATNational Emergency Ends\0NICNational Information\0ADRAdministrative Message\0NMNNetwork Message\0"
	"RWTWeekly Test\0RMTMonthly Test\0NPTNational Test\0NATNational Test\0NSTNational Silent Test\0"
	"DMOPractice / Demo\0TXBTransmitter Backup\0TXFTransmitter Off\0TXOTransmitter On\0TXPTransmitter Primary\0";

/* the states by FIPS number, and the sea areas SAME numbers the same way: the number, two letters, the name */
static const char ST[] FL2 =
	"01ALAlabama\00002AKAlaska\00004AZArizona\00005ARArkansas\00006CACalifornia\00008COColorado\000"
	"09CTConnecticut\00010DEDelaware\00011DCWashington DC\00012FLFlorida\00013GAGeorgia\00015HIHawaii\000"
	"16IDIdaho\00017ILIllinois\00018INIndiana\00019IAIowa\00020KSKansas\00021KYKentucky\00022LALouisiana\000"
	"23MEMaine\00024MDMaryland\00025MAMassachusetts\00026MIMichigan\00027MNMinnesota\00028MSMississippi\000"
	"29MOMissouri\00030MTMontana\00031NENebraska\00032NVNevada\00033NHNew Hampshire\00034NJNew Jersey\000"
	"35NMNew Mexico\00036NYNew York\00037NCNorth Carolina\00038NDNorth Dakota\00039OHOhio\00040OKOklahoma\000"
	"41OROregon\00042PAPennsylvania\00044RIRhode Island\00045SCSouth Carolina\00046SDSouth Dakota\000"
	"47TNTennessee\00048TXTexas\00049UTUtah\00050VTVermont\00051VAVirginia\00053WAWashington\00054WVWest Virginia\000"
	"55WIWisconsin\00056WYWyoming\00057PZPacific coast\00058PKAlaska waters\00059PHHawaii waters\000"
	"60ASAmerican Samoa\00061PSSamoa waters\00064FMMicronesia\00065PMGuam waters\00066GUGuam\000"
	"68MHMarshall Islands\00069MPN Mariana Isl.\00070PWPalau\00072PRPuerto Rico\00073ANAtlantic N\000"
	"75AMAtlantic S\00077GMGulf waters\00078VIVirgin Islands\00091LSLake Superior\00092LMLake Michigan\000"
	"93LHLake Huron\00094LCLake St. Clair\00096LELake Erie\00097LOLake Ontario\00098SLSt. Lawrence\000";

/* the entry that starts with the n characters of key; *at: which one it is; 0: none */
static const char *entry(const char *t, const char *key, int n, uint8_t *at)
{
	for (uint8_t i = 0; *t; i++) {
		int k = 0;
		while (k < n && t[k] == key[k])
			k++;
		if (k == n) {
			if (at)
				*at = i;
			return t;
		}
		while (*t++)
			;
	}
	return 0;
}

static void put(char *b, int max, const char *s)
{
	int n = 0;
	while (b[n])
		n++;
	while (*s && n < max - 1)
		b[n++] = *s++;
	b[n] = 0;
}

static const char *state(uint8_t f)
{
	const char key[2] = { (char)('0' + f / 10u), (char)('0' + f % 10u) };
	const char *e = entry(ST, key, 2, 0);
	return e ? e + 4 : 0;
}

uint8_t WXS_Kind(const WxAlert *a)
{
	static const char TEST[] = "RWT\0RMT\0NPT\0NAT\0NST\0DMO\0NMN\0ADR\0TXB\0TXF\0TXO\0TXP\0";
	static const char WARN[] = "SPW\0EVI\0EAN\0CEM\0LAE\0";
	const char *c = a->code;

	if (!a->copies)
		return WXS_K_WARNING;                /* the tone alone: it goes out before warnings and watches */
	if (entry(TEST, c, 3, 0))
		return WXS_K_TEST;
	if (entry(WARN, c, 3, 0))
		return WXS_K_WARNING;
	/* the third letter says it, also for a code not known yet (NWSI 10-1712): W warning, E emergency, A watch, T test */
	return c[2] == 'W' || c[2] == 'R' || c[2] == 'E' ? WXS_K_WARNING : c[2] == 'A' ? WXS_K_WATCH : c[2] == 'T' ? WXS_K_TEST
	     : WXS_K_STATEMENT;
}

void WXS_Name(const WxAlert *a, char *b, int max)
{
	b[0] = 0;
	if (!a->copies) {
		put(b, max, "Weather alert tone");
		return;
	}
	if (a->ev != WXS_OTHER) {
		put(b, max, entry(EV, a->code, 3, 0) + 3);
		return;
	}
	put(b, max, a->code);
	put(b, max, a->code[2] == 'W' ? " Warning" : a->code[2] == 'A' ? " Watch" : a->code[2] == 'E' ? " Emergency"
	            : a->code[2] == 'T' ? " Test" : " Statement");
}

void WXS_Place(uint32_t p, char *b, int max)
{
	uint8_t st = (uint8_t)(p / 1000u % 100u);
	unsigned co = p % 1000u;
	const char *s = state(st);
	char n[5] = { ' ', (char)('0' + co / 100u), (char)('0' + co / 10u % 10u), (char)('0' + co % 10u), 0 };

	b[0] = 0;
	if (!st) {
		put(b, max, "All of the US");
		return;
	}
	if (!co)
		put(b, max, "All of ");
	if (s)
		put(b, max, s);
	else {
		char u[10] = { 'S', 't', 'a', 't', 'e', ' ', (char)('0' + st / 10u), (char)('0' + st % 10u), 0 };
		put(b, max, u);
	}
	if (co)
		put(b, max, n);
}

static bool up(char c) { return c >= 'A' && c <= 'Z'; }

static int num(const char *t, int n)         /* n digits, or -1 */
{
	int v = 0;
	while (n--) {
		if (*t < '0' || *t > '9')
			return -1;
		v = v * 10 + *t++ - '0';
	}
	return v;
}

bool WXS_Parse(const char *t, WxAlert *a)
{
	int v, i;

	for (i = 0; i < 5; i++)
		if (t[i] != "ZCZC-"[i])
			return false;
	t += 5;
	if (!up(t[0]) || !up(t[1]) || !up(t[2]) || t[3] != '-' || !up(t[4]) || !up(t[5]) || !(up(t[6]) || (t[6] >= '0' && t[6] <= '9')) || t[7] != '-')
		return false;
	for (i = 0; i < 3; i++) {
		a->org[i] = t[i];
		a->code[i] = t[4 + i];
	}
	a->org[3] = a->code[3] = 0;
	a->ev = WXS_OTHER;
	(void)entry(EV, a->code, 3, &a->ev);
	t += 8;
	a->n = 0;
	for (;; t += 7) {
		v = num(t, 6);
		if (v < 0)
			return false;
		if (a->n < WXS_PLACES)
			a->place[a->n] = (uint32_t)v;
		if (++a->n > 31u)
			return false;
		if (t[6] == '+')
			break;
		if (t[6] != '-')
			return false;
	}
	t += 7;
	v = num(t, 4);
	if (v < 0 || v % 100 > 59 || t[4] != '-')
		return false;
	a->minutes = (uint16_t)(v / 100 * 60 + v % 100);
	t += 5;
	v = num(t, 7);
	if (v < 0 || v / 10000 < 1 || v / 10000 > 366 || v / 100 % 100 > 23 || v % 100 > 59 || t[7] != '-')
		return false;
	a->day = (uint16_t)(v / 10000);
	a->hh = (uint8_t)(v / 100 % 100);
	a->mm = (uint8_t)(v % 100);
	t += 8;
	for (i = 0; i < 8 && t[i] >= 32 && t[i] < 127 && t[i] != '-'; i++)
		a->from[i] = t[i];
	a->from[i] = 0;
	return i > 0 && t[i] == '-';
}

/* ------------------------------------------------------------------------------------------- the bits */
/* "ZCZC" and "NNNN" as 32 bits in the order they are on the air, each byte lowest bit first */
#define Z_AIR 0x5AC25AC2u
#define N_AIR 0x72727272u
static uint32_t rev8(uint32_t v)             /* the bits of each of the four bytes turned round */
{
	v = (v >> 4 & 0x0F0F0F0Fu) | (v & 0x0F0F0F0Fu) << 4;
	v = (v >> 2 & 0x33333333u) | (v & 0x33333333u) << 2;
	return (v >> 1 & 0x55555555u) | (v & 0x55555555u) << 1;
}

static unsigned ones(uint32_t v)
{
	unsigned n = 0;
	for (; v; v &= v - 1u)
		n++;
	return n;
}

static bool sense(uint8_t c)                 /* a character a header has */
{
	return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '+' || c == '/' || c == ' ';
}

void WXS_Reset(WxSame *s)
{
	uint16_t h = s->headers, l = s->slips, e = s->ends;
	for (unsigned i = 0; i < sizeof *s; i++)
		((uint8_t *)s)[i] = 0;
	s->headers = h;
	s->slips = l;
	s->ends = e;
}

static void tail_put(WxSame *s, char c)
{
	unsigned n = 0;
	while (n < sizeof s->tail - 1u && s->tail[n])
		n++;
	if (n == sizeof s->tail - 1u) {
		for (unsigned i = 1; i < n; i++)
			s->tail[i - 1u] = s->tail[i];
		n--;
	}
	s->tail[n] = c;
	s->tail[n + 1u] = 0;
}

static void count(WxSame *s, char c)
{
	if (c == '+' && !s->plus) {
		s->plus = 1;
		s->dashes = 0;
	} else if (c == '-' && s->plus)
		s->dashes++;
}

static void take(WxSame *s, uint8_t c)       /* the next character of this copy */
{
	uint8_t *a = (uint8_t *)s->t[0], *b = (uint8_t *)s->t[1];
	unsigned n = s->n;

	tail_put(s, sense(c) ? (char)c : '?');
	if (n >= WXS_MAX)
		return;
	if (s->copy < 2u) {
		s->t[s->copy][n] = (char)c;
		s->t[s->copy][n + 1u] = 0;
		s->len[s->copy] = (uint8_t)(n + 1u);
	} else if (n < s->len[0] && n < s->len[1])       /* the third: each bit as two of the three have it */
		a[n] = (uint8_t)((a[n] & b[n]) | (a[n] & c) | (b[n] & c));
	else if (n == s->len[0]) {               /* the first one was cut short */
		a[n] = n < s->len[1] ? b[n] : c;
		a[n + 1u] = 0;
		s->len[0] = (uint8_t)(n + 1u);
	}
	s->n++;
	count(s, (char)c);
}

/* a bit was lost or one came too many: the last two characters again, as they really are */
static void again(WxSame *s, uint8_t c1, uint8_t c2, unsigned back)
{
	s->slips++;
	s->odd = 0;
	s->n = (uint16_t)(s->n > back ? s->n - back : 0u);
	s->plus = s->dashes = 0;
	for (unsigned i = 0; i < s->n; i++)
		count(s, s->t[s->copy < 2u ? s->copy : 0][i]);
	take(s, c1);
	take(s, c2);
}

static bool same(const char *a, const char *b)   /* (both end in 0; one inside is no header anyway) */
{
	while (*a && *a == *b)
		a++, b++;
	return *a == *b;
}

/* a copy has ended: is that enough? */
static bool decide(WxSame *s, bool last, WxAlert *a)
{
	WxAlert x, y;
	bool p0, p1;

	if (s->copy >= 3u)
		last = true;
	p0 = s->copy >= 1u && WXS_Parse(s->t[0], &x);
	p1 = s->copy >= 2u && WXS_Parse(s->t[1], &y);
	if (s->copy >= 3u && p0) {
		*a = x;                              /* the vote */
		a->copies = 3;
	} else if (p0 && p1 && same(s->t[0], s->t[1])) {
		*a = x;
		a->copies = 2;
	} else if (last && (p0 || p1)) {
		*a = p0 ? x : y;
		a->copies = 1;
	} else
		return false;
	return a->copies == 2u || a->ev != WXS_OTHER;    /* an event nobody knows only when two copies say the same */
}

static void copy_end(WxSame *s, uint32_t now)
{
	s->on = 0;
	s->last = now | 1u;
	if (s->n >= 12u)                         /* (less is no copy) */
		s->copy++;
	s->n = 0;
}

static void done(WxSame *s)
{
	s->copy = 0;
	s->last = 0;
	s->len[0] = s->len[1] = 0;
	s->t[0][0] = s->t[1][0] = 0;
}

static uint8_t byte_of(const WxSame *s, uint32_t v)
{
	return (uint8_t)rev8((v ^ (s->inv ? 0xFFu : 0u)) & 0xFFu);
}

static bool bit(WxSame *s, unsigned which, unsigned b, uint32_t now, WxAlert *a)
{
	uint32_t v = s->sr[which] = s->sr[which] << 1 | b;

	if (s->on) {
		if (which != s->way || ++s->bits < 8u)
			return false;
		s->bits = 0;
		{
			uint8_t c = byte_of(s, v);
			if (sense(c)) {
				s->odd = (uint8_t)(s->odd ? s->odd - 1u : 0);
				take(s, c);
			} else if ((s->odd = (uint8_t)(s->odd + 2u)) >= 3u) {
				/* the characters stopped making sense: do the last two, one bit further back (a bit was lost: one bit of
				 * the next is here already) or seven (one too many: all but one of the next's) ? */
				uint8_t c1 = byte_of(s, v >> 9), c2 = byte_of(s, v >> 1), d1 = byte_of(s, v >> 15), d2 = byte_of(s, v >> 7);
				if (sense(c1) && sense(c2)) {
					s->bits = 1;
					again(s, c1, c2, 1);
				} else if (sense(d1) && sense(d2)) {
					s->bits = 7;
					again(s, d1, d2, 2);
				} else
					take(s, c);
			} else
				take(s, c);
		}
		if ((s->plus && s->dashes >= 3u) || s->odd >= 14u || s->n >= WXS_MAX) {
			copy_end(s, now);
			if (decide(s, false, a)) {
				done(s);
				return true;
			}
			if (s->copy >= 3u)
				done(s);
		}
		return false;
	}
	if (s->got < 32u)
		return false;
	for (unsigned m = 0; m < 2u; m++) {      /* either way up? */
		uint32_t x = m ? ~v : v;
		if (ones(x ^ Z_AIR) <= 2u) {
			s->on = 1;
			s->way = (uint8_t)which;
			s->inv = (uint8_t)m;
			s->bits = s->odd = s->plus = s->dashes = 0;
			s->n = 0;
			s->headers++;
			for (int i = 0; i < 4; i++)
				take(s, (uint8_t)"ZCZC"[i]);
			return false;
		}
		if (x == N_AIR) {                    /* the end of the message */
			s->ends++;
			s->got = 0;
			return false;
		}
	}
	return false;
}

bool WXS_Word(WxSame *s, uint16_t w, uint32_t now, WxAlert *a)
{
	uint32_t x[4];
	bool r = false;

	x[0] = w;
	x[1] = (uint32_t)(w << 8 | w >> 8) & 0xFFFFu;
	x[2] = rev8(w);
	x[3] = rev8(x[1]);
	for (int i = 15; i >= 0; i--) {
		if (s->got < 32u)
			s->got++;
		for (unsigned k = 0; k < 4u; k++)
			r |= bit(s, k, x[k] >> i & 1u, now, a);
	}
	return r;
}

void WXS_Lost(WxSame *s, uint32_t now)
{
	if (s->on)
		copy_end(s, now);
	s->got = 0;
}

bool WXS_Tick(WxSame *s, uint32_t now, WxAlert *a)
{
	bool r = false;

	if (s->on || !s->copy || (int32_t)(now - s->last) < 3500)
		return false;
	r = decide(s, true, a);
	done(s);
	return r;
}
