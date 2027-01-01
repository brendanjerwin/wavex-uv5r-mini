/* WaveX Mini / wavexradio.com: the browser emulator (wavexradio.com/uv5rmini/try). The firmware's own screens, apps and UI
 * code (src/wavex) on the PC harness's stand-ins for the radio (tests/host/ui_host.c), built for WebAssembly. No RF:
 * "transmit" and "receive" are simulated. The harness's checks and screenshots are built in but never run. */
#include <stdlib.h>
#define getenv(x) ((char *)0)           /* no environment in the browser (SPI1_Ok asks for UI_NO_DMA) */
#define main ui_host_main
#include "../host/ui_host.c"
#undef main

#define EXPORT(n) __attribute__((export_name(n)))

static uint32_t s_acc, s_bg;
static uint8_t s_seen_n;
static int s_sig_dbm = -130, s_sig_side;
static void scan_step(void);
static uint32_t s_boot_until;               /* (web) the start-up screen is up until then */

EXPORT("fb") void *web_fb(void) { return lcd; }

EXPORT("start") void web_start(void)
{
	reset();
	gfx_init();
	gOwn.tx_range = m_range = TXRANGE_HAM;     /* the demo: Ham + GMRS, as a public build starts */
	gOwn.range_set = 1;
	m_state = TXR_IDLE;
	memset(uq_tm, 0xFF, sizeof uq_tm);        /* (web) the Time machine's area and the apps' keep: blank, as a new radio */
	memset(uq_keep, 0xFF, sizeof uq_keep);                       /* TEXT idle: the Decoder may take the modem */
	{                                         /* a blank zone area with three zones, as a user might have made them */
		static const uint16_t LOCAL[] = { 0, 1, 5, 200, 201 }, GMRS[] = { 2, 3, 7, 78, 79 }, NOAA[] = { 4 };
		memset(uz_zone, 0xFF, sizeof uz_zone);
		memset(uz_log, 0xFF, sizeof uz_log);
		memset(uz_img, 0xFF, sizeof uz_img);
		ZN_Check();
		uz_zone_make("LOCAL", LOCAL, 5);
		uz_zone_make("GMRS", GMRS, 5);
		uz_zone_make("NOAA", NOAA, 1);
	}
	/* Text: a made-up call sign, receipts asked and On, quick texts and a short conversation with radio 1D */
	strcpy(gTxr.call, "N0CALL");
	gTxr.asked = gTxr.receipts = true;
	gTxr.id = 0x57;
	{
		static const char *Q[] = { "On my way", "Copy that", "QRT for now", "Meet at the trailhead", "Call me on 146.520" };
		for (unsigned i = 0; i < sizeof Q / sizeof Q[0]; i++)
			strcpy(gTxr.quick[i], Q[i]);
	}
	m_n = 0;
	msg(false, 0x1D, TXM_HEARD, 0, "MEET AT THE TRAILHEAD AT 5:30, BRING WATER");
	msg(true, 0x57, TXM_DELIVERED, 1, "ON MY WAY");
	m_msg[0].ms = now_ms; m_msg[1].ms = now_ms;
	s_seen_n = m_n;
	m_fm_khz = 99500; m_fm_pre[0] = 90100; m_fm_pre[1] = 99500; m_fm_pre[3] = 107900;   /* made-up stations */
	UI_Boot();                                /* the start-up screen for 0.9 s, as app.c, then home */
	s_boot_until = now_ms + 900u;
}

