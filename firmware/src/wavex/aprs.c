/* WaveX Mini / wavexradio.com: APRS (aprs.h). Our own code. */
#include "wavex/aprs.h"

/* ------------------------------------------------------------------------------------------- strings */
static int slen(const char *s)
{
	int n = 0;
	while (s[n])
		n++;
	return n;
}

static void scpy(char *d, const char *s, int max)
{
	int i = 0;
	while (s[i] && i < max - 1) {
		d[i] = s[i];
		i++;
	}
	d[i] = 0;
}

static void scat(char *d, const char *s)
{
	int n = slen(d);
	while (*s)
		d[n++] = *s++;
	d[n] = 0;
}

static bool same(const char *a, const char *b)
{
	while (*a && *a == *b) {
		a++;
		b++;
	}
	return *a == *b;
}

/* printable text from the air into b (at most max - 1 characters, the rest left off) */
static void text_in(char *b, int max, const uint8_t *p, int n)
{
	int k = 0;

	for (int i = 0; i < n && k < max - 1; i++)
		if (p[i] >= 32u && p[i] < 127u)
			b[k++] = (char)p[i];
	while (k && b[k - 1] == ' ')
		k--;
	b[k] = 0;
}

static bool dig(uint8_t c) { return c >= '0' && c <= '9'; }

/* n digits; a space (position ambiguity) counts as 0 */
static bool num(const uint8_t *p, int n, int *v)
{
	*v = 0;
	for (int i = 0; i < n; i++) {
		if (!dig(p[i]) && p[i] != ' ')
			return false;
		*v = *v * 10 + (p[i] == ' ' ? 0 : p[i] - '0');
	}
	return true;
}

/* degrees, minutes and hundredths of a minute into 1/100000 degree */
static int32_t e5(int deg, int min_h)
{
	return (int32_t)deg * 100000 + (int32_t)(((int32_t)min_h * 100000 + 3000) / 6000);
}

/* ------------------------------------------------------------------------------------------- positions */
/* uncompressed, 19 characters: DDMM.hhN, the symbol table, DDDMM.hhW, the symbol code */
static bool pos_plain(const uint8_t *p, int len, AprsRep *r)
{
	int dd, mm, hh, ddd, mm2, hh2;
	bool s, w;

	if (len < 19 || p[4] != '.' || p[14] != '.')
		return false;
	if (!num(p, 2, &dd) || !num(p + 2, 2, &mm) || !num(p + 5, 2, &hh) || !num(p + 9, 3, &ddd) || !num(p + 12, 2, &mm2)
	    || !num(p + 15, 2, &hh2))
		return false;
	if ((p[7] != 'N' && p[7] != 'S' && p[7] != 'n' && p[7] != 's') || (p[17] != 'E' && p[17] != 'W' && p[17] != 'e' && p[17] != 'w'))
		return false;
	if (dd > 90 || mm > 59 || ddd > 180 || mm2 > 59)
		return false;
	s = p[7] == 'S' || p[7] == 's';
	w = p[17] == 'W' || p[17] == 'w';
	r->lat = e5(dd, mm * 100 + hh);
	r->lon = e5(ddd, mm2 * 100 + hh2);
	if (s)
		r->lat = -r->lat;
	if (w)
		r->lon = -r->lon;
	if (r->lat > 9000000 || r->lat < -9000000 || r->lon > 18000000 || r->lon < -18000000)
		return false;
	r->sym[0] = (char)p[8];
	r->sym[1] = (char)p[18];
	r->pos = true;
	return true;
}

static bool b91(const uint8_t *p, uint32_t *v)
{
	*v = 0;
	for (int i = 0; i < 4; i++) {
		if (p[i] < 33u || p[i] > 123u)
			return false;
		*v = *v * 91u + (uint32_t)(p[i] - 33u);
	}
	return true;
}

/* compressed, 13 characters: the table, four base-91 of latitude, four of longitude, the code, course / speed, type */
static bool pos_comp(const uint8_t *p, int len, AprsRep *r)
{
	uint32_t y, x;
	char t = (char)p[0];

	if (len < 13 || !((t == '/' || t == '\\') || (t >= 'A' && t <= 'Z') || (t >= 'a' && t <= 'j')))
		return false;
	if (!b91(p + 1, &y) || !b91(p + 5, &x))
		return false;
	r->lat = 9000000 - (int32_t)(((int64_t)y * 100000 + 190463) / 380926);       /* rounded to the nearest 1e-5 */
	r->lon = -18000000 + (int32_t)(((int64_t)x * 100000 + 95231) / 190463);
	if (r->lat > 9000000 || r->lat < -9000000 || r->lon > 18000000 || r->lon < -18000000)
		return false;
	r->sym[0] = t >= 'a' && t <= 'j' ? (char)('0' + t - 'a') : t;   /* an overlay digit is sent as a-j */
	r->sym[1] = (char)p[9];
	if (p[10] != ' ' && p[10] >= '!' && p[10] <= 'z' && p[11] >= '!' && p[11] <= 'z' && (p[12] - 33u) >> 3 & 3u) {
		int c = (p[10] - 33) * 4;       /* course and speed (a GPS fix): the course; the speed needs a power, left off */
		r->course = (int16_t)(c ? c : 360);
	}
	r->pos = true;
	return true;
}

