/* WaveX Mini / wavexradio.com: drawing. Our own code, on Open UV-5R Mini's ST7735S and SPI1 drivers.
 *
 * The screens draw into a frame in RAM (128 x 128 RGB565, 32 KB, in the free RAM2 region), never on the panel.
 * gfx_present() then sends only the 8 x 8 tiles that changed since the last time (each tile's hash is kept), as
 * stock's own driver does through SPI1's DMA, straight from the frame; or pixel by pixel through ST7735S_PushPixel
 * when SPI1 isn't in use (its self-test failed: the bit-banged path). Nothing is ever drawn twice on the panel, so
 * nothing flickers; a screen can simply be drawn again from scratch whenever something on it may have changed.
 *
 * Pixels are kept in the order the panel takes them (high byte first), so a row can go out as it is.
 * Edges are anti-aliased: corners from a coverage table (assets.c), text and icons with 16 levels of coverage. */
#include "wavex/wx.h"
#include "driver/spi1.h"
#include "driver/st7735s.h"

#define W 128
#define H 128
#define TW (W / 8)
#define TH (H / 8)

/* where the frame is (system.ld): low RAM, or the FM radio's RAM while Bluetooth has the low RAM (gfx_frame) */
#ifdef __PI32V2__
extern uint16_t __frame_low[], __frame2[];
#else
static uint16_t __frame_low[W * H], __frame2[W * H];
#endif
static uint16_t *s_fb = __frame_low;
static uint32_t s_hash[TW * TH];
static bool     s_all = true;
static int      s_cx0, s_cy0, s_cx1 = W, s_cy1 = H;     /* the clip box */
static int      s_ox;                                    /* an x offset for every draw (slides) */

void (*gGfxIdle)(void);              /* (1.0.6) called every now and then while a screen is drawn and sent: what can't wait for it */
static void idle(void) { if (gGfxIdle) gGfxIdle(); }

static inline uint16_t sw(uint16_t v) { return (uint16_t)(v << 8 | v >> 8); }

/* colour c laid over `under` with coverage a (0-15): each channel moves from under's value towards c's by a / 15
 * (17 / 256 stands for 1 / 15) */
static uint16_t over(uint16_t c, uint16_t under, unsigned a)
{
	int ur = under >> 11, ug = (under >> 5) & 63, ub = under & 31;
	int dr = (int)(c >> 11) - ur, dg = (int)((c >> 5) & 63) - ug, db = (int)(c & 31) - ub;
	int k = (int)a * 17;

	ur += (dr * k + 128) >> 8;
	ug += (dg * k + 128) >> 8;
	ub += (db * k + 128) >> 8;
	return (uint16_t)(ur << 11 | ug << 5 | ub);
}

/* (0.2.0) the theme (look.c): the screens draw with the C_* colours, and here, on the way into the frame, the ones a theme
 * may change become the theme's. A pixel's colour is nearly always the last one's, so that is looked at first. */
static uint16_t s_from[GFX_TH_N], s_to[GFX_TH_N];
static uint8_t  s_th_n;
static bool     s_raw;
static uint16_t s_last_c, s_last_v;

void gfx_theme(const uint16_t *from, const uint16_t *to, unsigned n)
{
	s_th_n = (uint8_t)(n > GFX_TH_N ? GFX_TH_N : n);
	for (unsigned i = 0; i < s_th_n; i++) {
		s_from[i] = from[i];
		s_to[i] = to[i];
	}
	s_last_c = s_last_v = 0xF81Fu;
}

bool gfx_raw(bool on)                      /* on: colours as given (QR codes, pictures); returns what it was */
{
	bool was = s_raw;
	s_raw = on;
	return was;
}

static uint16_t th_find(uint16_t c)
{
	s_last_c = s_last_v = c;
	for (unsigned i = 0; i < s_th_n; i++)
		if (s_from[i] == c)
			s_last_v = s_to[i];
	return s_last_v;
}

static inline uint16_t th(uint16_t c)
{
	if (!s_th_n || s_raw)
		return c;
	return c == s_last_c ? s_last_v : th_find(c);
}