/* the radio's main loop for ms: its 10 ms background work, a redraw every 100 ms (as on the radio) */
EXPORT("tick") void web_tick(int ms)
{
	if (ms > 500)
		ms = 500;
	for (; ms > 0; ms -= 10) {
		now_ms += 10;
		if (s_boot_until) {
			if (now_ms < s_boot_until)
				continue;
			s_boot_until = 0;
			UI_Go(SCR_MAIN);
			UI_Draw(true);
		}
		APPS2_Background();                     /* (web) as app.c every 10 ms: Recent hears what opens the squelch */
		APPS3_Background();
		scan_step();
		if (!APPS2_HoldsRadio() && !s_scan)        /* (web) the receiver on the side heard, as the radio's loop tunes it */
			m_tuned = gSide[gListen].t.rx;
		r_open = s_scan ? s_scan_paused : s_sig_dbm > -125 && gListen == s_sig_side;
		r_dbm = r_open ? s_sig_dbm : -130;
		if (m_n != s_seen_n) {                /* a text just sent: "Sending..." from now */
			if (m_n > s_seen_n && m_msg[m_n - 1].mine && m_msg[m_n - 1].st == TXM_SENDING)
				m_msg[m_n - 1].ms = now_ms;
			s_seen_n = m_n;
		}
		if (m_n && m_msg[m_n - 1].mine && m_msg[m_n - 1].st == TXM_SENDING && now_ms - m_msg[m_n - 1].ms >= 2000u)
			m_msg[m_n - 1].st = TXM_DELIVERED;
		if (UI_Now() == SCR_LIGHT)               /* the strobe and SOS steps, every 10 ms as the radio's loop */
			APPS_Tick(SCR_LIGHT);
		if ((s_acc += 10) >= 100) {
			s_acc = 0;
			UI_Tick();
		}
	}
	(void)s_bg;
}

/* a key as the radio's main loop takes it (app.c key_event): the side key, the flashlight key and, on home, * and # do what
 * Settings > Keys says (keys.c), pressed or held; * held unlocks; the rest go to the screens */
#include "wavex/ext.h"
static uint8_t key_fn(int k, bool lng)
{
	return k == KEY_EQUALS ? KEYS_Fn(lng ? KEYF_SIDE_HOLD : KEYF_SIDE) : k == KEY_LAMP ? KEYS_Fn(lng ? KEYF_LAMP_HOLD : KEYF_LAMP)
	       : k == KEY_STAR ? KEYS_Fn(lng ? KEYF_STAR_HOLD : KEYF_STAR) : k == KEY_HASH ? KEYS_Fn(lng ? KEYF_HASH_HOLD : KEYF_HASH)
	       : KF_NONE;
}
EXPORT("key") void web_key(int k, int lng)
{
	uint8_t fn;
	if (s_boot_until || k < 0 || k > 20)
		return;
	fn = key_fn(k, lng != 0);
	if (UI_Now() == SCR_KEYTEST || (SIMPLE_On() && k != KEY_LAMP && k != KEY_EQUALS))
		UI_Key((uint8_t)k, lng != 0, false);
	else if (SIMPLE_On()) {
		if (k == KEY_LAMP)
			IO_Lamp(!IO_LampIsOn());
	} else if (gLocked && k == KEY_STAR && lng) {
		APP_SetLocked(false);
		UI_Note("Keys unlocked", C_ORANGE);
	} else if (gLocked && fn != KF_LAMP && fn != KF_LOCK)
		UI_Note("Locked: hold *", C_ORANGE);
	else if (k == KEY_LAMP || k == KEY_EQUALS || gLocked || ((k == KEY_STAR || k == KEY_HASH) && UI_Now() == SCR_MAIN && !gEntryN))
		KEYS_Do(fn);
	else
		UI_Key((uint8_t)k, lng != 0, false);
	UI_Draw(false);
}
EXPORT("lamp") int web_lamp(void) { return IO_LampIsOn(); }

/* PTT: the screen shows the side transmitting (nothing is sent: there is no radio) */
EXPORT("ptt") void web_ptt(int down, int side) { r_tx = down != 0; r_txside = (uint8_t)(side ? 1 : 0); }
static uint32_t s_sig_f;                     /* the pretend station's frequency: the side's when it was turned on */
EXPORT("signal") void web_signal(int dbm, int side) { s_sig_dbm = dbm; s_sig_side = side; s_sig_f = gSide[side & 1].t.rx; }

/* (web) the scanner: the harness has no real one, so step as the radio does: the channels (every 60 ms) or the VFO's
 * band in its step (every 30 ms), and stop on the pretend station for 5 s, then go on */