/* a position, then the comment (a course / speed or another 7-character extension at its start set aside) */
static int position(const uint8_t *p, int len, AprsRep *r)
{
	if (len >= 19 && (dig(p[0]) || p[0] == ' ') && pos_plain(p, len, r))
		return 19;
	if (len >= 13 && pos_comp(p, len, r))
		return 13;
	return -1;
}

static void comment(AprsRep *r, const uint8_t *p, int len)
{
	if (len >= 7 && dig(p[0]) && dig(p[1]) && dig(p[2]) && p[3] == '/' && dig(p[4]) && dig(p[5]) && dig(p[6])) {
		r->course = (int16_t)((p[0] - '0') * 100 + (p[1] - '0') * 10 + (p[2] - '0'));
		r->speed = (int16_t)((p[4] - '0') * 100 + (p[5] - '0') * 10 + (p[6] - '0'));
		p += 7;
		len -= 7;
	} else if (len >= 7 && ((p[0] == 'P' && p[1] == 'H' && p[2] == 'G') || (p[0] == 'R' && p[1] == 'N' && p[2] == 'G')
	                        || (p[0] == 'D' && p[1] == 'F' && p[2] == 'S'))) {
		p += 7;
		len -= 7;
	}
	while (len && *p == ' ') {
		p++;
		len--;
	}
	text_in(r->text, (int)sizeof r->text, p, len);
}

/* ------------------------------------------------------------------------------------------- Mic-E
 * The latitude's six digits, three message bits, north / south, the longitude's +100 and east / west are in the
 * destination's six characters: 0-9 a digit (message bit 0; south, +0, east), A-J a digit with a custom message bit, K
 * a space (custom), L a space (bit 0), P-Y a digit (standard bit 1; north, +100, west), Z a space (standard). The
 * information field: the type, the longitude's degrees + 28, minutes + 28, hundredths + 28, speed and course in three
 * bytes, the symbol's code and table, then the status text (an altitude xxx} and a radio's own marks set aside). */
static const char *const MICE[9] = { 0, "Off duty", "En route", "In service", "Returning", "Committed", "Special",
                                     "Priority", "EMERGENCY" };

const char *APRS_MicE(uint8_t m) { return m < 9u ? MICE[m] : 0; }

static bool mic_e(const char *dst, const uint8_t *p, int len, AprsRep *r)
{
	int d[6], bits = 0, custom = 0, std = 0, lond, lonm, lonh, sp, dc, se;
	bool north = false, off = false, west = false;

	if (len < 9 || slen(dst) < 6)
		return false;
	for (int i = 0; i < 6; i++) {
		char c = dst[i];
		int bit = 0, flag = 0;
		if (c >= '0' && c <= '9')
			d[i] = c - '0';
		else if (c >= 'A' && c <= 'J' && i < 3)
			d[i] = c - 'A', bit = 1, custom++;
		else if (c == 'K' && i < 3)
			d[i] = 0, bit = 1, custom++;
		else if (c == 'L')
			d[i] = 0;
		else if (c >= 'P' && c <= 'Y')
			d[i] = c - 'P', bit = 1, flag = 1, std += i < 3;
		else if (c == 'Z')
			d[i] = 0, bit = 1, flag = 1, std += i < 3;
		else
			return false;
		if (i < 3)
			bits = bits << 1 | bit;
		if (i == 3)
			north = flag;
		if (i == 4)
			off = flag;
		if (i == 5)
			west = flag;
	}
	if (d[0] * 10 + d[1] > 89 || d[2] * 10 + d[3] > 59)
		return false;
	lond = p[1] - 28 + (off ? 100 : 0);
	if (lond >= 180 && lond <= 189)
		lond -= 80;
	else if (lond >= 190 && lond <= 199)
		lond -= 190;
	lonm = p[2] - 28;
	if (lonm >= 60)
		lonm -= 60;
	lonh = p[3] - 28;
	if (lond < 0 || lond > 179 || lonm < 0 || lonm > 59 || lonh < 0 || lonh > 99)
		return false;
	r->lat = e5(d[0] * 10 + d[1], (d[2] * 10 + d[3]) * 100 + d[4] * 10 + d[5]);
	r->lon = e5(lond, lonm * 100 + lonh);
	if (!north)
		r->lat = -r->lat;
	if (west)
		r->lon = -r->lon;
	sp = (p[4] - 28) * 10;
	dc = p[5] - 28;
	se = p[6] - 28;
	if (sp >= 0 && dc >= 0 && se >= 0) {
		int speed = sp + dc / 10, course = (dc % 10) * 100 + se;
		if (speed >= 800)
			speed -= 800;
		if (course >= 400)
			course -= 400;
		r->speed = (int16_t)speed;
		r->course = (int16_t)course;
	}
	r->sym[1] = (char)p[7];
	r->sym[0] = (char)p[8];
	r->pos = true;
	if (custom && std)
		r->mice = 0;                     /* a mix: unknown */
	else if (!custom)
		r->mice = (uint8_t)(bits ? 8 - bits : 8);   /* 111 Off duty (1) .. 001 Priority (7), 000 EMERGENCY (8) */
	/* the status text: a radio's mark, an altitude, the marks some radios put at the end */
	{
		const uint8_t *t = p + 9;
		int n = len - 9;
		bool yaesu = n && (*t == '`' || *t == '\'');
		if (n && (*t == ']' || *t == '>' || *t == '`' || *t == '\''))
			t++, n--;
		if (n >= 4 && t[3] == '}')
			t += 4, n -= 4;
		if (n && (t[n - 1] == '=' || t[n - 1] == '^') && !yaesu)
			n--;
		if (yaesu && n >= 2 && t[n - 2] == '_')
			n -= 2;
		text_in(r->text, (int)sizeof r->text, t, n);
	}
	return true;
}