/* a parts of `of` of colour f, the rest b: for working out colours (not for every pixel) */
uint16_t gfx_mix(uint16_t f, uint16_t b, unsigned a, unsigned of)
{
	int part[3], i;
	if (!of || a >= of)
		return f;
	f = th(f);
	b = th(b);
	for (i = 0; i < 3; i++) {
		static const uint8_t SH[3] = { 11, 5, 0 }, MASK[3] = { 31, 63, 31 };
		int fv = (f >> SH[i]) & MASK[i], bv = (b >> SH[i]) & MASK[i];
		part[i] = bv + ((fv - bv) * (int)a + (int)of / 2) / (int)of;
	}
	return (uint16_t)(part[0] << 11 | part[1] << 5 | part[2]);
}

/* one pixel of colour c (as the screens give it) at coverage a (0-15), inside the clip box only */
static inline void put(int x, int y, uint16_t c, unsigned a)
{
	uint16_t *p;
	if (!a || x < s_cx0 || x >= s_cx1 || y < s_cy0 || y >= s_cy1)
		return;
	p = &s_fb[y * W + x];
	c = th(c);
	*p = sw(a >= 15 ? c : over(c, sw(*p), a));
}

uint16_t gfx_get(int x, int y)
{
	x += s_ox;
	if (x < 0 || x >= W || y < 0 || y >= H)
		return 0;
	return sw(s_fb[y * W + x]);
}

/* ------------------------------------------------------------------------------------------- the frame */
void gfx_init(void)
{
	for (int i = 0; i < W * H; i++)
		s_fb[i] = 0;
	s_all = true;
}

void gfx_invalidate(void) { s_all = true; }

/* (0.2.0) the frame moved to the FM radio's RAM (bt: Bluetooth is about to start; the FM radio is off) or back (it has
 * stopped). What was drawn moves with it, so nothing blinks. */
void gfx_frame(bool bt)
{
	uint16_t *to = bt ? __frame2 : __frame_low;

	if (to == s_fb)
		return;
	for (int i = 0; i < W * H; i++)
		to[i] = s_fb[i];
	s_fb = to;
}

const uint16_t *gfx_pixels(void) { return s_fb; }

/* a row of ready pixels (high byte first) straight into the frame: the power-on picture */
void gfx_row(int y, const uint16_t *px)
{
	if (y >= 0 && y < H)
		for (int i = 0; i < W; i++)
			s_fb[y * W + i] = px[i];
}

void gfx_clip(int x, int y, int w, int h)
{
	x += s_ox;
	s_cx0 = x < 0 ? 0 : x;
	s_cy0 = y < 0 ? 0 : y;
	s_cx1 = x + w > W ? W : x + w;
	s_cy1 = y + h > H ? H : y + h;
}

void gfx_clip_all(void)
{
	s_cx0 = s_cy0 = 0;
	s_cx1 = W;
	s_cy1 = H;
}

void gfx_origin(int dx) { s_ox = dx; }

static uint32_t tile_hash(int tx, int ty)
{
	const uint16_t *p = &s_fb[ty * 8 * W + tx * 8];
	uint32_t h = 2166136261u;
	for (int r = 0; r < 8; r++, p += W)
		for (int c = 0; c < 8; c++)
			h = (h ^ p[c]) * 16777619u;
	return h;
}

static void send_rect(int x, int y, int w, int h)
{
	ST7735S_SetWindow((uint8_t)x, (uint8_t)y, (uint8_t)w, (uint8_t)h);
	if (SPI1_Ok()) {
		if (w == W)
			SPI1_Send((const uint8_t *)&s_fb[y * W], (uint32_t)w * h * 2u);
		else
			for (int r = 0; r < h; r++)
				SPI1_Send((const uint8_t *)&s_fb[(y + r) * W + x], (uint32_t)w * 2u);
	} else {
		for (int r = 0; r < h; r++)
			for (int c = 0; c < w; c++)
				ST7735S_PushPixel(sw(s_fb[(y + r) * W + x + c]));
	}
	ST7735S_End();
}

/* Send the tiles that changed: in each row of tiles the span from the first changed tile to the last, rows with the
 * same span sent together. Returns the number of pixels sent. */
