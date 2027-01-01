/* WaveX Mini / wavexradio.com: the 'X' commands of a programming session (proglink.h, docs/CPS-LINK.md): the 0.2.0
 * settings, the zone table, the power-on picture, the four pictures, Text's and APRS's settings, the screen, the
 * battery. Our own code.
 *
 * What is written goes in order from offset 0. The small areas are gathered in the session's sector buffer, checked and
 * kept at the commit: refused, nothing has changed. The big ones go straight into the flash, a sector erased when the
 * write reaches it, and count only from the commit on: the pictures by their head's mark (pics.h), the power-on picture
 * by its first two pixels, which stay erased (FF FF FF FF) until then. No address comes from the PC: only an offset
 * inside an area, so nothing else can be reached, the calibration least of all. */
#include "wavex/proglink.h"
#include "wavex/ext.h"
#include "wavex/fup.h"
#include "wavex/look.h"
#include "wavex/pics.h"
#include "wavex/txp.h"
#include "wavex/wxj.h"
#include "wavex/zone.h"
#include "driver/extflash.h"
#include "driver/system.h"

enum { OP_INFO = 0, OP_READ, OP_WRITE, OP_COMMIT };
enum { AR_INFO = 0, AR_GX, AR_ZONES, AR_BOOTPIC, AR_PIC1, AR_PIC4 = 7, AR_TEXT, AR_APRS, AR_SCREEN, AR_STATUS, AR_SYS, AR_LOOK, AR_N };
#define TEXT_LEN 212u                    /* call 11, flags 1, 8 x 25 */
#define FRAME_LEN 32768u
static const uint32_t SIZE[AR_N] = { 0, EXT_REC, 4096, FRAME_LEN, PIC_SLOT, PIC_SLOT, PIC_SLOT, PIC_SLOT, TEXT_LEN, 256, FRAME_LEN, 8, FUP_TOTAL(FUP_MAX), 65536 };
#define CAPS 0x3Fu                       /* this table, picture slots, Bluetooth, voice, (0.2.7) the fast update, (0.2.8) the packed screen */

static uint8_t *s_buf;                   /* the session's sector */
static PlSend   s_send;
static uint8_t  s_area;                  /* being written, 0: none */
static uint32_t s_next;                  /* the next offset */
static uint8_t  s_first[4];              /* the power-on picture's first two pixels, held back */
static bool     s_wrote, s_only;

/* the battery's minutes left (blife.c), FFFF: not known */
__attribute__((weak)) uint16_t BLIFE_MinutesLeft(void) { return 0xFFFFu; }

/* PICTURES' own (pics.c) win over these */
__attribute__((weak)) bool PICS_Commit(uint8_t slot) { (void)slot; return false; }
__attribute__((weak)) bool PICS_Busy(void) { return false; }

uint16_t PL_Crc(uint16_t c, const uint8_t *p, uint32_t n)
{
	while (n--) {
		c ^= (uint16_t)(*p++ << 8);
		for (int i = 0; i < 8; i++)
			c = (uint16_t)(c & 0x8000u ? (unsigned)c << 1 ^ 0x1021u : (unsigned)c << 1);
	}
	return c;
}

void PL_Reset(uint8_t *sector, PlSend send)
{
	s_buf = sector;
	s_send = send;
	s_area = 0;
	s_wrote = s_only = false;
}

void PL_Abort(void) { s_area = 0; }
bool PL_Wrote(void) { return s_wrote; }
bool PL_Only(void) { return s_only; }

static uint32_t len_of(const uint8_t *in) { return in[7] | (uint32_t)in[8] << 8; }

uint32_t PL_Need(const uint8_t *in, uint32_t n)
{
	if (n >= 2u && in[1] > OP_COMMIT)
		return 0;
	if (n < PL_HEAD)
		return PL_HEAD;
	if (len_of(in) > PL_MAX)
		return 0;
	return PL_HEAD + (in[1] == OP_WRITE ? len_of(in) : 0u) + 2u;
}