/* ------------------------------------------------------------------------------------------- the data types */
static bool parse(const char *src, const char *dst, const char *via, const uint8_t *in, int len, AprsRep *r, int depth)
{
	int k, at;

	for (unsigned i = 0; i < sizeof *r; i++)
		((uint8_t *)r)[i] = 0;
	r->course = r->speed = -1;
	scpy(r->call, src, APRS_CALL);
	scpy(r->from, src, APRS_CALL);
	scpy(r->via, via, APRS_CALL);
	if (len < 1)
		return false;
	switch (in[0]) {
	case '!':
	case '=':                            /* a position, no time */
	case '/':
	case '@':                            /* a position with a time (seven characters) */
		at = in[0] == '/' || in[0] == '@' ? 8 : 1;
		if (len < at)
			return false;
		k = position(in + at, len - at, r);
		if (k < 0)
			return false;
		r->kind = r->sym[1] == '_' ? APRS_K_WX : APRS_K_POS;
		comment(r, in + at + k, len - at - k);
		return true;
	case ';':                            /* an object: its name, live or killed, a time, its position */
		if (len < 18 || (in[10] != '*' && in[10] != '_'))
			return false;
		text_in(r->call, APRS_CALL, in + 1, 9);
		if (!r->call[0])
			return false;
		r->killed = in[10] == '_';
		k = position(in + 18, len - 18, r);
		if (k < 0)
			return false;
		r->kind = APRS_K_OBJ;
		comment(r, in + 18 + k, len - 18 - k);
		return true;
	case ')':                            /* an item: a name of 3-9, live or killed, a position */
		for (k = 1; k < len && k <= 10 && in[k] != '!' && in[k] != '_'; k++)
			;
		if (k < 4 || k > 10 || k >= len)
			return false;
		text_in(r->call, APRS_CALL, in + 1, k - 1);
		r->killed = in[k] == '_';
		at = position(in + k + 1, len - k - 1, r);
		if (at < 0)
			return false;
		r->kind = APRS_K_ITEM;
		comment(r, in + k + 1 + at, len - k - 1 - at);
		return true;
	case '`':
	case '\'':
	case 0x1C:
	case 0x1D:                           /* Mic-E */
		if (!mic_e(dst, in, len, r))
			return false;
		r->kind = r->sym[1] == '_' ? APRS_K_WX : APRS_K_POS;
		return true;
	case ':':                            /* a message, an ack or a reject: to whom (nine characters), the text */
		if (len < 11 || in[10] != ':')
			return false;
		text_in(r->to, APRS_CALL, in + 1, 9);
		if (!r->to[0])
			return false;
		{
			const uint8_t *t = in + 11;
			int n = len - 11, brace = -1;
			if (n >= 4 && n <= 8 && ((t[0] == 'a' && t[1] == 'c' && t[2] == 'k') || (t[0] == 'r' && t[1] == 'e' && t[2] == 'j'))) {
				r->kind = t[0] == 'a' ? APRS_K_ACK : APRS_K_REJ;
				text_in(r->id, (int)sizeof r->id, t + 3, n - 3);
				for (int i = 0; r->id[i]; i++)
					if (r->id[i] == '}')
						r->id[i] = 0;    /* (the reply-ack form: the id we sent, then the other's) */
				return r->id[0] != 0;
			}
			for (int i = 0; i < n; i++)
				if (t[i] == '{') {
					brace = i;
					break;
				}
			r->kind = APRS_K_MSG;
			if (brace >= 0) {
				text_in(r->id, (int)sizeof r->id, t + brace + 1, n - brace - 1);
				for (int i = 0; r->id[i]; i++)
					if (r->id[i] == '}')
						r->id[i] = 0;
				n = brace;
			}
			text_in(r->text, (int)sizeof r->text, t, n);
		}
		return true;
	case '>':                            /* status (a time first, DDHHMMz, set aside) */
		k = 1;
		if (len >= 8 && in[7] == 'z' && dig(in[1]) && dig(in[2]) && dig(in[3]) && dig(in[4]) && dig(in[5]) && dig(in[6]))
			k = 8;
		r->kind = APRS_K_STATUS;
		text_in(r->text, (int)sizeof r->text, in + k, len - k);
		return true;
	case '}':                            /* third-party: SRC>DST,PATH:info, read as the station inside */
		if (depth)
			return false;
		{
			char s2[APRS_CALL], d2[APRS_CALL];
			int i = 1, a = 0, b = 0;
			while (i < len && in[i] != '>' && a < (int)APRS_CALL - 1)
				s2[a++] = (char)in[i++];
			s2[a] = 0;
			if (i >= len || in[i] != '>' || !a)
				return false;
			i++;
			while (i < len && in[i] != ',' && in[i] != ':' && b < (int)APRS_CALL - 1)
				d2[b++] = (char)in[i++];
			d2[b] = 0;
			while (i < len && in[i] != ':')
				i++;
			if (i >= len)
				return false;
			return parse(s2, d2, src, in + i + 1, len - i - 1, r, depth + 1);
		}
	case '_':
		r->kind = APRS_K_WX;
		text_in(r->text, (int)sizeof r->text, in + 1, len - 1);
		return true;
	case 'T':
		r->kind = APRS_K_TELEM;
		text_in(r->text, (int)sizeof r->text, in, len);
		return true;
	default:
		r->kind = APRS_K_OTHER;
		text_in(r->text, (int)sizeof r->text, in, len);
		return true;
	}
}