uint32_t gfx_present(void)
{
	int run_y = -1, run_x0 = 0, run_x1 = 0;
	uint32_t sent = 0;

	for (int ty = 0; ty <= TH; ty++) {
		int x0 = TW, x1 = -1;
		idle();
		if (ty < TH)
			for (int tx = 0; tx < TW; tx++) {
				uint32_t h = tile_hash(tx, ty);
				if (h != s_hash[ty * TW + tx] || s_all) {
					s_hash[ty * TW + tx] = h;
					if (tx < x0)
						x0 = tx;
					x1 = tx;
				}
			}
		if (run_y >= 0 && (x1 < 0 || x0 != run_x0 || x1 != run_x1)) {
			int w = (run_x1 - run_x0 + 1) * 8, h = (ty - run_y) * 8;
			send_rect(run_x0 * 8, run_y * 8, w, h);
			sent += (uint32_t)(w * h);
			run_y = -1;
		}
		if (x1 >= 0 && run_y < 0) {
			run_y = ty;
			run_x0 = x0;
			run_x1 = x1;
		}
	}
	s_all = false;
	return sent;
}

/* ------------------------------------------------------------------------------------------- shapes */
void gfx_fill(int x, int y, int w, int h, uint16_t c)
{
	uint16_t v = sw(th(c));
	int left = x + s_ox, top = y, right = left + w, bottom = y + h;

	idle();

	if (left < s_cx0) left = s_cx0;
	if (top < s_cy0) top = s_cy0;
	if (right > s_cx1) right = s_cx1;
	if (bottom > s_cy1) bottom = s_cy1;
	for (int row = top; row < bottom; row++) {
		uint16_t *p = &s_fb[row * W];
		for (int col = left; col < right; col++)
			p[col] = v;
	}
}

/* c over what is there, a of 15 */
void gfx_blend(int x, int y, int w, int h, uint16_t c, unsigned a)
{
	x += s_ox;
	for (int r = y; r < y + h; r++)
		for (int i = x; i < x + w; i++)
			put(i, r, c, a);
}

/* top to bottom from one colour to another */
void gfx_vgrad(int x, int y, int w, int h, uint16_t top, uint16_t bottom)
{
	for (int r = 0; r < h; r++)
		gfx_fill(x, y + r, w, 1, gfx_mix(bottom, top, (unsigned)r, (unsigned)(h > 1 ? h - 1 : 1)));
}

/* left to right */
void gfx_hgrad(int x, int y, int w, int h, uint16_t left, uint16_t right)
{
	for (int i = 0; i < w; i++)
		gfx_fill(x + i, y, 1, h, gfx_mix(right, left, (unsigned)i, (unsigned)(w > 1 ? w - 1 : 1)));
}

static const uint8_t *corner(int r)
{
	return wx_corner + wx_corner_off[r - 1];
}

/* a rounded box, radius r (0-16), anti-aliased corners */
void gfx_rrect(int x, int y, int w, int h, int r, uint16_t c)
{
	const uint8_t *k;

	if (r > w / 2) r = w / 2;
	if (r > h / 2) r = h / 2;
	if (r > 16) r = 16;
	if (r <= 0) {
		gfx_fill(x, y, w, h, c);
		return;
	}
	gfx_fill(x, y + r, w, h - 2 * r, c);
	gfx_fill(x + r, y, w - 2 * r, r, c);
	gfx_fill(x + r, y + h - r, w - 2 * r, r, c);
	k = corner(r);
	x += s_ox;
	for (int j = 0; j < r; j++)
		for (int i = 0; i < r; i++) {
			unsigned a = k[j * r + i];
			put(x + i, y + j, c, a);
			put(x + w - 1 - i, y + j, c, a);
			put(x + i, y + h - 1 - j, c, a);
			put(x + w - 1 - i, y + h - 1 - j, c, a);
		}
}