bool PL_Uses(const uint8_t *in) { return in[1] != OP_INFO; }
bool PL_Peeks(const uint8_t *in) { return in[1] == OP_INFO || (in[1] == OP_READ && (in[2] == AR_SCREEN || in[2] == AR_STATUS || in[2] == AR_LOOK)); }

static void answer(bool ok) { uint8_t b = ok ? 0x06 : 0x15; s_send(&b, 1); }

static bool staged(uint8_t a) { return a == AR_GX || a == AR_ZONES || a == AR_TEXT || a == AR_APRS; }
static uint32_t flash_at(uint8_t a, uint32_t off)
{
	return a == AR_SYS ? FUP_At(off) : (a == AR_BOOTPIC ? PIC_AT : PIC_BASE + (uint32_t)(a - AR_PIC1) * PIC_SLOT) + off;
}

/* ------------------------------------------------------------------------------------------- the small areas */
static void text_get(uint8_t *r)
{
	for (unsigned i = 0; i < TEXT_LEN; i++)
		r[i] = 0;
	for (unsigned i = 0; i < TXR_CALL_MAX && gTxr.call[i]; i++)
		r[i] = (uint8_t)gTxr.call[i];
	r[11] = (uint8_t)((gTxr.receipts ? 1u : 0u) | (gTxr.background ? 2u : 0u) | (gTxr.high ? 4u : 0u) | (gTxr.gmrs_on ? 8u : 0u));
	for (unsigned q = 0; q < TXR_QUICK; q++)
		for (unsigned i = 0; i < TXR_QUICK_LEN && gTxr.quick[q][i]; i++)
			r[12u + q * (TXR_QUICK_LEN + 1u) + i] = (uint8_t)gTxr.quick[q][i];
}

static bool plain(const uint8_t *s, unsigned n)   /* n bytes: printable text, a 0 somewhere, 0s after it */
{
	unsigned i = 0;
	while (i < n && s[i] >= 32 && s[i] < 127)
		i++;
	if (i == n)
		return false;
	for (; i < n; i++)
		if (s[i])
			return false;
	return true;
}

static bool text_put(const uint8_t *r)
{
	if (!plain(r, 11) || (r[0] && !TXP_CallOk((const char *)r)))
		return false;
	for (unsigned q = 0; q < TXR_QUICK; q++)
		if (!plain(r + 12u + q * 25u, 25))
			return false;
	wx_strcpy(gTxr.call, (const char *)r, sizeof gTxr.call);
	gTxr.receipts = r[11] & 1u;
	gTxr.background = (r[11] & 2u) != 0;
	gTxr.high = (r[11] & 4u) != 0;
	gTxr.gmrs_on = (r[11] & 8u) != 0;
	gTxr.asked = gTxr.asked || gTxr.receipts;         /* chosen: Text doesn't ask about them any more */
	for (unsigned q = 0; q < TXR_QUICK; q++)
		wx_strcpy(gTxr.quick[q], (const char *)r + 12u + q * 25u, sizeof gTxr.quick[q]);
	TXR_SaveSoon();
	TXR_SaveNow();
	return true;
}

static bool zones_put(const uint8_t *img)
{
	uint8_t n;
	bool blank = true;
	int e;

	for (uint32_t i = 0; i < 4096u && blank; i++)
		blank = img[i] == 0xFF;
	if (!blank && !ZN_ImageOk(img, &n))
		return false;
	e = XJ_Write(ZN_ADDR, img);              /* journaled: a power cut leaves the old table or this one */
	if (e == XJ_FOREIGN) {                   /* the journal's sectors hold something else: straight in, as stock would */
		e = EXTFLASH_Erase4K(ZN_ADDR);
		if (!e && !blank)
			e = EXTFLASH_Program(ZN_ADDR, img, 4096);
	}
	ZN_Check();
	return e == XJ_OK;
}