bool APRS_Parse(const char *src, const char *dst, const char *via, const uint8_t *info, uint16_t len, AprsRep *r)
{
	return parse(src, dst, via, info, (int)len, r, 0);
}

/* ------------------------------------------------------------------------------------------- symbols */
typedef struct { char t, c; uint8_t kind; const char *name; } Sym;
static const Sym SYMS[] = {
	{ '/', '-', APRS_S_HOUSE, "House" },      { '/', '>', APRS_S_CAR, "Car" },          { '/', '[', APRS_S_PERSON, "Person" },
	{ '/', 'k', APRS_S_TRUCK, "Truck" },      { '/', 'u', APRS_S_TRUCK, "Truck (18 wheels)" },
	{ '/', 'j', APRS_S_CAR, "Jeep" },         { '/', 'v', APRS_S_CAR, "Van" },          { '/', 'R', APRS_S_CAR, "RV" },
	{ '/', 'U', APRS_S_CAR, "Bus" },          { '/', '<', APRS_S_BIKE, "Motorcycle" },  { '/', 'b', APRS_S_BIKE, "Bicycle" },
	{ '/', '#', APRS_S_DIGI, "Digipeater" },  { '/', '&', APRS_S_IGATE, "Gateway" },    { '/', 'r', APRS_S_DIGI, "Repeater" },
	{ '/', '_', APRS_S_WX, "Weather station" }, { '/', 'W', APRS_S_WX, "NWS site" },    { '/', '\'', APRS_S_PLANE, "Small plane" },
	{ '/', '^', APRS_S_PLANE, "Large plane" }, { '/', 'X', APRS_S_PLANE, "Helicopter" }, { '/', 'g', APRS_S_PLANE, "Glider" },
	{ '/', 'O', APRS_S_PLANE, "Balloon" },    { '/', 'Y', APRS_S_BOAT, "Yacht" },       { '/', 's', APRS_S_BOAT, "Ship" },
	{ '/', 'C', APRS_S_BOAT, "Canoe" },       { '/', 'a', APRS_S_EMERG, "Ambulance" },  { '/', 'f', APRS_S_EMERG, "Fire truck" },
	{ '/', 'd', APRS_S_EMERG, "Fire dept" },  { '/', '!', APRS_S_EMERG, "Police" },     { '/', 'P', APRS_S_EMERG, "Police" },
	{ '/', 'h', APRS_S_EMERG, "Hospital" },   { '/', 'o', APRS_S_EMERG, "EOC" },        { '/', 'c', APRS_S_EMERG, "Incident post" },
	{ '/', ';', APRS_S_OTHER, "Campsite" },   { '/', 'K', APRS_S_OTHER, "School" },     { '/', 'H', APRS_S_HOUSE, "Hotel" },
	{ '/', 'y', APRS_S_HOUSE, "Yagi at home" }, { '/', 'n', APRS_S_DIGI, "Node" },      { '/', 'l', APRS_S_OTHER, "Laptop" },
	{ '/', '$', APRS_S_OTHER, "Phone" },      { '/', 'e', APRS_S_OTHER, "Horse" },      { '/', 'p', APRS_S_OTHER, "Dog" },
	{ '/', '=', APRS_S_OTHER, "Train" },      { '/', 'F', APRS_S_OTHER, "Tractor" },    { '/', '/', APRS_S_OTHER, "Dot" },
	{ '\\', '#', APRS_S_DIGI, "Digipeater" }, { '\\', '&', APRS_S_IGATE, "Gateway" },   { '\\', '>', APRS_S_CAR, "Car" },
	{ '\\', '-', APRS_S_HOUSE, "House (HF)" }, { '\\', '_', APRS_S_WX, "Weather" },     { '\\', 'a', APRS_S_EMERG, "ARES / RACES" },
	{ '\\', 'k', APRS_S_CAR, "SUV" },         { '\\', 'u', APRS_S_TRUCK, "Truck" },     { '\\', 'v', APRS_S_CAR, "Van" },
	{ '\\', 'n', APRS_S_OTHER, "Triangle" },  { '\\', '!', APRS_S_EMERG, "EMERGENCY" }, { '\\', 'S', APRS_S_OTHER, "Satellite" },
};