/* an outline t pixels thick round a rounded box (r: the outside radius) */
void gfx_rframe(int x, int y, int w, int h, int r, int t, uint16_t c)
{
	int ri = r - t;
	const uint8_t *ko, *ki;

	if (r > 16) r = 16;
	if (r < 1) r = 1;
	gfx_fill(x + r, y, w - 2 * r, t, c);
	gfx_fill(x + r, y + h - t, w - 2 * r, t, c);
	gfx_fill(x, y + r, t, h - 2 * r, c);
	gfx_fill(x + w - t, y + r, t, h - 2 * r, c);
	ko = corner(r);
	ki = ri > 0 ? corner(ri) : 0;
	x += s_ox;
	for (int j = 0; j < r; j++)
		for (int i = 0; i < r; i++) {
			int a = ko[j * r + i];
			int ii = i - t, jj = j - t;                  /* in the inner corner's box */
			if (ii >= 0 && jj >= 0) {
				if (ki && ii < ri && jj < ri)
					a -= ki[jj * ri + ii];
				else if (!ki || ii >= ri || jj >= ri)
					a = 0;
			}
			if (a <= 0)
				continue;
			put(x + i, y + j, c, (unsigned)a);
			put(x + w - 1 - i, y + j, c, (unsigned)a);
			put(x + i, y + h - 1 - j, c, (unsigned)a);
			put(x + w - 1 - i, y + h - 1 - j, c, (unsigned)a);
		}
}

static uint32_t isqrt(uint32_t v)
{
	uint32_t r = 0, b = 1u << 30;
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
	return r;
}

/* a disc, centre and radius in 1/16 pixel */
void gfx_disc16(int cx, int cy, int r, uint16_t c)
{
	int x0 = (cx - r) >> 4, x1 = (cx + r + 15) >> 4, y0 = (cy - r) >> 4, y1 = (cy + r + 15) >> 4;
	for (int y = y0; y <= y1; y++)
		for (int x = x0; x <= x1; x++) {
			int dx = x * 16 + 8 - cx, dy = y * 16 + 8 - cy;
			int d = (int)isqrt((uint32_t)(dx * dx + dy * dy));
			int a = r - d + 8;                      /* 1/16 pixel of the edge's 1-pixel ramp */
			if (a > 0)
				put(x + s_ox, y, c, a >= 16 ? 15u : (unsigned)a * 15u / 16u);
		}
}

/* a line w/16 pixels wide with round ends, ends in 1/16 pixel */
void gfx_line16(int x0, int y0, int x1, int y1, int w, uint16_t c)
{
	int minx = (x0 < x1 ? x0 : x1) - w, maxx = (x0 > x1 ? x0 : x1) + w;
	int miny = (y0 < y1 ? y0 : y1) - w, maxy = (y0 > y1 ? y0 : y1) + w;
	int dx = x1 - x0, dy = y1 - y0;
	int len2 = dx * dx + dy * dy;

	for (int y = miny >> 4; y <= (maxy + 15) >> 4; y++)
		for (int x = minx >> 4; x <= (maxx + 15) >> 4; x++) {
			int px = x * 16 + 8 - x0, py = y * 16 + 8 - y0;
			int t = len2 ? (px * dx + py * dy) : 0;
			int ex, ey, d, a;
			if (t <= 0 || !len2) {
				ex = px;
				ey = py;
			} else if (t >= len2) {
				ex = px - dx;
				ey = py - dy;
			} else {
				/* the distance from the line: |cross| / len */
				int cr = px * dy - py * dx;
				d = (int)((cr < 0 ? -(int64_t)cr : (int64_t)cr) / (int64_t)isqrt((uint32_t)len2));
				goto have;
			}
			d = (int)isqrt((uint32_t)(ex * ex + ey * ey));
have:
			a = w / 2 - d + 8;
			if (a > 0)
				put(x + s_ox, y, c, a >= 16 ? 15u : (unsigned)a * 15u / 16u);
		}
}

/* an angle 0-1023 for a full turn, 0 = east, growing clockwise (screen y down) */
static int angle1k(int dx, int dy)
{
	int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
	int a;                                     /* 0-128 for 0-45 degrees: atan(t) ~ t * (pi/4 + 0.273 (1 - t)) */
	if (!ax && !ay)
		return 0;
	if (ax >= ay) {
		int t = ay * 256 / ax;                     /* 0-256 */
		a = (t * (201 + 70 * (256 - t) / 256)) / 512;    /* in 1/1024 turns: 45 deg = 128 */
	} else {
		int t = ax * 256 / ay;
		a = 256 - (t * (201 + 70 * (256 - t) / 256)) / 512;
	}
	if (dx < 0)
		a = 512 - a;
	if (dy < 0)
		a = 1024 - a;
	return a & 1023;
}

