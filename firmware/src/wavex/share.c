/* WaveX Mini / wavexradio.com: SHARE. The shown side's channel or VFO as a QR code: a phone's camera opens
 * wavexradio.com/c with its values (the link's format: README, "SHARE"). Our own code (the encoder: qr.c).
 *
 * The code fills the screen, black on white with a light border, 3 or 4 pixels a module, centred; the side and its
 * frequency show at the top for a moment. UP / DOWN (or A/B) the other side; MENU what the code holds, the link
 * itself; EXIT back. Nothing is sent: the radio only shows the code. */
#include "wavex/uniq.h"
#include "wavex/qr.h"
#include "driver/keyboard.h"
#include "driver/system.h"
#include "radio/tones.h"

typedef struct {
	QrCode   qr;
	ShareCh  ch;
	char     url[SHARE_URL_MAX];
	uint8_t  side;
	bool     ok, info, label;
	uint32_t label_ms;
} Share;
static Share *s;

/* ------------------------------------------------------------------------------------------- the link */
static char *put(char *p, const char *t)
{
	while (*t)
		*p++ = *t++;
	*p = 0;
	return p;
}

static bool plain(char c)
{
	return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_'
	       || c == '~';
}

/* https://wavexradio.com/c#f=146.94&o=-0.6&t=100.0&r=100.0&w=n&n=RPT+146.940: the receive frequency (MHz, no trailing
 * zeros); the offset to the transmit frequency (MHz, "-" when below; none for simplex) or x=1 for receive only; the
 * sent tone t and the receive tone r (CTCSS in Hz, "100.0", or DCS "D023N" / "D023I"; none: left out); w=n narrow
 * (left out: wide); m=am AM; n the name, as a form field is coded (space "+", others than A-Z a-z 0-9 - . _ ~ as %XX).
 * After the #: a page reads it in the phone, nothing of it goes to the server. 106 bytes at most (the code's
 * capacity): the name is cut to fit. */
int SHARE_Url(char *out, const ShareCh *c)
{
	char b[16], *p = out;
	int n;

	p = put(p, "https://wavexradio.com/c#f=");
	p = put(p, UQ_Mhz(b, c->rx));
	if (!c->tx)
		p = put(p, "&x=1");
	else if (c->tx != c->rx) {
		p = put(p, c->tx > c->rx ? "&o=" : "&o=-");
		p = put(p, UQ_Mhz(b, c->tx > c->rx ? c->tx - c->rx : c->rx - c->tx));
	}
	if (TONE_Kind(c->tx_tone) != TONE_NONE) {
		p = put(p, "&t=");
		p = put(p, TONE_Format(b, c->tx_tone));
	}
	if (TONE_Kind(c->rx_tone) != TONE_NONE) {
		p = put(p, "&r=");
		p = put(p, TONE_Format(b, c->rx_tone));
	}
	if (c->narrow)
		p = put(p, "&w=n");
	if (c->am)
		p = put(p, "&m=am");
	for (n = 12; n > 0 && (!c->name[n - 1] || c->name[n - 1] == ' '); n--)
		;
	if (n && p - out + 4 <= 106) {
		p = put(p, "&n=");
		for (int i = 0; i < n && c->name[i]; i++) {
			char ch = c->name[i];
			if (p - out + (plain(ch) || ch == ' ' ? 1 : 3) > 106)
				break;
			if (plain(ch))
				*p++ = ch;
			else if (ch == ' ')
				*p++ = '+';
			else {
				*p++ = '%';
				*p++ = "0123456789ABCDEF"[(uint8_t)ch >> 4];
				*p++ = "0123456789ABCDEF"[(uint8_t)ch & 15u];
			}
		}
		*p = 0;
		if (p[-1] == '=')                         /* nothing of the name fitted */
			*(p -= 3) = 0;
	}
	return p - out <= 106 ? (int)(p - out) : 0;
}

/* what side s is set to: its channel, or its VFO (before Reverse / Talkaround, which are for the moment only) */
void SHARE_Of(ShareCh *c, uint8_t side)
{
	const WxSide *d = &gSide[side & 1u];
	Channel_t ch;

	for (unsigned i = 0; i < sizeof *c; i++)
		((uint8_t *)c)[i] = 0;
	if (d->mode == MODE_CH && CHANNEL_Load(d->ch, &ch)) {
		c->rx = ch.rx;
		c->tx = ch.tx;
		c->rx_tone = ch.rx_tone;
		c->tx_tone = ch.tx_tone;
		c->narrow = ch.narrow;
		wx_strcpy(c->name, ch.name, sizeof c->name);
	} else {
		c->rx = d->freq;
		c->tx = d->shift > 0 ? d->freq + d->offset : d->shift < 0 ? d->freq - d->offset : d->freq;
		if ((d->shift < 0 && d->offset >= d->freq) || (d->shift > 0 && d->freq + d->offset > 130000000u))
			c->tx = 0;
		c->rx_tone = d->rx_tone;
		c->tx_tone = d->tx_tone;
		c->narrow = d->narrow;
	}
	c->am = c->rx >= 10800000u && c->rx < 13600000u;
}

/* ------------------------------------------------------------------------------------------- the app */
static void make(void)
{
	int n;

	SHARE_Of(&s->ch, s->side);
	n = SHARE_Url(s->url, &s->ch);
	s->ok = n && QR_Encode(&s->qr, (const uint8_t *)s->url, (uint16_t)n, -1, QR_ECL_M);
	s->label_ms = SYSTEM_Ms();
	s->label = true;
}