static const Sym *sym_of(char t, char c)
{
	char tt = t == '/' ? '/' : '\\';         /* an overlay character is the alternate table's */
	for (unsigned i = 0; i < sizeof SYMS / sizeof SYMS[0]; i++)
		if (SYMS[i].t == tt && SYMS[i].c == c)
			return &SYMS[i];
	return 0;
}

const char *APRS_SymName(char t, char c)
{
	const Sym *s = sym_of(t, c);
	return s ? s->name : 0;
}

uint8_t APRS_SymKind(char t, char c)
{
	const Sym *s = sym_of(t, c);
	return s ? s->kind : APRS_S_OTHER;
}

const char APRS_MY_SYM[APRS_MY_SYMS][2] = {
	{ '/', '[' }, { '/', '>' }, { '/', '-' }, { '/', 'k' }, { '/', 'j' }, { '/', 'b' }, { '/', 'R' }, { '/', 'Y' },
};

/* ------------------------------------------------------------------------------------------- the geography */
static const uint16_t COS_Q15[91] = {
	32767, 32762, 32747, 32722, 32687, 32642, 32587, 32523, 32448, 32364, 32269, 32165, 32051,
	31927, 31794, 31650, 31498, 31335, 31163, 30982, 30791, 30591, 30381, 30162, 29934, 29697,
	29451, 29196, 28932, 28659, 28377, 28087, 27788, 27481, 27165, 26841, 26509, 26169, 25821,
	25465, 25101, 24730, 24351, 23964, 23571, 23170, 22762, 22347, 21925, 21497, 21062, 20621,
	20173, 19720, 19260, 18794, 18323, 17846, 17364, 16876, 16384, 15886, 15383, 14876, 14364,
	13848, 13328, 12803, 12275, 11743, 11207, 10668, 10126, 9580, 9032, 8481, 7927, 7371,
	6813, 6252, 5690, 5126, 4560, 3993, 3425, 2856, 2286, 1715, 1144, 572, 0,
};
static const uint16_t ATAN_C[65] = {   /* atan(i / 64) in 1/100 degree */
	0, 90, 179, 268, 358, 447, 536, 624, 713, 800, 888, 975, 1062,
	1148, 1234, 1319, 1404, 1488, 1571, 1653, 1735, 1817, 1897, 1977, 2056, 2134,
	2211, 2287, 2363, 2438, 2511, 2584, 2657, 2728, 2798, 2867, 2936, 3003, 3070,
	3136, 3201, 3264, 3327, 3390, 3451, 3511, 3571, 3629, 3687, 3744, 3800, 3855,
	3909, 3963, 4016, 4067, 4119, 4169, 4218, 4267, 4315, 4363, 4409, 4455, 4500,
};