/* an arc round (cx, cy) in 1/16 pixel, radius r and width w in 1/16 pixel, from angle a0 to a1 (0-1023, clockwise) */
void gfx_arc16(int cx, int cy, int r, int w, int a0, int a1, uint16_t c)
{
	int R = r + w;
	for (int y = (cy - R) >> 4; y <= (cy + R + 15) >> 4; y++)
		for (int x = (cx - R) >> 4; x <= (cx + R + 15) >> 4; x++) {
			int dx = x * 16 + 8 - cx, dy = y * 16 + 8 - cy;
			int d = (int)isqrt((uint32_t)(dx * dx + dy * dy));
			int e = d - r;
			int a = w / 2 - (e < 0 ? -e : e) + 8;
			int an;
			if (a <= 0)
				continue;
			an = angle1k(dx, dy);
			if (a0 <= a1 ? (an < a0 || an > a1) : (an < a0 && an > a1))
				continue;
			put(x + s_ox, y, c, a >= 16 ? 15u : (unsigned)a * 15u / 16u);
		}
}

/* ------------------------------------------------------------------------------------------- masks: icons, glyphs */
static void mask(const uint8_t *bits, int x, int y, int w, int h, uint16_t c)
{
	int n = 0;
	for (int j = 0; j < h; j++)
		for (int i = 0; i < w; i++, n++) {
			unsigned a = n & 1 ? bits[n >> 1] & 15u : bits[n >> 1] >> 4;
			if (a)
				put(x + i, y + j, c, a);
		}
}

#ifdef WX_HOST_TEXT_CHECK
void wx_host_icon_missing(uint8_t id, uint8_t size);   /* the PC screens (tests/host/ui_host.c): no such size drawn */
#endif
bool gfx_icon(uint8_t id, uint8_t size, int x, int y, uint16_t c)
{
	for (unsigned i = 0; i < WX_ICONS_N; i++)
		if (wx_icons[i].id == id && wx_icons[i].size == size) {
			mask(wx_icon_bits + wx_icons[i].off, x + s_ox, y, size, size, c);
			return true;
		}
#ifdef WX_HOST_TEXT_CHECK
	wx_host_icon_missing(id, size);
#endif
	return false;
}

/* an iOS app icon: a rounded tile of colour bg and the white glyph in its middle */
void gfx_tile(uint8_t id, int x, int y, int size, int glyph, uint16_t bg)
{
	int r = size * 9 / 40;                    /* iOS: about 22 % */
	gfx_rrect(x, y, size, size, r < 2 ? 2 : r, bg);
	gfx_icon(id, (uint8_t)glyph, x + (size - glyph) / 2, y + (size - glyph) / 2, C_WHITE);
}

/* a round one (the dock) */
void gfx_round_tile(uint8_t id, int x, int y, int size, int glyph, uint16_t bg)
{
	gfx_rrect(x, y, size, size, size / 2, bg);
	gfx_icon(id, (uint8_t)glyph, x + (size - glyph) / 2, y + (size - glyph) / 2, C_WHITE);
}

void gfx_image(const WxImage *im, int x, int y)
{
	int n = 0;
	x += s_ox;
	for (unsigned k = 0; k < im->nruns; k++) {
		int run = im->runs[2 * k];
		uint16_t c = im->pal[im->runs[2 * k + 1]];     /* (0: see-through) */
		for (int i = 0; i < run; i++, n++)
			if (c)
				put(x + n % im->w, y + n / im->w, c, 15);
	}
}

/* ------------------------------------------------------------------------------------------- text */
static const WxGlyph *glyph(const WxFont *f, uint8_t ch)
{
	unsigned i = (unsigned)ch - f->first;
	return i < f->count ? &f->g[i] : 0;
}