static void sh_open(void)
{
	s = UQ_Mem(SCR_SHARE, sizeof *s, 0);
	s->side = gActive;
	s->info = false;
	make();
}

static bool sh_nobar(void) { return s && s->ok && !s->info; }

static void qr_draw(void)
{
	int n = s->qr.size, px = 128 / (n + 8), x0, y0;

	if (px < 3)
		px = 3;                                   /* version 5: a border of 2.8 modules */
	x0 = (128 - n * px) / 2;
	y0 = (128 - n * px + 1) / 2;
	bool was = gfx_raw(true);                     /* black on white whatever the theme */

	gfx_fill(0, 0, 128, 128, C_TEXT);
	for (int y = 0; y < n; y++)
		for (int x = 0; x < n; x++)
			if (QR_Dark(&s->qr, x, y))
				gfx_fill(x0 + x * px, y0 + y * px, px, px, C_BG);
	gfx_raw(was);
	if (s->label && SYSTEM_Ms() - s->label_ms < 1500u) {   /* which side, for a moment (then the border is clear) */
		char b[16];
		b[0] = s->side ? 'B' : 'A';
		b[1] = ' ';
		UQ_Freq7(b + 2, s->ch.rx);
		gfx_rrect(2, 1, gfx_text_w(&F_SMALLB, b) + 8, 11, 5, C_BLUE);
		gfx_text(&F_SMALLB, 6, 9, b, C_WHITE);
	} else
		s->label = false;
}

static void info_draw(void)
{
	char b[24], f[16];
	int x, y = 31;

	UI_Title("Share");
	gfx_rrect(3, y, 122, 76, 10, C_CARD);
	gfx_disc16(13 * 16, (y + 9) * 16, 6 * 16, s->side ? C_ORANGE : C_BLUE);
	gfx_text_c(&F_SMALLB, 13, y + 12, s->side ? "B" : "A", C_TEXT);
	if (gSide[s->side].mode == MODE_CH) {
		wx_dec(b, gSide[s->side].ch + 1u, 3);
		x = gfx_text(&F_BODYB, 23, y + 13, b, C_DIM) + 4;
		gfx_text_fit(&F_BODYB, x, y + 13, 118 - x, s->ch.name[0] ? s->ch.name : "Channel", C_TEXT);
	} else
		gfx_text(&F_BODYB, 23, y + 13, "VFO", C_TEXT);
	x = gfx_text(&F_TITLE, 9, y + 32, UQ_Freq7(f, s->ch.rx), C_TEXT);
	gfx_text(&F_SMALL, x + 3, y + 32, "MHz", C_DIM);
	/* the offset or simplex, the width; the tones */
	if (!s->ch.tx)
		wx_strcpy(b, "RX only", sizeof b);
	else if (s->ch.tx == s->ch.rx)
		wx_strcpy(b, "Simplex", sizeof b);
	else {
		b[0] = s->ch.tx > s->ch.rx ? '+' : '-';
		UQ_Mhz(b + 1, s->ch.tx > s->ch.rx ? s->ch.tx - s->ch.rx : s->ch.rx - s->ch.tx);
		wx_cat(b, " MHz");
	}
	wx_cat(b, s->ch.am ? "  AM" : s->ch.narrow ? "  Narrow" : "  Wide");
	gfx_text(&F_BODY, 9, y + 46, b, C_DIM);
	b[0] = 0;
	if (s->ch.tx_tone) {
		wx_cat(b, "tx ");
		TONE_Format(f, s->ch.tx_tone);
		wx_cat(b, f);
	}
	if (s->ch.rx_tone) {
		wx_cat(b, b[0] ? "  rx " : "rx ");
		TONE_Format(f, s->ch.rx_tone);
		wx_cat(b, f);
	}
	gfx_text(&F_BODY, 9, y + 58, b[0] ? b : "No tones", b[0] ? C_TEAL : C_DIM2);
	if (s->ok) {
		gfx_text(&F_TINY, 9, y + 70, "wavexradio.com/c", C_BLUE);
		wx_dec(b, s->qr.ver, 0);
		wx_cat(b, s->qr.ecl == QR_ECL_M ? "-M" : "-L");
		gfx_text_r(&F_TINY, 118, y + 70, b, C_DIM2);
	} else
		gfx_text(&F_TINY, 9, y + 70, "Too long for a code", C_ORANGE);
	gfx_text_c(&F_SMALL, 64, 116, "Scan it with a phone camera", C_DIM);
	UI_Hint(s->ok ? "MENU code   " WX_UP WX_DOWN " A/B   EXIT" : WX_UP WX_DOWN " A/B   EXIT back");
}

static void sh_draw(void)
{
	if (s->ok && !s->info)
		qr_draw();
	else
		info_draw();
}

static void sh_key(uint8_t k, bool lng, bool rpt)
{
	(void)lng;
	if (rpt)
		return;
	switch (k) {
	case KEY_UP:
	case KEY_DOWN:
	case KEY_AB:
		s->side ^= 1u;
		make();
		break;
	case KEY_MENU:
		if (s->ok)
			s->info = !s->info;
		break;
	case KEY_EXIT:
		if (s->info && s->ok)
			s->info = false;
		else
			UI_Back();
		break;
	default:
		break;
	}
}

static void sh_close(void) { s = 0; }

const UqApp UQ_SHARE = { SCR_SHARE, UQ_NOBAR, 250, sh_open, sh_close, sh_draw, sh_key, 0, sh_nobar, 0 };