static int32_t cos_q15(int32_t la)
{
	uint32_t a = (uint32_t)(la < 0 ? -la : la), d = a / 100000u, f = a % 100000u;

	if (d >= 90u)
		return 0;
	return (int32_t)COS_Q15[d] + ((int32_t)COS_Q15[d + 1u] - (int32_t)COS_Q15[d]) * (int32_t)f / 100000;
}

static uint32_t isqrt64(uint64_t v)
{
	uint64_t r = 0, b = (uint64_t)1 << 62;

	while (b > v)
		b >>= 2;
	while (b) {
		if (v >= r + b) {
			v -= r + b;
			r = (r >> 1) + b;
		} else
			r >>= 1;
		b >>= 2;
	}
	return (uint32_t)r;
}

/* east and north in 1/100000 degree of a great circle (the east-west shrunk by the latitude's cosine) */
static void delta(int32_t la1, int32_t lo1, int32_t la2, int32_t lo2, int64_t *x, int64_t *y)
{
	int64_t dx = (int64_t)lo2 - lo1;

	if (dx > 18000000)
		dx -= 36000000;
	if (dx < -18000000)
		dx += 36000000;
	*x = dx * cos_q15((int32_t)(((int64_t)la1 + la2) / 2)) / 32767;
	*y = (int64_t)la2 - la1;
}

uint32_t APRS_Dist(int32_t la1, int32_t lo1, int32_t la2, int32_t lo2)
{
	int64_t x, y;

	delta(la1, lo1, la2, lo2, &x, &y);
	return (uint32_t)((uint64_t)isqrt64((uint64_t)(x * x + y * y)) * 111195u / 100000u);   /* 111.195 km a degree */
}

static uint32_t atan_r(uint64_t n, uint64_t d)   /* n <= d: atan(n / d) in 1/100 degree */
{
	uint32_t t = d ? (uint32_t)((n << 16) / d) : 0, i = t >> 10, f = t & 1023u;

	if (i >= 64u)
		return 4500u;
	return ATAN_C[i] + (uint32_t)(((uint32_t)ATAN_C[i + 1u] - ATAN_C[i]) * f / 1024u);
}

uint16_t APRS_Bearing(int32_t la1, int32_t lo1, int32_t la2, int32_t lo2)
{
	int64_t x, y;
	uint64_t ax, ay;
	uint32_t a;

	delta(la1, lo1, la2, lo2, &x, &y);
	if (!x && !y)
		return 0;
	ax = (uint64_t)(x < 0 ? -x : x);
	ay = (uint64_t)(y < 0 ? -y : y);
	a = ax <= ay ? atan_r(ax, ay) : 9000u - atan_r(ay, ax);   /* from north toward the axis it is nearer */
	if (x >= 0 && y < 0)
		a = 18000u - a;
	else if (x < 0 && y < 0)
		a = 18000u + a;
	else if (x < 0)
		a = 36000u - a;
	return (uint16_t)((a + 50u) / 100u % 360u);
}

const char *APRS_Compass(uint16_t deg)
{
	static const char *const C[8] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
	return C[((deg + 22u) % 360u) / 45u];
}

static void udec(char *b, uint32_t v)
{
	char t[12];
	int n = 0;
	do {
		t[n++] = (char)('0' + v % 10u);
		v /= 10u;
	} while (v);
	while (n)
		*b++ = t[--n];
	*b = 0;
}

void APRS_DistText(char *b, uint32_t m, bool km)
{
	uint32_t t = km ? (m + 50u) / 100u : (uint32_t)(((uint64_t)m * 10u + 804u) / 1609u);   /* tenths */

	if (km && m < 1000u) {
		udec(b, m);
		scat(b, " m");
		return;
	}
	if (t < 100u) {
		udec(b, t / 10u);
		b += slen(b);
		*b++ = '.';
		*b++ = (char)('0' + t % 10u);
		*b = 0;
	} else
		udec(b, (t + 5u) / 10u);
	scat(b, km ? " km" : " mi");
}

void APRS_Grid(char *b, int32_t la, int32_t lo)
{
	uint32_t x = (uint32_t)(lo + 18000000), y = (uint32_t)(la + 9000000);

	if (x >= 36000000u)
		x = 35999999u;
	if (y >= 18000000u)
		y = 17999999u;
	b[0] = (char)('A' + x / 2000000u);
	b[1] = (char)('A' + y / 1000000u);
	x %= 2000000u;
	y %= 1000000u;
	b[2] = (char)('0' + x / 200000u);
	b[3] = (char)('0' + y / 100000u);
	x %= 200000u;
	y %= 100000u;
	b[4] = (char)('a' + x * 24u / 200000u);
	b[5] = (char)('a' + y * 24u / 100000u);
	b[6] = 0;
}