/* ------------------------------------------------------------------------------------------- reading */
static void read_area(uint8_t a, uint32_t off, uint32_t n)
{
	uint8_t head[PL_HEAD], b[64];
	const uint8_t *src = 0;
	uint16_t c;

	switch (a) {
	case AR_GX:     src = (const uint8_t *)&gX; break;
	case AR_SCREEN: src = (const uint8_t *)gfx_pixels(); break;
	case AR_TEXT:   text_get(s_buf); src = s_buf; break;
	case AR_APRS:   SIG_GetRec(s_buf); src = s_buf; break;
	case AR_STATUS: {
		uint16_t v = BATT_CentiVolts(), m = BLIFE_MinutesLeft(), id = WR_ChipId();
		s_buf[0] = BATT_Percent();
		s_buf[1] = (uint8_t)v;
		s_buf[2] = (uint8_t)(v >> 8);
		s_buf[3] = (uint8_t)m;
		s_buf[4] = (uint8_t)(m >> 8);
		s_buf[5] = (uint8_t)id;
		s_buf[6] = (uint8_t)(id >> 8);
		s_buf[7] = APP_MemoryOk() ? 1u : 0u;
		src = s_buf;
		break;
	}
	case AR_INFO:
		for (unsigned i = 0; i < 32u; i++)
			s_buf[i] = 0;
		s_buf[0] = 'W';
		s_buf[1] = 'X';
		s_buf[2] = 'M';
		s_buf[3] = '2';
		wx_strcpy((char *)s_buf + 4, WX_VERSION, 16);
		s_buf[20] = CAPS;
		s_buf[24] = WX_PUBLIC ? 1u : 0u;
#ifdef __PI32V2__
		for (unsigned i = 0; i < 4u; i++)      /* (0.2.7) this build's number (tools/sysbuild.py) */
			s_buf[28u + i] = ((const volatile uint8_t *)(uintptr_t)FUP_SYSTEM)[0x14u + i];
#endif
		src = s_buf;
		break;
	default:
		break;
	}
	if (a == AR_GX)                      /* its CRC right whatever the menus changed since it was kept */
		gX.crc = EXT_Crc32((const uint8_t *)&gX, EXT_REC - 4u);
	head[0] = 'X';
	head[1] = a == AR_INFO ? OP_INFO : OP_READ;
	head[2] = a;
	for (int i = 0; i < 4; i++)
		head[3 + i] = (uint8_t)(off >> (8 * i));
	head[7] = (uint8_t)n;
	head[8] = (uint8_t)(n >> 8);
	c = PL_Crc(0, head, PL_HEAD);
	s_send(head, PL_HEAD);
	while (n) {
		uint32_t k = n < sizeof b - 4u ? n : sizeof b - 4u;     /* 60: three Bluetooth packets */
		if (src)
			for (uint32_t i = 0; i < k; i++)
				b[i] = src[off + i];
		else
			EXTFLASH_Read(a == AR_ZONES ? ZN_ADDR + off : flash_at(a, off), b, k);
		c = PL_Crc(c, b, k);
		off += k;
		n -= k;
		if (!n) {                        /* the CRC with the last of it */
			b[k++] = (uint8_t)c;
			b[k++] = (uint8_t)(c >> 8);
		}
		s_send(b, k);
	}
}

/* ------------------------------------------------------------------------------------------- the screen, packed (0.2.8)
 * a tester: with the CPS's live screen on, the radio hardly had time for its keys (32 KB each time, 3 s). Now only the rows
 * that changed since the picture the PC has, each packed: its number, then 0-127: so many + 1 times the pixel that follows,
 * 128-255: so many - 127 pixels as they are. In front the picture's number (u16), which the PC asks with the next time. */
static uint32_t s_row[128];              /* what each row was in the last picture */
static uint16_t s_pic;

