/* WaveX Mini / wavexradio.com: the radio's side of the phone link on a PC: src/wavex/phlink.c and prog.c with proglink.c, the
 * code the radio runs, their bytes on stdin/stdout instead of Bluetooth's serial service. Around them a made-up radio
 * (link_stubs.inc and here): two sides, a few channels, texts that go out and get their receipts. The page's tests put it
 * behind the page (tests/web/phone_page.cjs), link_cross.mjs talks to it directly.
 *
 *     phone_host IN.bin OUT.bin     (OUT.bin is written when stdin closes; exit 3: something outside was written)
 *     WX_TOUR=1: some texts are there already. WX_FAST=1: tries follow each other quicker. */
#include <poll.h>
#include "link_stubs.inc"
#include "wavex/phone.h"
#include "wavex/txp.h"
#include "wavex/txt.h"

/* ---- the bytes */
static uint8_t in[4096];
static unsigned in_n;
static bool hello;

static void pull(uint32_t ms)
{
	struct pollfd p = { 0, POLLIN, 0 };
	int n;
	if (in_n >= sizeof in || poll(&p, 1, (int)ms) <= 0)
		return;
	n = (int)read(0, in + in_n, sizeof in - in_n);
	if (n <= 0)
		finish();
	in_n += (unsigned)n;
}
static void taken(unsigned n)
{
	memmove(in, in + n, in_n - n);
	in_n -= n;
}
uint32_t PHONE_Room(void) { return 1024; }
bool PHONE_Out(const uint8_t *p, uint32_t n) { fwrite(p, 1, n, stdout); fflush(stdout); return true; }
bool PHONE_Hello(void) { bool h = hello; hello = false; return h; }
int PHONE_ProgReceive(uint8_t *b, int max, uint32_t ms)
{
	int n;
	if (!in_n)
		pull(ms);
	n = in_n < (unsigned)max ? (int)in_n : max;
	memcpy(b, in, (size_t)n);
	taken((unsigned)n);
	return n;
}
void PHONE_ProgSend(const uint8_t *p, uint32_t n) { PHONE_Out(p, n); }

/* no cable here */
void UART_Init(uint32_t b) { (void)b; }
void UART_FixedPinsOff(void) {}
uint32_t UART_RouteBits(int r) { (void)r; return 0; }
void UART_RouteSkip(int r, uint32_t m) { (void)r; (void)m; }
void UART_Send(const uint8_t *d, uint32_t n) { (void)d; (void)n; }
int UART_Receive(uint8_t *b, int max, uint32_t ms) { (void)b; (void)max; (void)ms; return 0; }
void FM_Stop(void) {}
const char *FM_Station(void) { return 0; }

/* ---- the radio */
static struct { const char *name; uint32_t rx, tx; } CH[] = {
	{ "SIMPLEX", 14652000, 14652000 }, { "GMRS 15", 46255000, 46255000 }, { "NOAA 1", 16255000, 0 }, { "LONGNAME 123", 44600000, 44600000 },
};
#define CHN (int)(sizeof CH / sizeof CH[0])
static bool rx_open;
static uint32_t tx_until;
static Screen_t scr = SCR_MAIN;
void APP_SideChanged(uint8_t s)
{
	WxSide *d = &gSide[s];
	if (d->mode == MODE_CH) {
		d->t.rx = CH[d->ch].rx;
		d->t.tx = CH[d->ch].tx;
		strcpy(d->name, CH[d->ch].name);
	} else {
		d->t.rx = d->t.tx = d->freq;
		d->name[0] = 0;
	}
	d->rx_only = !d->t.tx;
}
const char *UI_PhoneTune(uint8_t op, uint32_t v)
{
	WxSide *d = &gSide[gActive];
	switch (op) {
	case PHT_UP: case PHT_DOWN:
		if (d->mode == MODE_CH)
			d->ch = (uint16_t)((d->ch + (op == PHT_UP ? 1 : CHN - 1)) % CHN);
		else
			d->freq += op == PHT_UP ? 1250u : (uint32_t)-1250;
		break;
	case PHT_FREQ:
		if (v < 1800000u || v > 99999999u)
			return "Out of range";
		d->mode = MODE_VFO;
		d->freq = v;
		break;
	case PHT_SIDE: gActive ^= 1u; break;
	case PHT_CHANNEL:
		if (!v || v > (uint32_t)CHN)
			return "Empty channel";
		d->mode = MODE_CH;
		d->ch = (uint16_t)(v - 1u);
		break;
	default: d->mode ^= 1u; break;
	}
	APP_SideChanged(gActive);
	return 0;
}
bool WR_Open(void) { return rx_open; }
int WR_Dbm(void) { return rx_open ? -78 : -128; }
bool APP_Transmitting(void) { return (int32_t)(tx_until - SYSTEM_Ms()) > 0; }
bool SCAN_On(void) { return false; }
bool SIMPLE_On(void) { return getenv("WX_SIMPLE") != NULL; }
Screen_t UI_Now(void) { return scr; }
void UI_Go(Screen_t s) { scr = s; fprintf(stderr, "[go] %d\n", s); }