bool APRS_FromGrid(const char *g, int32_t *la, int32_t *lo)
{
	int n = slen(g);
	char c[8];
	uint32_t x, y;

	if (n != 4 && n != 6 && n != 8)
		return false;
	for (int i = 0; i < n; i++)
		c[i] = (char)(g[i] >= 'a' && g[i] <= 'z' ? g[i] - 'a' + 'A' : g[i]);
	if (c[0] < 'A' || c[0] > 'R' || c[1] < 'A' || c[1] > 'R' || !dig((uint8_t)c[2]) || !dig((uint8_t)c[3]))
		return false;
	x = (uint32_t)(c[0] - 'A') * 2000000u + (uint32_t)(c[2] - '0') * 200000u;
	y = (uint32_t)(c[1] - 'A') * 1000000u + (uint32_t)(c[3] - '0') * 100000u;
	if (n == 4) {
		x += 100000u;
		y += 50000u;
	} else {
		if (c[4] < 'A' || c[4] > 'X' || c[5] < 'A' || c[5] > 'X')
			return false;
		x += (uint32_t)(c[4] - 'A') * 200000u / 24u;
		y += (uint32_t)(c[5] - 'A') * 100000u / 24u;
		if (n == 6) {
			x += 200000u / 48u;
			y += 100000u / 48u;
		} else {
			if (!dig((uint8_t)c[6]) || !dig((uint8_t)c[7]))
				return false;
			x += (uint32_t)(c[6] - '0') * 200000u / 240u + 200000u / 480u;
			y += (uint32_t)(c[7] - '0') * 100000u / 240u + 100000u / 480u;
		}
	}
	*lo = (int32_t)x - 18000000;
	*la = (int32_t)y - 9000000;
	return true;
}

/* one number of degrees: a sign or a letter (N S E W) before or after, up to five decimals; *s moves past it */
static bool deg_in(const char **s, int32_t *v, char pos, char neg, int32_t max)
{
	const char *p = *s;
	bool minus = false, any = false;
	int32_t whole = 0, frac = 0, scale = 100000;

	while (*p == ' ' || *p == ',')
		p++;
	if (*p == '-' || *p == neg)
		minus = true, p++;
	else if (*p == '+' || *p == pos)
		p++;
	while (dig((uint8_t)*p)) {
		whole = whole * 10 + (*p++ - '0');
		any = true;
		if (whole > 999)
			return false;
	}
	if (*p == '.') {
		p++;
		while (dig((uint8_t)*p)) {
			if (scale > 1) {
				scale /= 10;
				frac += (*p - '0') * scale;
			}
			p++;
			any = true;
		}
	}
	if (*p == pos)
		p++;
	else if (*p == neg)
		minus = true, p++;
	if (!any)
		return false;
	*v = whole * 100000 + frac;
	if (*v > max)
		return false;
	if (minus)
		*v = -*v;
	*s = p;
	return true;
}

bool APRS_ParseLatLon(const char *s, int32_t *la, int32_t *lo)
{
	int32_t a, b;

	if (!deg_in(&s, &a, 'N', 'S', 9000000) || !deg_in(&s, &b, 'E', 'W', 18000000))
		return false;
	while (*s == ' ')
		s++;
	if (*s)
		return false;
	*la = a;
	*lo = b;
	return true;
}

static char *deg_out(char *b, int32_t v, char pos, char neg)
{
	uint32_t a = (uint32_t)(v < 0 ? -v : v), f = (a % 100000u + 5u) / 10u;   /* four decimals */

	if (f >= 10000u) {
		f -= 10000u;
		a += 100000u;
	}
	udec(b, a / 100000u);
	b += slen(b);
	*b++ = '.';
	for (uint32_t d = 1000u; d; d /= 10u)
		*b++ = (char)('0' + f / d % 10u);
	*b++ = v < 0 ? neg : pos;
	*b = 0;
	return b;
}

void APRS_LatLonText(char *b, int32_t la, int32_t lo)
{
	b = deg_out(b, la, 'N', 'S');
	*b++ = ' ';
	deg_out(b, lo, 'E', 'W');
}

/* ------------------------------------------------------------------------------------------- what we send */
static char *dm(char *b, int32_t v, int ddig, char pos, char neg)   /* DDMM.hhN / DDDMM.hhW */
{
	uint32_t a = (uint32_t)(v < 0 ? -v : v), d = a / 100000u, mh = ((a % 100000u) * 6000u + 50000u) / 100000u;

	if (mh >= 6000u) {
		mh -= 6000u;
		d++;
	}
	for (int i = ddig - 1; i >= 0; i--)
		*b++ = (char)('0' + d / (i == 2 ? 100u : i == 1 ? 10u : 1u) % 10u);
	*b++ = (char)('0' + mh / 1000u);
	*b++ = (char)('0' + mh / 100u % 10u);
	*b++ = '.';
	*b++ = (char)('0' + mh / 10u % 10u);
	*b++ = (char)('0' + mh % 10u);
	*b++ = v < 0 ? neg : pos;
	return b;
}