static uint32_t pack_row(const uint8_t *p, uint8_t y, uint8_t *o)   /* 128 pixels, 2 bytes each; o: 260 bytes */
{
	uint32_t n = 0, i = 0;

	o[n++] = y;
	while (i < 128u) {
		uint32_t k = 1;
		while (i + k < 128u && p[2u * (i + k)] == p[2u * i] && p[2u * (i + k) + 1u] == p[2u * i + 1u])
			k++;
		if (k > 1u) {
			o[n++] = (uint8_t)(k - 1u);
			o[n++] = p[2u * i];
			o[n++] = p[2u * i + 1u];
			i += k;
		} else {                         /* pixels until two alike follow */
			uint32_t at = n++, c = 0;
			do {
				o[n++] = p[2u * i];
				o[n++] = p[2u * i + 1u];
				i++;
				c++;
			} while (i < 128u && !(i + 1u < 128u && p[2u * i] == p[2u * i + 2u] && p[2u * i + 1u] == p[2u * i + 3u]));
			o[at] = (uint8_t)(127u + c);
		}
	}
	return n;
}

static void look(uint32_t have)
{
	const uint8_t *px = (const uint8_t *)gfx_pixels();
	bool all = !have || have != s_pic;
	uint8_t ch[16], b[264];
	uint32_t n = 2;
	uint16_t c;

	for (unsigned i = 0; i < sizeof ch; i++)
		ch[i] = 0;
	for (unsigned y = 0; y < 128u; y++) {
		const uint8_t *p = px + y * 256u;
		uint32_t h = 2166136261u;
		for (unsigned i = 0; i < 256u; i += 2u)
			h = (h ^ (p[i] | (uint32_t)p[i + 1u] << 8)) * 16777619u;
		if (all || h != s_row[y]) {
			ch[y >> 3] |= (uint8_t)(1u << (y & 7u));
			n += pack_row(p, (uint8_t)y, b);
		}
		s_row[y] = h;
	}
	if (!++s_pic)
		s_pic = 1;
	b[0] = 'X';
	b[1] = OP_READ;
	b[2] = AR_LOOK;
	for (int i = 0; i < 4; i++)
		b[3 + i] = (uint8_t)(have >> (8 * i));
	b[7] = (uint8_t)n;
	b[8] = (uint8_t)(n >> 8);
	b[9] = (uint8_t)s_pic;
	b[10] = (uint8_t)(s_pic >> 8);
	c = PL_Crc(0, b, 11);
	s_send(b, 11);
	for (unsigned y = 0; y < 128u; y++)
		if (ch[y >> 3] >> (y & 7u) & 1u) {
			uint32_t k = pack_row(px + y * 256u, (uint8_t)y, b);
			c = PL_Crc(c, b, k);
			for (uint32_t o = 0; o < k; o += 60u)      /* three Bluetooth packets */
				s_send(b + o, k - o < 60u ? k - o : 60u);
			if (!(y & 15u))
				SYSTEM_WatchdogClear();
		}
	b[0] = (uint8_t)c;
	b[1] = (uint8_t)(c >> 8);
	s_send(b, 2);
}

/* ------------------------------------------------------------------------------------------- writing */
static bool same_there(uint8_t a, uint32_t off, const uint8_t *d, uint32_t n)
{
	uint8_t b[32];

	for (uint32_t i = 0; i < n; i++) {
		if (!(i & 31u) && !staged(a))
			EXTFLASH_Read(flash_at(a, off + i), b, n - i < 32u ? n - i : 32u);
		if (d[i] != (staged(a) ? s_buf[off + i] : a == AR_BOOTPIC && off + i < 4u ? s_first[off + i] : b[i & 31u]))
			return false;
	}
	return true;
}

static bool write_area(uint8_t a, uint32_t off, const uint8_t *d, uint32_t n)
{
	if (!off) {                          /* a new one begins */
		s_area = a;
		s_next = 0;
	}
	if (s_area != a || !n)
		return false;
	if (off + n == s_next)               /* the answer to this block got lost: it comes again */
		return same_there(a, off, d, n);
	if (off != s_next || (a == AR_BOOTPIC && !off && n < 4u))
		return false;
	if (staged(a)) {
		for (uint32_t i = 0; i < n; i++)
			s_buf[off + i] = d[i];
		s_next += n;
		return true;
	}
	if (a != AR_SYS)                     /* (it changes nothing the radio uses) */
		s_wrote = true;
	if (a == AR_SYS) {
		s_only = true;                   /* a block cut short is never read as stock's own write commands */
		if (!off && !FUP_Begin())
			goto bad;
	}
	while (n) {
		uint32_t at = flash_at(a, off), k = 0x1000u - (at & 0xFFFu), skip = 0;

		if (k > n)
			k = n;
		if (!(at & 0xFFFu) && EXTFLASH_Erase4K(at))
			goto bad;
		if (a == AR_BOOTPIC && !off) {   /* the first two pixels last: without them there is no picture */
			for (skip = 0; skip < 4u; skip++)
				s_first[skip] = d[skip];
		}
		if (k > skip && EXTFLASH_Program(at + skip, d + skip, k - skip))
			goto bad;
		off += k;
		d += k;
		n -= k;
		SYSTEM_WatchdogClear();
	}
	s_next = off;
	return true;
bad:
	s_area = 0;                          /* started again from offset 0, or not at all */
	return false;
}