/* ---- texts */
static TxrMsg msg[TXR_MSGS];
static uint8_t msgs, unread;
static int out = -1;
static uint32_t out_ms, reply_ms;
static TxrMsg *add(bool mine, const char *t, uint8_t st)
{
	TxrMsg *m;
	if (msgs == TXR_MSGS) {
		memmove(msg, msg + 1, sizeof msg - sizeof msg[0]);
		msgs--;
		out--;
	}
	m = &msg[msgs++];
	memset(m, 0, sizeof *m);
	strncpy(m->text, t, 50);
	m->mine = mine;
	m->st = st;
	m->id = mine ? 0x57 : 0x5A;
	m->dbm = mine ? 0 : -78;
	do                                        /* (each text its own millisecond, as on the radio) */
		m->ms = SYSTEM_Ms();
	while (msgs > 1 && m->ms == msg[msgs - 2].ms);
	return m;
}
uint8_t TXR_Count(void) { return msgs; }
const TxrMsg *TXR_At(uint8_t i) { return i < msgs ? &msg[i] : 0; }
uint8_t TXR_Unread(void) { return unread; }
void TXR_Seen(void) { unread = 0; }
uint8_t TXR_State(void) { return out >= 0 ? TXR_SENDING : TXR_LISTEN; }
uint8_t TXR_Try(void) { return out >= 0 ? msg[out].tries : 0; }
void TXR_Phone(bool on) { (void)on; }
static uint8_t svc(void) { return TXP_Service(gSide[gActive].t.rx); }
uint8_t TXR_MaxChars(void) { return svc() == SVC_GMRS ? 25 : 50; }
const char *TXR_CanSend(void)
{
	WxSide *d = &gSide[gActive];
	TxpIn i = { .f = d->t.tx, .gate = d->t.tx ? 0 : "Receive only", .call = gTxr.call, .armed = true, .gmrs_on = gTxr.gmrs_on,
	            .now = SYSTEM_Ms(), .any_band = true };
	return TXP_Check(&i);
}
const char *TXR_PhoneSend(const char *t)
{
	const char *why = TXR_CanSend();
	if (out >= 0)
		return "Wait: one is going out";
	if (why)
		return why;
	if (strlen(t) > TXR_MaxChars())
		return "GMRS: 25 letters at most";
	add(true, t, TXM_SENDING)->max = svc() == SVC_GMRS ? 1 : 8;
	out = msgs - 1;
	out_ms = SYSTEM_Ms();
	return 0;
}
bool TXR_Stop(void)
{
	if (out < 0)
		return false;
	msg[out].st = TXM_STOPPED;
	out = -1;
	return true;
}
static void texts_tick(void)
{
	uint32_t now = SYSTEM_Ms(), step = getenv("WX_FAST") ? 150u : 1200u;
	if (out >= 0 && now - out_ms >= step) {
		TxrMsg *m = &msg[out];
		out_ms = now;
		if (m->tries >= (strstr(m->text, "NOBODY") ? m->max : 1u)) {
			m->st = strstr(m->text, "NOBODY") ? TXM_NOREPLY : TXM_DELIVERED;
			m->rdbm = m->st == TXM_DELIVERED ? -91 : 0;
			out = -1;
			if (m->st == TXM_DELIVERED && strstr(m->text, "?"))
				reply_ms = now;
		} else {
			m->tries++;
			tx_until = now + step / 2u;
		}
	}
	rx_open = reply_ms && now - reply_ms >= step && now - reply_ms < 3u * step;
	if (reply_ms && now - reply_ms >= 3u * step) {
		reply_ms = 0;
		add(false, "YES, 73", TXM_HEARD);
		unread++;
	}
}

/* ---- APRS */
static AprsMsg ap[4];
static uint8_t aps;
static uint32_t ap_ms;
const char *APRS_Phone(const char *to, const char *text)
{
	if (!to)
		return 0;
	if (aps == 4)
		return "Full";
	memset(&ap[aps], 0, sizeof ap[0]);
	strncpy(ap[aps].who, to, APRS_CALL - 1);
	strncpy(ap[aps].text, text, 47);
	ap[aps].st = 1;                           /* AM_SENT */
	ap[aps].mine = true;
	ap[aps++].ms = ap_ms = SYSTEM_Ms();
	return 0;
}
const AprsMsg *APRS_PhoneMsg(uint8_t i) { return scr == SCR_APRS && i < aps ? &ap[i] : 0; }

int main(int argc, char **argv)
{
	setvbuf(stdout, 0, _IOFBF, 4096);
	host_start(argc, argv);
	if (getenv("WX_NOCALL"))
		gTxr.call[0] = 0;
	gSide[0].mode = MODE_CH;
	gSide[1].mode = MODE_VFO;
	gSide[0].freq = 14652000;
	gSide[1].freq = 44600625;
	APP_SideChanged(0);
	APP_SideChanged(1);
	PROG_Init();
	PHL_Reset();
	if (getenv("WX_TOUR")) {
		TxrMsg *m;
		add(false, "AT THE TRAILHEAD, 10 MIN LATE", TXM_HEARD)->ms -= 900000u;
		m = add(true, "OK, WE WAIT BY THE BRIDGE", TXM_DELIVERED);
		m->tries = 2; m->max = 8; m->rdbm = -91; m->ms -= 840000u;
		m = add(true, "ANYBODY ON THE RIDGE", TXM_NOREPLY);
		m->tries = 8; m->max = 8; m->ms -= 300000u;
		unread = 1;
	}
	for (;;) {
		int r;
		unsigned k = 0;
		pull(5);
		while (k < in_n && !hello)
			hello = PHL_Byte(in[k++], SYSTEM_Ms());
		taken(k);
		if (hello) {
			r = PROG_Poll();
			fprintf(stderr, "session ended: %d\n", r);
			continue;
		}
		texts_tick();
		if (aps && ap[aps - 1].st == 1 && SYSTEM_Ms() - ap_ms > 1500u)
			ap[aps - 1].st = 2;               /* AM_ACKED */
		PHL_Tick(SYSTEM_Ms());
	}
}