static int kern(const WxFont *f, uint8_t a, uint8_t b)
{
	uint16_t key = (uint16_t)(a << 8 | b);
	int lo = 0, hi = f->nk - 1;
	while (lo <= hi) {
		int m = (lo + hi) / 2;
		if (f->kp[m] == key)
			return f->kv[m];
		if (f->kp[m] < key)
			lo = m + 1;
		else
			hi = m - 1;
	}
	return 0;
}

static int advance(const WxFont *f, const WxGlyph *g, uint8_t ch)
{
	if (g && g->adv)
		return g->adv;
	return ch == ' ' ? f->num / 2 + 1 : 0;       /* a font without a space glyph */
}

int gfx_text_w(const WxFont *f, const char *s)
{
	int w = 0;
	uint8_t prev = 0;
	for (; *s; s++) {
		uint8_t ch = (uint8_t)*s;
		if (prev && f->nk)
			w += kern(f, prev, ch);
		w += advance(f, glyph(f, ch), ch);
		prev = ch;
	}
	return w;
}

/* text with its baseline at y; returns the x after it */
#ifdef WX_HOST_TEXT_CHECK
void wx_host_text_off(const char *s, int x0, int x1, int y);   /* the PC screens (tests/host/ui_host.c): off the screen */
/* (0.2) every text's inked box, and whether the clip box cut it: the PC screens check overlaps and cut-off text */
void wx_host_text_box(const char *s, int x0, int y0, int x1, int y1, bool cut);
#endif

int gfx_text(const WxFont *f, int x, int y, const char *s, uint16_t c)
{
	uint8_t prev = 0;
#ifdef WX_HOST_TEXT_CHECK
	int x0 = x, bx0 = 9999, by0 = 9999, bx1 = -9999, by1 = -9999;
	const char *s0 = s;
#endif
	idle();
	for (; *s; s++) {
		uint8_t ch = (uint8_t)*s;
		const WxGlyph *g = glyph(f, ch);
		if (prev && f->nk)
			x += kern(f, prev, ch);
		if (g && g->w) {
			mask(f->bits + g->off, x + g->x + s_ox, y + g->y, g->w, g->h, c);
#ifdef WX_HOST_TEXT_CHECK
			if (x + g->x + s_ox < bx0) bx0 = x + g->x + s_ox;
			if (y + g->y < by0) by0 = y + g->y;
			if (x + g->x + s_ox + g->w > bx1) bx1 = x + g->x + s_ox + g->w;
			if (y + g->y + g->h > by1) by1 = y + g->y + g->h;
#endif
		}
		x += advance(f, g, ch);
		prev = ch;
	}
#ifdef WX_HOST_TEXT_CHECK
	if (!s_ox && *s0 && (x0 < 0 || x > 129))
		wx_host_text_off(s0, x0, x, y);
	if (bx1 > bx0)
		wx_host_text_box(s0, bx0, by0, bx1, by1, bx0 < s_cx0 || by0 < s_cy0 || bx1 > s_cx1 || by1 > s_cy1);
#endif
	return x;
}

int gfx_text_r(const WxFont *f, int right, int y, const char *s, uint16_t c)
{
	int x = right - gfx_text_w(f, s);
	gfx_text(f, x, y, s, c);
	return x;
}

void gfx_text_c(const WxFont *f, int cx, int y, const char *s, uint16_t c)
{
	gfx_text(f, cx - gfx_text_w(f, s) / 2, y, s, c);
}

/* at most maxw wide: cut with an ellipsis */
int gfx_text_fit(const WxFont *f, int x, int y, int maxw, const char *s, uint16_t c)
{
	char b[40];
	int n = 0, ell;

	if (gfx_text_w(f, s) <= maxw)
		return gfx_text(f, x, y, s, c);
	ell = gfx_text_w(f, WX_ELL);
	for (; s[n] && n < (int)sizeof b - 2; n++) {
		b[n] = s[n];
		b[n + 1] = 0;
		if (gfx_text_w(f, b) + ell > maxw)
			break;
	}
	while (n > 0 && b[n - 1] == ' ')
		n--;
	b[n] = 0x7F;
	b[n + 1] = 0;
	return gfx_text(f, x, y, b, c);
}