static bool commit(uint8_t a, uint32_t off)
{
	bool ok = false;

	if (s_area != a || off != s_next || (off != SIZE[a] && a != AR_SYS && !(a >= AR_PIC1 && a <= AR_PIC4)))
		return false;
	switch (a) {
	case AR_GX:    ok = EXT_Put(s_buf); break;
	case AR_ZONES: ok = zones_put(s_buf); break;
	case AR_TEXT:  ok = text_put(s_buf); break;
	case AR_APRS:  ok = SIG_PutRec(s_buf); break;
	case AR_BOOTPIC:
		if (s_first[0] == 0xFF && s_first[1] == 0xFF && s_first[2] == 0xFF && s_first[3] == 0xFF)
			s_first[1] = 0xDF;           /* two white pixels look like "none": the first one a shade off */
		ok = EXTFLASH_Program(PIC_AT, s_first, 4) == 0;
		LOOK_Apply();                    /* home's background follows it */
		break;
	case AR_SYS:
		s_area = 0;
		return FUP_Commit(off);              /* it goes in when the session ends (prog.c) */
	default:
		ok = off >= PIC_DATA + PIC_LEN && PICS_Commit((uint8_t)(a - AR_PIC1));
		break;
	}
	s_area = 0;
	if (ok)
		s_wrote = true;
	return ok;
}

void PL_Command(const uint8_t *in)
{
	uint8_t op = in[1], a = in[2];
	uint32_t off = in[3] | (uint32_t)in[4] << 8 | (uint32_t)in[5] << 16 | (uint32_t)in[6] << 24, n = len_of(in);
	uint32_t body = PL_HEAD + (op == OP_WRITE ? n : 0u);

	if (PL_Crc(0, in, body) != (uint16_t)(in[body] | in[body + 1u] << 8) || a >= AR_N) {
		answer(false);
		return;
	}
	if (op == OP_INFO) {
		if (a || off || n)
			answer(false);
		else {
			s_area = 0;                  /* the buffer is used for it */
			read_area(AR_INFO, 0, 32);
		}
		return;
	}
	if (a == AR_LOOK) {
		if (op != OP_READ || n || off > 0xFFFFu)
			answer(false);
		else
			look(off);
		return;
	}
	if (!a || (a == AR_SYS && op == OP_READ) || off > SIZE[a] || n > SIZE[a] - off) {
		answer(false);
		return;
	}
	if (op == OP_READ) {
		if (!n) {
			answer(false);
			return;
		}
		if (a >= AR_TEXT && a != AR_SCREEN && staged(s_area))
			s_area = 0;                  /* a write of a small area begun and not finished: its buffer is needed */
		read_area(a, off, n);
		return;
	}
	/* writing: never on an empty battery, nor what is only to be read, nor a picture's slot while one is on the air */
	if (a == AR_SCREEN || a == AR_STATUS || BATT_Empty() || (a == AR_SYS && BATT_Percent() < FUP_BATT) || !APP_MemoryOk() || (a >= AR_PIC1 && a <= AR_PIC4 && PICS_Busy())) {
		answer(false);
		return;
	}
	answer(op == OP_WRITE ? write_area(a, off, in + PL_HEAD, n) : !n && commit(a, off));
}