static int s_scan_i = -1;
static uint32_t s_scan_t, s_scan_hold;
static void scan_step(void)
{
	if (!s_scan) { s_scan_i = -1; s_scan_paused = false; return; }
	const WxSide *d = &gSide[gActive];
	bool ch = d->mode == MODE_CH;
	if (s_scan_i < 0) { s_scan_i = 0; s_scan_f = ch ? CH[0].rx : d->t.rx; s_scan_t = now_ms; }
	bool heard = s_sig_dbm > -125 && s_scan_f == s_sig_f, go = false;
	if (s_scan_paused) {
		if (!heard || now_ms - s_scan_hold >= 5000u) { s_scan_paused = false; go = true; }   /* 5 s, then on */
		else return;
	} else if (heard) { s_scan_paused = true; s_scan_hold = now_ms; return; }
	if (!go && now_ms - s_scan_t < (ch ? 60u : 12u))
		return;
	s_scan_t = now_ms;
	if (ch) {
		s_scan_i = (s_scan_i + 1) % CH_N;
		s_scan_f = CH[s_scan_i].rx;
	} else {
		uint32_t lo = d->t.rx >= 40000000u ? 43000000u : 14400000u, hi = lo == 43000000u ? 45000000u : 14800000u;
		uint32_t st = 500u;                      /* 5 kHz steps (10 Hz units), on the grid of the frequency it started on */
		uint32_t lo_al = d->t.rx - ((d->t.rx - lo) / st) * st;
		s_scan_f = s_scan_f + st >= hi || s_scan_f < lo ? lo_al : s_scan_f + st;
	}
}
EXPORT("hz") unsigned web_hz(void) { return gSide[r_tx ? r_txside : gActive].t.rx * 10u; }
EXPORT("tx") int web_tx(void) { return r_tx; }
EXPORT("rx") int web_rx(void) { return r_open ? r_dbm : 0; }
EXPORT("screen") int web_screen(void) { return (int)UI_Now(); }
EXPORT("open") void web_open(int s) { if (s_boot_until) { s_boot_until = 0; } if (s != SCR_SCAN && s_scan) SCAN_Stop();  /* (web) a shortcut away from the Scanner: as EXIT, the scan stops */ if (s < 0) UI_Go(SCR_MAIN); else if (s < SCR_COUNT) UI_Open((Screen_t)s); UI_Draw(true); }
EXPORT("now") unsigned web_now(void) { return now_ms; }

/* ------------------------------------------------------------------------------------------- the CPS's Studio (0.2.0, web/cps)
 * The page puts a gX record or a 128 x 128 picture in x_buf and asks for it: the same code as in the radio draws the look.
 * x_tile: an app's tile as the grid has it (icons and colours are ui.c's), for the page's list of apps. */
#include "wavex/look.h"
static uint8_t s_xbuf[0x8000];
EXPORT("x_buf") void *web_xbuf(void) { return s_xbuf; }
EXPORT("x_set") void web_xset(void)
{
	memcpy(&gX, s_xbuf, sizeof gX);
	LOOK_Apply();
	UI_GridSet();
	if (!s_boot_until)
		UI_Draw(true);
}
EXPORT("x_picture") void web_xpicture(int on)
{
	h_pic_on = on != 0;
	if (on)
		memcpy(h_pic, s_xbuf, sizeof h_pic);
	LOOK_Apply();
	if (!s_boot_until)
		UI_Draw(true);
}
EXPORT("x_boot") void web_xboot(int ms) { UI_Boot(); s_boot_until = now_ms + (uint32_t)ms; }
/* what side A shows: a channel or frequency of the page's own (10 Hz units; the name in x_buf, "": the VFO) */
EXPORT("x_side") void web_xside(unsigned rx, unsigned tx, int ch, int rx_tone, int tx_tone, int low, int narrow)
{
	WxSide *d = &gSide[0];
	d->t.rx = rx; d->t.tx = tx; d->t.rx_tone = (uint16_t)rx_tone; d->t.tx_tone = (uint16_t)tx_tone;
	d->t.power = low != 0; d->t.narrow = narrow != 0; d->t.am = rx < 13600000u && rx >= 10800000u;
	d->rx_only = !tx;
	d->ch = (uint16_t)ch;
	d->mode = MODE_CH;
	s_xbuf[12] = 0;
	strcpy(d->name, (const char *)s_xbuf);
	UI_Draw(true);
}
EXPORT("x_tile") void web_xtile(int icon, int col, int size, int under)
{
	uint16_t *p = (uint16_t *)s_xbuf;
	gfx_raw(true);
	gfx_clip_all();
	gfx_fill(0, 0, size, size, (uint16_t)under);
	gfx_tile((uint8_t)icon, 0, 0, size, size * 18 / 30, (uint16_t)col);
	gfx_raw(false);
	for (int y = 0; y < size; y++)
		for (int x = 0; x < size; x++)
			p[y * size + x] = gfx_get(x, y);
	UI_Draw(true);
}