void APRS_PosReport(char *b, int32_t la, int32_t lo, char table, char code, const char *comment)
{
	*b++ = '=';                          /* a position, no time, and this station takes messages */
	b = dm(b, la, 2, 'N', 'S');
	*b++ = table;
	b = dm(b, lo, 3, 'E', 'W');
	*b++ = code;
	*b = 0;
	scat(b, comment);
}

static char *to9(char *b, const char *to)   /* :ADDRESSEE: with the addressee padded to nine */
{
	int i = 0;
	*b++ = ':';
	for (; to[i] && i < 9; i++)
		*b++ = to[i];
	for (; i < 9; i++)
		*b++ = ' ';
	*b++ = ':';
	*b = 0;
	return b;
}

void APRS_Message(char *b, const char *to, const char *text, const char *id)
{
	b = to9(b, to);
	scat(b, text);
	if (id && id[0]) {
		scat(b, "{");
		scat(b, id);
	}
}

void APRS_Ack(char *b, const char *to, const char *id)
{
	b = to9(b, to);
	scat(b, "ack");
	scat(b, id);
}

/* ------------------------------------------------------------------------------------------- the lists */
void APRS_ListAdd(AprsList *l, const AprsRep *r, bool mine, int8_t dbm, uint32_t ms)
{
	AprsSta e, *o = 0;
	unsigned at = l->n;

	for (unsigned i = 0; i < l->n; i++)
		if (same(l->s[i].call, r->call)) {
			o = &l->s[i];
			at = i;
			break;
		}
	if (r->killed) {                     /* an object or item taken off: off the list */
		if (o) {
			for (unsigned i = at; i + 1u < l->n; i++)
				l->s[i] = l->s[i + 1u];
			l->n--;
		}
		return;
	}
	if (o)
		e = *o;
	else {
		for (unsigned i = 0; i < sizeof e; i++)
			((uint8_t *)&e)[i] = 0;
		scpy(e.call, r->call, APRS_CALL);
	}
	scpy(e.via, r->via, APRS_CALL);
	if (r->sym[1]) {
		e.sym[0] = r->sym[0];
		e.sym[1] = r->sym[1];
	}
	if (r->pos) {
		e.pos = true;
		e.lat = r->lat;
		e.lon = r->lon;
	}
	if (r->kind != APRS_K_MSG && r->kind != APRS_K_ACK && r->kind != APRS_K_REJ) {
		if (r->text[0] || r->pos)
			scpy(e.text, r->text, (int)sizeof e.text);
		if (r->kind != APRS_K_STATUS && r->kind != APRS_K_OTHER)
			e.kind = r->kind;
		e.mice = r->mice;
	}
	e.mine = mine;
	e.dbm = dbm;
	e.ms = ms;
	e.n = (uint8_t)(e.n < 99u ? e.n + 1u : 99u);
	if (!o) {
		if (l->n < APRS_STA_N)
			l->n++;
		at = l->n - 1u;                  /* the oldest kept makes the room */
	}
	for (unsigned i = at; i > 0; i--)
		l->s[i] = l->s[i - 1u];
	l->s[0] = e;
}

AprsMsg *APRS_MsgAdd(AprsMsgs *l, bool mine, const char *who, const char *text, const char *id, uint32_t ms)
{
	AprsMsg *m;

	if (l->n == APRS_MSG_N) {            /* full: the oldest goes */
		for (unsigned i = 1; i < APRS_MSG_N; i++)
			l->m[i - 1u] = l->m[i];
		l->n--;
	}
	m = &l->m[l->n++];
	scpy(m->who, who, APRS_CALL);
	scpy(m->text, text, (int)sizeof m->text);
	scpy(m->id, id ? id : "", (int)sizeof m->id);
	m->mine = mine;
	m->st = mine ? AM_SENT : AM_HEARD;
	m->ms = ms;
	return m;
}

bool APRS_MsgAcked(AprsMsgs *l, const char *who, const char *id, bool rejected)
{
	for (int i = (int)l->n - 1; i >= 0; i--) {
		AprsMsg *m = &l->m[i];
		if (m->mine && m->id[0] && same(m->id, id) && same(m->who, who)) {
			m->st = rejected ? AM_REJECTED : AM_ACKED;
			return true;
		}
	}
	return false;
}

bool APRS_MsgSeen(const AprsMsgs *l, const char *who, const char *id)
{
	if (!id[0])
		return false;
	for (unsigned i = 0; i < l->n; i++)
		if (!l->m[i].mine && same(l->m[i].who, who) && same(l->m[i].id, id))
			return true;
	return false;
}
