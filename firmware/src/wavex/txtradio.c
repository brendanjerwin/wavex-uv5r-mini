/* WaveX Mini / wavexradio.com: TEXT on the radio. Our own code, written from WaveX's protocol description
 * (research/TEXT-PROTOCOL.md): the chip's FSK modem set up as its sections 2.2-2.6 and 9 say, the link of txt.c, the
 * rules for data of txp.c, the texts kept (RAM, until power-off, as the WaveX DM-32 and UV-32 keep theirs) and TEXT's
 * settings (the external flash, below).
 *
 * Listening: inside the TEXT app always (the speaker shut, no sub-audio, the receiver on the shown side); outside it only
 * with "Listen in background" on (default Off), and not while scanning or while an app moves the receiver (SCOPE,
 * FINDER, TONE SCAN); packets count only while the receiver is on the shown side's frequency (dual watch looks away
 * now and then). In the background the speaker is shut from a packet's sync until 600 ms after it; the squelch decides
 * the rest. A packet is read in both byte orders and both polarities (txt.c).
 *
 * Sending (0.2, as the WaveX DM-32 1.7 and UV-32 9.2b send): what the user sends from the app, try 1 at once and, on
 * the ham bands, up to eight tries 1.8-2.7 s apart until a receipt comes (leaving the app stops them); the result in
 * seconds: Delivered, Not confirmed, No reply heard; never more than a minute after the press (txt.h). Receipts when
 * "Receipts" is on (default Off: a receipt is a transmission the radio makes by itself; TEXT asks once, at its first
 * opening, with No chosen). Each one goes through txp.c (a call sign on the ham bands; on GMRS only with GMRS send on,
 * Off by default, and then the 462 MHz channels, one packet, one data transmission in 30 s; simplex on the shown side)
 * and APP_DataTxBegin (the transmit plan, the start-up arming, the cable, the battery).
 *   The call-sign ID on the ham bands (txp.h TXP_IdPlan, 47 CFR 97.119): a text's tries go out without it; when the
 * text has its result the communication ends with "DE <call>" in Morse, a transmission of its own on that frequency,
 * as soon as the channel is quiet (with busy lock, only then; otherwise at the latest 10 s after the result); after a
 * receipt in the same transmission when this radio has not identified for 10 minutes or an ID is owed; before a text's
 * packets only when an owed ID could not go for 9 minutes.
 *   A transmission is at most 20 s, and never longer than the time-out; cable bytes stop it at once. On GMRS (only with
 * GMRS send on: Off by default) a text is one try (no automatic retries: Sent, then Delivered if a receipt comes), one
 * packet keyed at most 1 s, everything in, sent at once without the main loop (tx_begin): 10 ms of carrier, the
 * packet (0.96 s on the air), no tail, unkeyed when the modem says "sent" and at the latest 0.98 s after the PA came
 * on; a text sent within 30 s of the last data transmission is refused with the seconds left, a receipt due then is not
 * sent. With busy lock on, nothing keys while the channel is busy (txt.c: a text held by it ends as Channel busy at
 * the minute).
 *
 * 0.2.0 (docs/AIR-020.md): the modem also listens for the name tags (who.c) while the shown side or, with dual watch, the
 * other one is on a ham band, unless Show names is off, and for the relay (relay.c) while that is on; texts are still
 * only shown and confirmed in the app or with Background on. The tag at the end of a voice transmission and the relay's
 * repeats are sent here. The closing ID waits until the chat has been quiet some minutes (txp.h TXP_IdClose); leaving
 * the frequency, scanning or the power switch send it then, on the frequency it is owed on. */
#include "wavex/wx.h"
#include "wavex/ext.h"
#include "wavex/txp.h"
#include "wavex/txt.h"
#include "driver/bk4819.h"
#include "driver/extflash.h"
#include "driver/system.h"
#include "store/settings.h"

#define R(r)        BK4819_ReadRegister(r)
#define W(r, v)     BK4819_WriteRegister(r, (uint16_t)(v))
#define AFTER(a, b) ((int32_t)((uint32_t)(a) - (uint32_t)(b)) >= 0)

#define TX_CAP_MS   20000u      /* the longest TEXT transmission (a two-part text with a 10-character call's ID fits) */
#define ID_TONE_HZ  800u
#define ID_LEAD_MS  100u        /* carrier before the first dot, so the receivers' squelch is open for it */
#define ID_LATE_MS  10000u      /* the closing ID on a channel that never looks quiet: this long after the result */
#define ID_RETRY_MS 1000u       /* the closing ID refused (the cable, the battery): looked at again this much later */
#define BANNER_MS   6000u

TxrSet gTxr;

static TxtLink  s_link;
static bool     s_app, s_armed, s_saved;
static bool     s_tag;                    /* the name tag goes out, inside a voice transmission */
static uint16_t s_tunes;                  /* WR_Tunes when the modem was last set up */
/* the modem's registers as they were before TEXT listened: put back when it stops (TEXT-PROTOCOL.md 2.6) */
static const uint8_t MODEM_REGS[9] = { 0x58, 0x59, 0x5A, 0x5B, 0x5C, 0x5D, 0x5E, 0x70, 0x72 };
static uint16_t s_orig[9];

/* a packet coming in */
static bool     s_rx_on, s_mute_win;
static uint8_t  s_rx_n;
static uint16_t s_rx_w[16];
static uint32_t s_rx_t, s_mute_t;

/* the texts */
static TxrMsg   s_msg[TXR_MSGS];
static uint8_t  s_n, s_unread;
static int8_t   s_out = -1;               /* the text being tried: its place in s_msg, -1 none */
static int8_t   s_last = -1;              /* our latest text (a late receipt can still make it Delivered), -1 none */
static uint32_t s_out_f, s_rep_f;         /* where the text out was sent, and where the text to confirm was heard */
static uint32_t s_banner_t;
static bool     s_banner;

/* the call-sign ID (txp.h): the books, the frequency it is owed on, and the closing ID's wait */
static TxpId    s_idb;
static uint32_t s_id_f, s_id_wait, s_id_busy_t, s_id_next;
static WxTune   s_id_tune;                /* (0.2.0) ... and how it was sent there: the ID can still go once that is left */
static uint32_t s_chat_t, s_id_here;      /* the last text or receipt there; when the shown side was last on it */
static uint16_t s_mute_ms = 600;          /* how long the speaker stays shut after a packet */

/* the settings: saved a little after they change */
static bool     s_dirty, s_foreign;
static uint32_t s_dirty_t;

/* GMRS data (0.1.1, txp.h): the transmission keyed now is GMRS data; when the last one ended (0, power-on, counts as
 * one: none in the first 30 s) */
static bool     s_gmrs;
static uint32_t s_gm_end;
#define GMRS_LEAD_MS 2u               /* GMRS: the carrier before the packet (ham: 30 ms) */
#define GMRS_DEADLINE_MS 990u         /* (0.1.1 review S3) GMRS: unkeyed at the latest this long after the PA came on */
#define GMRS_POLLS 2700u              /* a backstop in polls (about 0.35 ms each on the radio: ~0.95 s), only if the clock stood still */

/* ------------------------------------------------------------------------------------------- the settings store
 * One 4 KB sector at the end of the external flash's apps area (0x1FF000), a log of 256-byte records: the newest valid
 * one counts; a full sector is erased and the log starts again. Used only while the sector is blank or ours (its first
 * record says WT): another firmware's data there (Open UV-5R Mini keeps its apps in this area) is never touched, and
 * the settings then last until power-off. Nothing is written on an empty battery. */
#define ST_SECTOR 0x1FF000u
#define ST_REC    256u
#define ST_SLOTS  16u
#define ST_LAYOUT 1u

static uint16_t crc16(const uint8_t *p, unsigned n)   /* CRC-16/XMODEM */
{
	uint16_t c = 0;

	while (n--) {
		c ^= (uint16_t)(*p++ << 8);
		for (int i = 0; i < 8; i++)
			c = (uint16_t)(c & 0x8000u ? (c << 1) ^ 0x1021u : c << 1);
	}
	return c;
}

static const char *const QUICK0[TXR_QUICK] = {
	"OK", "YES", "NO", "ON MY WAY", "CALL ME", "WHERE ARE YOU?", "BACK SOON", "73",
};

static void defaults(void)
{
	TxrSet *s = &gTxr;

	for (unsigned i = 0; i < sizeof *s; i++)
		((uint8_t *)s)[i] = 0;
	s->learned = TXT_DEFAULT_OFFSET;
	for (int i = 0; i < TXR_QUICK; i++)
		wx_strcpy(s->quick[i], QUICK0[i], TXR_QUICK_LEN + 1);
}

/* record: 0-1 "WT", 2 layout, 3 flags (receipts, background, high, learned, -, GMRS send on (bit 5, 0.1.1: 0 in 0.1's
 * records, and the default: Off; bit 4 is not read), the receipts question answered (bit 6, 0.2: 0 in older records)),
 * 4 id, 5 0, 6-7 learned (Hz, LE), 8-18 call, 19 0, 20-219 the quick texts (8 x 25), 220-253 FF, 254-255 CRC of 0-253 */
static void pack(uint8_t *r)
{
	for (unsigned i = 0; i < ST_REC; i++)
		r[i] = 0xFF;
	r[0] = 'W';
	r[1] = 'T';
	r[2] = ST_LAYOUT;
	r[3] = (uint8_t)((gTxr.receipts ? 1u : 0u) | (gTxr.background ? 2u : 0u) | (gTxr.high ? 4u : 0u)
	                 | (gTxr.learned_ok ? 8u : 0u) | (gTxr.gmrs_on ? 32u : 0u) | (gTxr.asked ? 64u : 0u));
	r[4] = gTxr.id;
	r[5] = 0;
	r[6] = (uint8_t)((uint16_t)gTxr.learned & 0xFFu);
	r[7] = (uint8_t)((uint16_t)gTxr.learned >> 8);
	for (int i = 0; i < 12; i++)
		r[8 + i] = i <= TXR_CALL_MAX ? (uint8_t)gTxr.call[i] : 0;
	for (int q = 0; q < TXR_QUICK; q++)
		for (int i = 0; i < TXR_QUICK_LEN + 1; i++)
			r[20 + q * (TXR_QUICK_LEN + 1) + i] = (uint8_t)gTxr.quick[q][i];
	{
		uint16_t c = crc16(r, ST_REC - 2u);
		r[ST_REC - 2u] = (uint8_t)(c & 0xFFu);
		r[ST_REC - 1u] = (uint8_t)(c >> 8);
	}
}

static bool ours(const uint8_t *r) { return r[0] == 'W' && r[1] == 'T'; }

static bool valid(const uint8_t *r)
{
	return ours(r) && r[2] == ST_LAYOUT
	       && crc16(r, ST_REC - 2u) == (uint16_t)(r[ST_REC - 2u] | r[ST_REC - 1u] << 8);
}

static void unpack(const uint8_t *r)
{
	gTxr.receipts = (r[3] & 1u) != 0;
	gTxr.background = (r[3] & 2u) != 0;
	gTxr.high = (r[3] & 4u) != 0;
	gTxr.learned_ok = (r[3] & 8u) != 0;
	gTxr.gmrs_on = (r[3] & 32u) != 0;
	gTxr.asked = (r[3] & 64u) != 0 || gTxr.receipts;   /* receipts turned on before 0.2: chosen already */
	gTxr.id = r[4];
	gTxr.learned = (int16_t)(r[6] | r[7] << 8);
	for (int i = 0; i < TXR_CALL_MAX; i++)
		gTxr.call[i] = (char)r[8 + i];
	gTxr.call[TXR_CALL_MAX] = 0;
	for (int q = 0; q < TXR_QUICK; q++) {
		for (int i = 0; i < TXR_QUICK_LEN; i++)
			gTxr.quick[q][i] = (char)r[20 + q * (TXR_QUICK_LEN + 1) + i];
		gTxr.quick[q][TXR_QUICK_LEN] = 0;
	}
	if (!TXP_CallOk(gTxr.call))
		gTxr.call[0] = 0;
	if (gTxr.learned > 1200 || gTxr.learned < -1200)
		gTxr.learned = TXT_DEFAULT_OFFSET;
}

static bool blank(const uint8_t *r, unsigned n)
{
	for (unsigned i = 0; i < n; i++)
		if (r[i] != 0xFF)
			return false;
	return true;
}

static void store_load(void)
{
	uint8_t r[ST_REC];

	defaults();
	s_foreign = false;
	if (!APP_MemoryOk())
		return;
	EXTFLASH_Read(ST_SECTOR, r, ST_REC);
	if (!blank(r, ST_REC) && !ours(r)) {
		s_foreign = true;                 /* not ours: never written (the settings last until power-off) */
		return;
	}
	for (unsigned k = 0; k < ST_SLOTS; k++) {
		EXTFLASH_Read(ST_SECTOR + k * ST_REC, r, ST_REC);
		if (blank(r, ST_REC))
			continue;
		if (!ours(r)) {
			s_foreign = true;             /* someone else's bytes in the sector: never erased by us */
			defaults();
			return;
		}
		if (valid(r))
			unpack(r);                    /* the newest valid one is the last read */
	}
}

static void store_save(void)
{
	uint8_t r[ST_REC], old[ST_REC];
	unsigned k;

	if (BATT_Empty())                     /* later (the charger), or never */
		return;
	s_dirty = false;
	if (s_foreign || !APP_MemoryOk())
		return;
	for (k = 0; k < ST_SLOTS; k++) {
		EXTFLASH_Read(ST_SECTOR + k * ST_REC, old, ST_REC);
		if (blank(old, ST_REC))
			break;
	}
	if (k == ST_SLOTS) {
		if (EXTFLASH_Erase4K(ST_SECTOR))
			return;
		k = 0;
	}
	pack(r);
	EXTFLASH_Program(ST_SECTOR + k * ST_REC, r, ST_REC);
}

void TXR_SaveSoon(void)
{
	s_dirty = true;
	s_dirty_t = SYSTEM_Ms();
}

void TXR_SaveNow(void)                /* the power switch, and leaving Settings (app.c: never while sending) */
{
	if (s_dirty)
		store_save();
}

/* ------------------------------------------------------------------------------------------- the modem: receive
 * TEXT-PROTOCOL.md 2.2: 450 bit/s plain FSK, the 4-byte sync 30 72 57 6C, the chip's CRC off, 34 bytes, "almost full"
 * at one word; the interrupts for sync found, a word ready and receive done. */
static void rx_restart(void)
{
	W(0x59, 0x4008);
	W(0x59, 0x0008);
	BK4819_TakeFlags(BK4819_INT_FSK_RX);
	W(0x59, 0x1008);
	s_rx_on = false;
	s_rx_n = 0;
}

static void modem_rx(void)
{
	if (!s_saved) {
		for (int i = 0; i < 9; i++)
			s_orig[i] = R(MODEM_REGS[i]);
		s_saved = true;
	}
	W(0x70, 0x00E0);
	W(0x72, 0x1226);
	W(0x58, 0x0301);
	W(0x5A, 0x3072);
	W(0x5B, 0x576C);
	W(0x5C, 0x5625);
	W(0x5D, 0x2200);
	W(0x5E, 0x0201);
	W(0x3F, R(0x3F) | 0x3002u);
	rx_restart();
}

static bool modem_lost(void)        /* another set-up wrote over it (TEXT-PROTOCOL.md 9.4: check every tick) */
{
	return R(0x58) != 0x0301u || (R(0x3F) & 0x3002u) != 0x3002u;
}

static void modem_off(void)
{
	if (s_saved) {
		for (int i = 0; i < 9; i++)
			W(MODEM_REGS[i], i == 1 ? (uint16_t)(s_orig[i] & 0x07FFu) : s_orig[i]);
		W(0x3F, R(0x3F) & ~0x3002u);
		BK4819_TakeFlags(BK4819_INT_FSK_RX);
		s_saved = false;
	}
	s_armed = false;
	s_rx_on = false;
	s_rx_n = 0;
}

/* ------------------------------------------------------------------------------------------- the texts */
static TxrMsg *add(bool mine)
{
	TxrMsg *m;

	if (s_n == TXR_MSGS) {               /* full: the oldest goes */
		for (int i = 1; i < TXR_MSGS; i++)
			s_msg[i - 1] = s_msg[i];
		s_n--;
		if (s_out >= 0)
			s_out--;
		if (s_last >= 0)
			s_last--;
	}
	m = &s_msg[s_n++];
	for (unsigned i = 0; i < sizeof *m; i++)
		((uint8_t *)m)[i] = 0;
	m->mine = mine;
	m->ms = SYSTEM_Ms();
	return m;
}

static uint8_t st_of(uint8_t link_st)
{
	switch (link_st) {
	case TXS_DELIVERED: return TXM_DELIVERED;
	case TXS_SENT:      return TXM_SENT;
	case TXS_NOREPLY:   return TXM_NOREPLY;
	case TXS_NOTCONF:   return TXM_NOTCONF;
	case TXS_STOPPED:   return TXM_STOPPED;
	case TXS_REFUSED:   return TXM_FAILED;
	case TXS_BUSY:      return TXM_BUSY;
	default:            return TXM_SENDING;
	}
}

static void out_sync(void)            /* our latest text follows the link (a late receipt too) */
{
	TxrMsg *m;

	if (s_last < 0)
		return;
	m = &s_msg[s_last];
	m->tries = TXT_OutTry(&s_link);
	m->st = st_of(TXT_OutState(&s_link));
	if (s_link.out_said && m->st == TXM_DELIVERED) {   /* what its receipt says */
		m->rdbm = (int8_t)(s_link.out_rpt.dbm < -127 ? -127 : s_link.out_rpt.dbm);
		m->hops = s_link.out_rpt.hops;
	} else
		m->hops = s_link.out_via;
	if (s_out >= 0 && !TXT_OutOpen(&s_link))
		s_out = -1;                       /* it has its result: the closing ID may go (id_tick) */
}

uint8_t TXR_Count(void) { return s_n; }
const TxrMsg *TXR_At(uint8_t i) { return i < s_n ? &s_msg[i] : 0; }
const char *TXR_By(uint8_t i) { return (int)i == s_last && s_link.out_said ? s_link.out_rpt.call : ""; }
uint8_t TXR_Unread(void) { return s_unread; }
void TXR_Seen(void) { s_unread = 0; s_banner = false; }

const TxrMsg *TXR_Banner(void)
{
	if (!s_banner || !s_n)
		return 0;
	if (SYSTEM_Ms() - s_banner_t > BANNER_MS) {
		s_banner = false;
		return 0;
	}
	return &s_msg[s_n - 1];
}

uint16_t TXR_Heard(uint16_t *good, uint16_t *bad)
{
	*good = s_link.good;
	*bad = s_link.bad;
	return s_link.syncs;
}

uint8_t TXR_Try(void) { return s_out >= 0 ? TXT_OutTry(&s_link) : 0; }

/* for the emulator's tests (ui.c gUiWhere): the texts kept | the newest of ours' state << 8 | unread << 16 |
 * TXR_State << 24 | TEXT's view << 27 (apps2.c) */
uint32_t TXR_Where(void)
{
	uint8_t mine = s_last >= 0 ? s_msg[s_last].st : 0xFF;

	return (uint32_t)s_n | (uint32_t)mine << 8 | (uint32_t)s_unread << 16 | (uint32_t)TXR_State() << 24
	       | (uint32_t)(APPS2_TextView() & 7u) << 27;
}
uint32_t TXR_Freq(void) { return gSide[gActive].t.rx; }
uint8_t TXR_MaxChars(void) { return TXP_Service(TXR_Freq()) == SVC_GMRS ? (uint8_t)TXP_GMRS_CHARS : (uint8_t)TXT_MAX_CHARS; }

/* ------------------------------------------------------------------------------------------- may it send?
 * Simplex on the shown side's receive frequency, no sub-audio, at TEXT's power; the transmit gate (WR_TxRefusal), then
 * the rules for data (txp.c). A receive-only side or one that sends elsewhere (a repeater) is refused. */
static void tune_of(WxTune *t)
{
	*t = gSide[gActive].t;
	t->tx = t->rx;
	t->rx_tone = t->tx_tone = 0;
	t->power = gTxr.high ? 0 : 1;
}

static const char *check(WxTune *t, bool now, uint8_t chars, const WxTune *alt)   /* alt: there, not the shown side */
{
	const WxSide *d = &gSide[gActive];
	TxpIn in;

	if (alt)
		*t = *alt;
	else
		tune_of(t);
	in.f = t->tx;
	in.gate = alt ? WR_TxRefusal(t) : !d->t.tx ? "Receive only" : d->t.tx != d->t.rx ? "TEXT: simplex only" : WR_TxRefusal(t);
	in.call = gTxr.call;
	in.armed = !now || APP_PttArmed();
	in.cable = now && APP_CableBusy();
	in.busy_tx = now && APP_Transmitting() && !APP_DataTx();   /* voice; TEXT's own receipt or ID: a text goes after it */
	in.flat = now && BATT_Empty();
	in.gmrs_on = gTxr.gmrs_on;
	in.chars = chars;
	in.gmrs_end = s_gm_end;
	in.now = SYSTEM_Ms();
	in.any_band = WR_TxRange() == TXRANGE_FULL;   /* (0.1.1) TEXT follows the voice range */
	return TXP_Check(&in);
}

const char *TXR_CanSend(void)
{
	WxTune t;
	return check(&t, false, 0, 0);
}

/* ------------------------------------------------------------------------------------------- the modem: transmit
 * TEXT-PROTOCOL.md 2.3: the transmitter keyed with no sub-audio and the microphone at 0; deviation 1300 (wide) or 1200
 * (narrow), the transmit high-pass and pre-emphasis off, the compander off; per packet: both FIFOs cleared and a
 * 16-byte preamble, the flags cleared, only "sent" enabled, 30 ms (the first) or 20 ms (the next) of carrier, the 16
 * words, send; "sent" (or 1.5 s); a 30 ms tail. The ID: a tone keyed on and off (tone 1, 800 Hz, the microphone out). */
enum { TS_OFF = 0, TS_ID_LEAD, TS_ID, TS_ID_END, TS_LEAD, TS_WAIT, TS_TAIL };
static uint8_t  s_ts, s_what, s_pk, s_pk_n, s_mn, s_mi, s_plan;
static uint8_t  s_pkt[2][TXT_LEN];
static uint32_t s_t0, s_t, s_cap, s_tx_f;
static WxTune   s_tx_tune;
static bool     s_data_in, s_ham, s_id_done, s_data_out;
static uint16_t s_morse[160];
static uint16_t s_keep[4], s_mic;     /* REG_40, REG_2B, REG_31, REG_3F before the data; REG_7D */

static void pkt_prep(void)
{
	W(0x59, 0xC0F8);
	W(0x59, 0x00F8);
	BK4819_TakeFlags(0x8000u);
	W(0x3F, 0x8000);
}

static void data_in(void)
{
	if (!s_data_in) {
		s_keep[0] = R(0x40);
		s_keep[1] = R(0x2B);
		s_keep[2] = R(0x31);
		s_keep[3] = R(0x3F);
		s_data_in = true;
	}
	W(0x40, (s_keep[0] & 0xF000u) | 1300u);   /* (0.1.2b) 1300 on every channel, as the UV-32 9.2b sends (the DM-32 reads it) */
	W(0x2B, 0x0005);
	W(0x31, s_keep[2] & ~0x0008u);
	W(0x70, 0x00E0);
	W(0x72, 0x1226);
	W(0x58, 0x0301);
	W(0x5A, 0x3072);
	W(0x5B, 0x576C);
	W(0x5C, 0x5625);
	W(0x5D, 0x2000);
	W(0x5E, 0x0201);
	pkt_prep();
}

static void data_out(void)
{
	if (!s_data_in)
		return;
	W(0x59, 0x00F8);
	W(0x70, 0x0000);
	W(0x40, s_keep[0]);
	W(0x2B, s_keep[1]);
	W(0x31, s_keep[2]);
	W(0x3F, s_keep[3]);
	s_data_in = false;
}

static void id_tone(bool on) { W(0x70, on ? 0xBC00u : 0x0000u); }

static void id_start(uint32_t now)
{
	data_out();
	id_tone(false);
	W(0x71, BK4819_ToneWord(ID_TONE_HZ));
	BK4819_TxToneMode(true);
	s_ts = TS_ID_LEAD;
	s_t = now;
}

static void id_end(void)
{
	id_tone(false);
	W(0x71, 0);
	BK4819_TxToneMode(false);
}

static void tx_finish(uint32_t now, const char *why)
{
	uint8_t what = s_what;

	if (s_ts == TS_OFF)
		return;
	if (s_ts == TS_ID_LEAD || s_ts == TS_ID || s_ts == TS_ID_END)
		id_end();
	data_out();
	W(0x7D, s_mic);
	s_ts = TS_OFF;
	s_what = 0;
	APP_DataTxEnd();                      /* unkeyed: the receiver set up again (WR_Tunes moves: the modem follows) */
	if (s_gmrs) {                         /* the next GMRS data no sooner than 30 s from now (txp.c) */
		s_gm_end = SYSTEM_Ms();
		s_gmrs = false;
	}
	if (s_ham) {                          /* the ID's books (txp.h): an ID cut short doesn't count */
		if (s_data_out && !s_id_done && s_idb.owed && s_id_f != s_tx_f)
			s_idb.owed = false;           /* owed on a frequency left meanwhile, where it couldn't go: a new communication */
		/* (0.2.0) a text's try, a receipt and a relay's repeat each owe the ID */
		TXP_IdDone(&s_idb, s_id_done, s_data_out, now);
		if (s_idb.owed && s_data_out && !s_id_done) {
			s_id_f = s_tx_f;
			s_id_tune = s_tx_tune;
			s_id_here = now;
		}
		if (what == TXO_ID && !s_id_done)
			s_id_next = now + ID_RETRY_MS;
	}
	if (s_data_out)
		s_chat_t = now;
	s_id_wait = s_id_busy_t = now;
	if (what == TXO_RELAY)
		RELAY_Sent(s_pk >= s_pk_n, now - s_t0);
	TXT_Sent(&s_link, what == TXO_ID ? TXO_NONE : what, now);
	out_sync();
	if (why)
		UI_Note(why, C_ORANGE);
}

static void send_packet(void)
{
	uint16_t w[16];

	TXT_Words(s_pkt[s_pk], w);
	for (int k = 0; k < 16; k++)
		W(0x5F, w[k]);
	W(0x59, 0x08F8);
	s_data_out = true;
}

static void tx_tick(uint32_t now)
{
	if (APP_CableBusy()) {
		tx_finish(now, "Cable busy: no TX");
		return;
	}
	if (now - s_t0 >= s_cap) {
		tx_finish(now, "TX time-out");
		return;
	}
	switch (s_ts) {
	case TS_ID_LEAD:                      /* a moment of carrier, so the receivers' squelch is open for the first dot */
		if (now - s_t >= ID_LEAD_MS) {
			s_mi = 0;
			s_t = now;
			id_tone(true);
			s_ts = TS_ID;
		}
		break;
	case TS_ID:
		if (now - s_t >= s_morse[s_mi]) {
			s_t += s_morse[s_mi];         /* on the plan's clock: a late tick does not stretch the rest */
			if (++s_mi >= s_mn) {
				id_tone(false);
				s_id_done = true;
				s_t = now;
				s_ts = TS_ID_END;
			} else
				id_tone(!(s_mi & 1u));    /* even entries: the tone */
		}
		break;
	case TS_ID_END:
		if (now - s_t >= 60u) {
			W(0x71, 0);
			BK4819_TxToneMode(false);
			if (s_pk < s_pk_n) {          /* the ID came first: now the text */
				data_in();
				s_ts = TS_LEAD;
			} else
				s_ts = TS_TAIL;
			s_t = SYSTEM_Ms();            /* the lead-in counts from the modem's set-up */
		}
		break;
	case TS_LEAD:
		if (now - s_t >= (s_pk ? 20u : 30u)) {
			send_packet();
			s_t = now;
			s_ts = TS_WAIT;
		}
		break;
	case TS_WAIT:
		if ((BK4819_TakeFlags(0x8000u) & 0x8000u) || now - s_t >= 1500u) {   /* sent (or surely done by then) */
			W(0x59, 0x00F8);
			BK4819_TakeFlags(0x8000u);
			s_t = now;
			if (++s_pk < s_pk_n) {
				pkt_prep();
				s_ts = TS_LEAD;
			} else if (s_plan == TXP_ID_AFTER)
				id_start(now);
			else if (s_gmrs)
				tx_finish(now, 0);        /* GMRS: done in tx_begin's loop (tail included, 1 s in all) */
			else
				s_ts = TS_TAIL;
		}
		break;
	case TS_TAIL:
		if (now - s_t >= 100u)            /* (0.1.2c) 100 ms of carrier after the packet, as the UV-32 9.2b keeps it: the
		                                   * other radio's receiver reads the last bits before its squelch closes */
			tx_finish(now, 0);
		break;
	default:
		break;
	}
}

/* the link gave packets (in s_pkt), or the closing ID is due (TXO_ID, no packets): key up, or say why not */
static void tx_begin(uint8_t what, uint8_t n, uint32_t now, const WxTune *alt)
{
	WxTune t;
	const char *why = check(&t, true, 0, alt);
	uint8_t svc = TXP_Service(t.tx);
	bool gmrs = svc == SVC_GMRS, ham = svc == SVC_HAM;
	uint8_t plan = TXP_ID_NONE;

	s_mn = 0;
	s_cap = APP_TotMs() < TX_CAP_MS ? APP_TotMs() : TX_CAP_MS;
	if (gmrs) {                           /* GMRS: one packet, keyed at most 1 s (a pass is 10 ms); no ID there */
		if (!why && (n != 1u || what == TXO_ID))
			why = "GMRS: 25 characters max";
		s_cap = TXP_GMRS_KEY_MS - 10u;
	}
	if (!why && what == TXO_ID && !ham)
		why = "ID: ham bands only";
	if (!why && what == TXO_RELAY && (!ham || t.tx != t.rx))
		why = "Relay: ham bands only";
	/* 97.119(a): the call sign at the end of each communication and at least every 10 minutes (txp.h TXP_IdPlan) */
	if (!why && ham)
		plan = TXP_IdPlan(&s_idb, what == TXO_REPLY ? TXP_TX_REPLY : what == TXO_ID ? TXP_TX_ID : TXP_TX_MSG, now);
	if (!why && plan != TXP_ID_NONE) {
		char b[TXR_CALL_MAX + 4] = "DE ";

		wx_cat(b, gTxr.call);
		s_mn = MORSE_Plan(b, MORSE_WPM, s_morse, (uint8_t)(sizeof s_morse / sizeof s_morse[0]));
		if (!s_mn || ID_LEAD_MS + MORSE_Ms(b, MORSE_WPM) + 60u + 1100u * n + 530u > s_cap)
			why = "ID: TX time-out too short";
	}
	if (!why)
		why = APP_DataTxBegin(&t);
	uint32_t on = SYSTEM_Ms();            /* the PA has just come on (WR_TxStart) */
	if (why) {
		if (what == TXO_ID) {             /* still owed: looked at again a second later, quietly */
			s_id_next = now + ID_RETRY_MS;
			return;
		}
		if (what == TXO_RELAY)
			RELAY_Sent(false, 0);
		TXT_Refused(&s_link, what);
		if (what == TXO_MSG) {
			out_sync();
			UI_Note(why, C_ORANGE);
		}
		return;
	}
	s_rx_on = false;
	s_rx_n = 0;
	BK4819_TakeFlags(BK4819_INT_FSK_RX);
	s_mic = R(0x7D);
	BK4819_SetMicGain(0);
	s_what = what;
	s_pk = 0;
	s_pk_n = n;
	s_t0 = now;
	s_data_in = false;
	s_plan = plan;
	s_ham = ham;
	s_tx_f = t.tx;
	s_tx_tune = t;
	s_id_done = s_data_out = false;
	s_gmrs = gmrs;
	if (plan == TXP_ID_BEFORE || plan == TXP_ID_ONLY) {
		id_start(now);
		UI_Draw(true);                    /* "Sending ID" up during the lead-in: the screen waits while the ID is keyed */
	} else if (gmrs) {
		/* (0.1.1 review S3) GMRS: the whole transmission here and now, against a deadline, so its 1 s never depends
		 * on the main loop (a redraw, a key, anything slow): 10 ms of carrier, the packet, unkeyed as soon as the modem
		 * says "sent" and at the latest GMRS_DEADLINE_MS after the PA came on (SYSTEM_Ms: Timer 2, below; or
		 * GMRS_POLLS polls if that clock stood still); a cable byte ends it at once (each poll looks at the UART, as
		 * the main loop does while sending: APP_CableByte, no programming protocol). Nothing else runs meanwhile:
		 * keys and PTT held through it count only once let go (APP_KeysLetGo). */
		const char *cut = 0;
		data_in();
		SYSTEM_DelayMs(GMRS_LEAD_MS);
		send_packet();
		s_ts = TS_WAIT;
		for (uint16_t i = 0;; i++) {
			if (BK4819_TakeFlags(0x8000u) & 0x8000u) {
				/* sent: (0.1.2c) carrier on for up to 60 ms more, inside the 1 s, so the receiver reads the last
				 * bits (0.1.2 unkeyed at once and the other radio heard the packet with its end missing) */
				uint32_t t = SYSTEM_Ms();
				for (uint16_t j = 0; j < 200u              /* (0.1.2d) also bounded if the clock stood still (~70 ms) */
				     && SYSTEM_Ms() - t < 60u && SYSTEM_Ms() - on < GMRS_DEADLINE_MS && !APP_CableByte(); j++) {
					SYSTEM_WatchdogClear();
					SYSTEM_WaitUs(200);           /* (real time: Bluetooth's fast clock runs the loop delay short) */
				}
				break;
			}
			/* (0.1.2d) the deadline, whatever the modem is doing. The poll count is only for a clock that stood still:
			 * 0.1.2c counted polls whatever the clock did, and 2500 polls (~0.35 ms each on the radio) ran out at
			 * ~0.875 s, before the ~0.93 s packet was out: every GMRS text went out with its last bytes cut (the DM-32:
			 * "heard 1, bad 1"; two Minis never heard each other on GMRS) */
			if (SYSTEM_Ms() - on >= GMRS_DEADLINE_MS || (SYSTEM_Ms() == on && i >= GMRS_POLLS))
				break;
			if (APP_CableByte()) {        /* a cable byte now or within the last second: unkeyed at once */
				cut = "Cable busy: no TX";
				break;
			}
			SYSTEM_WatchdogClear();
			SYSTEM_WaitUs(200);           /* (real time: Bluetooth's fast clock runs the loop delay short) */
		}
		W(0x59, 0x00F8);
		BK4819_TakeFlags(0x8000u);
		s_pk = 1;
		tx_finish(SYSTEM_Ms(), cut);
		APP_KeysLetGo();
	} else {
		data_in();
		s_t = SYSTEM_Ms();                /* the lead-in counts from the modem's set-up (APP_DataTxBegin took a moment) */
		s_ts = TS_LEAD;
	}
}

/* ------------------------------------------------------------------------------------------- receiving
 * TEXT-PROTOCOL.md 2.5: the sync starts a packet; a word is read for every "almost full"; at 16 words the receiver is
 * restarted and the packet goes to the link; "receive done" early: the rest is read at once; no word for 700 ms: the
 * packet is dropped. Packets count only while the receiver is on TEXT's frequency. */
/* (0.2.0) a phone is connected (phone.c): it shows the texts, so TEXT listens in the background as with that switch on */
static bool s_phone;
void TXR_Phone(bool on) { s_phone = on; }

static bool ham(uint32_t f) { return TXP_Service(f) == SVC_HAM; }

/* (0.2.0) for the relay too, and for the names on the ham bands */
static bool relay_on(void) { return RELAY_On() && !SCAN_On() && !APPS2_HoldsRadio() && ham(TXR_Freq()); }

static bool link_on(void) { return s_app || ((gTxr.background || s_phone) && !SCAN_On() && !APPS2_HoldsRadio()); }

static void learned(void)               /* a packet was heard: this offset works (TEXT-PROTOCOL.md 9.3) */
{
	if (!gTxr.learned_ok || gTxr.learned != s_link.learned) {
		gTxr.learned = s_link.learned;
		gTxr.learned_ok = true;
		TXR_SaveSoon();
	}
}

static void heard(const uint8_t *pkt, uint32_t now, bool on_freq)
{
	TxtMsg m;
	TxtPkt p;
	int dbm = (int)BK4819_GetRSSI() / 2 - 160;
	uint8_t h, kind = TXT_Parse(pkt, &p);

	if (kind == TXT_TAG) {                /* (0.2.0) a name, from either side: the speaker is back a moment after it */
		s_mute_ms = 150u;
		if (WHO_Listen() && TXP_Service(WR_TunedRx()) == SVC_HAM)
			WHO_Heard(p.text, p.rpt.call, WR_TunedRx());
	}
	if (kind != TXT_BAD && !on_freq)
		return;                           /* a text on the other side: TEXT is on the shown one */
	if (kind != TXT_BAD && kind != TXT_TAG)
		s_chat_t = now;
	if (relay_on())
		RELAY_Heard(pkt, s_link.my_id);
	if (!link_on()) {                     /* listening for names or the relay only: texts are neither shown nor confirmed */
		if (kind != TXT_BAD) {
			s_link.learned = s_link.offset;
			learned();
		}
		return;
	}
	h = TXT_Heard(&s_link, pkt, (int16_t)dbm, now, &m);
	if (h == TXH_MSG || h == TXH_REPEAT)
		s_rep_f = TXR_Freq();             /* a receipt goes back there, or not at all */

	if (h == TXH_MSG) {
		TxrMsg *e = add(false);
		wx_strcpy(e->text, m.text, sizeof e->text);
		e->id = m.id;
		e->st = TXM_HEARD;
		e->how = m.how;
		e->hops = m.hops;
		e->dbm = (int8_t)(dbm < -127 ? -127 : dbm);
		if (!s_app) {
			if (s_unread < 99u)
				s_unread++;
			s_banner = true;
			s_banner_t = now;
			if (UI_Now() != SCR_MAIN)
				UI_Note("New text", C_GREEN);
		}
	} else if (h == TXH_DELIVERED)
		out_sync();
	if (s_link.good)
		learned();
}

static void rx_poll(uint32_t now, bool on_freq, bool on_side)
{
	uint16_t f = BK4819_TakeFlags(BK4819_INT_FSK_RX);

	if (!on_side) {                       /* dual watch is looking at the other side, or an app moved the receiver */
		if (s_rx_on)
			rx_restart();
		return;
	}
	if (f & BK4819_INT_FSK_SYNC) {
		s_rx_on = true;
		s_rx_n = 0;
		s_rx_t = now;
		if (on_freq)
			TXT_Sync(&s_link);
		if (!s_app) {                     /* the background: the warble off the speaker from here */
			s_mute_win = true;
			s_mute_ms = 600u;
			s_mute_t = now;
		}
	}
	if (!s_rx_on)
		return;
	if ((f & BK4819_INT_FSK_FULL) && s_rx_n < 16u) {
		s_rx_w[s_rx_n++] = R(0x5F);
		s_rx_t = now;
	}
	if ((f & BK4819_INT_FSK_RX_DONE) && s_rx_n < 16u)
		while (s_rx_n < 16u)
			s_rx_w[s_rx_n++] = R(0x5F);
	if (s_rx_n >= 16u) {
		uint8_t pkt[TXT_LEN];
		TXT_Unwords(s_rx_w, pkt);
		rx_restart();
		s_mute_t = now;
		heard(pkt, now, on_freq);
	} else if (now - s_rx_t >= 700u) {
		s_link.heard++;                   /* a packet cut short: a bad one */
		s_link.bad++;
		rx_restart();
	}
}

/* ------------------------------------------------------------------------------------------- every 10 ms */
static bool want_listen(void)
{
	return link_on() || relay_on()
	       || (WHO_Listen() && !SCAN_On() && !APPS2_HoldsRadio()
	           && (ham(TXR_Freq()) || (DW_On() && ham(gSide[gActive ^ 1u].t.rx))));
}

/* (0.1.1 review S5) busy lock (stock's setting; PTT honours it in app.c tx_start): with it on, TEXT never keys while
 * the squelch is open or a carrier is there. A text sent then is refused ("Channel busy"); the link (txt.c) holds a try
 * or a receipt that falls due then until it is quiet, with no "goes anyway" (a receipt held 3 s is dropped, the
 * sender's next try gets one; a text still held at the minute ends as Channel busy). */
static bool bcl_busy(void)
{
	/* the chip's own squelch too: TEXT's modem and data mute are in, so radio.c's squelch state isn't kept up meanwhile.
	 * (1.0.2) no level of its own any more (-100 dBm): a place with noise at S4 let PTT talk and never a text (testers) */
	return gStock.raw[SET_BCL] && (s_rx_on || BK4819_SquelchOpen() || WR_Open() || WR_Carrier());
}

static void stop_out(void)
{
	if (s_out >= 0 && TXT_OutOpen(&s_link)) {
		TXT_Stop(&s_link);
		out_sync();
	}
}

static bool noisy(void)
{
	return BK4819_SquelchOpen() || WR_Open() || WR_Carrier() || (int)BK4819_GetRSSI() / 2 - 160 >= -100;
}

/* the closing ID (txp.h): owed, no text being tried, no receipt waiting, the chat quiet long enough (or the ID owed for 9
 * minutes) and the receiver on the frequency it is owed on; when the channel has been quiet 150 ms (with busy lock:
 * only then; otherwise at the latest ID_LATE_MS after it was due) */
static void id_tick(uint32_t now, bool busy)
{
	if (s_out >= 0 || s_link.rep || SCAN_On() || APPS2_HoldsRadio() || !TXP_IdClose(&s_idb, s_chat_t, gX.id_quiet, now)) {
		s_id_wait = now;                  /* not due yet */
		return;
	}
	if (TXR_Freq() != s_id_f || WR_TunedRx() != s_id_f || !AFTER(now, s_id_next))
		return;
	if (busy || noisy())
		s_id_busy_t = now;
	if (!AFTER(now, s_id_busy_t + 150u) && (gStock.raw[SET_BCL] || !AFTER(now, s_id_wait + ID_LATE_MS)))
		return;
	tx_begin(TXO_ID, 0, now, 0);
}

/* on the frequency the ID is owed on, for a moment: true when nobody is heard there. The receiver stays there */
static bool id_clear(void)
{
	WR_Tune(&s_id_tune);
	for (int i = 0; i < 8; i++) {
		SYSTEM_DelayMs(10);
		SYSTEM_WatchdogClear();
		WR_Tick();
	}
	return !noisy();
}

/* (0.2.0) the frequency was left, or a scan runs, with an ID owed: the communication there is over. 1.5 s later (the
 * user may still be typing or stepping) the radio goes back for it, while nothing is heard and no app has the receiver.
 * Somebody talking there: again 5 s later. true: it has the radio now */
static bool id_left(uint32_t now)
{
	if (!TXP_IdOwed(&s_idb, now))
		return false;
	if (TXR_Freq() == s_id_f && !SCAN_On()) {
		s_id_here = now;
		return false;
	}
	if (!AFTER(now, s_id_here + 1500u) || !AFTER(now, s_id_next) || APPS2_HoldsRadio() || gEntryN || s_rx_on || WR_MonitorOn()
	    || WR_Open() || WR_Carrier() || (SCAN_On() && SCAN_Paused()) || !APP_PttArmed() || APP_CableBusy())
		return false;
	if (id_clear())
		tx_begin(TXO_ID, 0, SYSTEM_Ms(), &s_id_tune);
	if (!s_ts) {
		APP_Retune();
		s_id_next = SYSTEM_Ms() + 5000u;
	}
	return s_ts != TS_OFF;
}

/* the power switch is off: an ID owed goes out before the power does (6 s at most; nobody else is talking there, the
 * battery isn't empty, no cable) */
void TXR_Bye(void)
{
	uint32_t t0 = SYSTEM_Ms();

	if (s_ts || !TXP_IdOwed(&s_idb, t0) || !APP_PttArmed() || BATT_Empty())
		return;
	SCAN_Stop();
	if (!id_clear())
		return;
	tx_begin(TXO_ID, 0, SYSTEM_Ms(), &s_id_tune);
	if (s_ts)
		UI_Busy("WaveX", "Sending ID");
	for (uint16_t n = 0; s_ts && SYSTEM_Ms() - t0 < TX_CAP_MS && n < 4000u; n++) {
		uint32_t t = SYSTEM_Ms();
		SYSTEM_WatchdogClear();
		(void)APP_CableByte();            /* (notes the cable's bytes: tx_tick ends it on them) */
		tx_tick(SYSTEM_Ms());
		for (unsigned i = 0; i < 50u && SYSTEM_Ms() - t < 5u; i++)   /* every 5 ms (or so, if the clock stood still) */
			SYSTEM_DelayUs(100);
	}
	if (s_ts)
		tx_finish(SYSTEM_Ms(), 0);
}

/* a repeat is due: only while the user neither hears anybody nor listens (the monitor) nor sends a text, and never with
 * the squelch open. One frequency at a time: what waited for the old one is forgotten */
static bool relay_tick(uint32_t now, bool busy, uint8_t *n)
{
	static uint32_t s_relay_f, s_sq_t;
	uint32_t q = 0;

	if (s_relay_f != TXR_Freq()) {
		s_relay_f = TXR_Freq();
		RELAY_Forget();
	}
	if (s_out >= 0 || s_link.rep || WR_MonitorOn())
		return false;
	if (WR_Open() || WR_Carrier() || s_link.sq)
		s_sq_t = now;
	else if (!busy)
		q = TXT_Quiet(&s_link, now, 300u) ? 300u : TXT_Quiet(&s_link, now, 150u) ? 150u : 0;
	else if (!s_link.bcl && AFTER(now, s_sq_t + 1500u))
		q = 300u;                         /* only noise over the reading's line (the squelch shut): as a receipt goes */
	return RELAY_Next(q, s_pkt, n);
}

void TXR_Tick(void)
{
	uint32_t now = SYSTEM_Ms();
	bool on_freq, sq, busy, link, relay;
	int dbm;
	uint8_t n, what;

	if (s_ts) {
		if (!s_tag)
			tx_tick(now);
		return;
	}
	if (s_dirty && !s_rx_on && !APP_Transmitting() && now - s_dirty_t >= 2000u)
		store_save();
	if (APP_Transmitting())               /* voice: the modem is off (TXR_VoiceTx) until it ends */
		return;
	if (id_left(now))
		return;
	link = link_on();
	relay = relay_on();
	if (!link) {
		stop_out();
		s_link.rep = false;               /* a receipt goes out only while TEXT listens */
	}
	if (!want_listen()) {
		if (s_armed || s_saved) {
			modem_off();
			s_mute_win = false;
			WR_DataMute(false);
			WR_DataRx(0, false);
		}
		id_tick(now, false);              /* an ID owed from the app, left meanwhile */
		return;
	}
	/* (for the names alone the receiver stays where it is until a packet has shown which offset works) */
	WR_DataRx(link || relay || gTxr.learned_ok ? (int16_t)(TXT_RxOffset(&s_link) / 10) : 0, s_app);
	if (!s_armed || WR_Tunes() != s_tunes || modem_lost()) {
		if (!s_armed)
			TXT_Reset(&s_link, now);      /* listening starts: quiet only 150 ms from now */
		modem_rx();
		s_armed = true;
		s_tunes = WR_Tunes();
	}
	on_freq = WR_TunedRx() == TXR_Freq();
	s_link.f = TXR_Freq();
	s_link.mark = ham(s_link.f);
	s_link.call = s_link.mark ? gTxr.call : 0;
	rx_poll(now, on_freq, WR_TunedRx() == gSide[gListen].t.rx);
	if (s_mute_win && !s_rx_on && now - s_mute_t >= s_mute_ms)
		s_mute_win = false;
	WR_DataMute(s_app || s_mute_win);
	sq = BK4819_SquelchOpen();
	dbm = (int)BK4819_GetRSSI() / 2 - 160;
	/* a relay somewhere on a hill doesn't confirm texts nobody reads there; with TEXT open on it, it does */
	s_link.replies = gTxr.receipts && (s_app || !RELAY_On());
	s_link.bcl = gStock.raw[SET_BCL] != 0;
	busy = s_rx_on || sq || dbm >= -100 || (s_link.bcl && (WR_Open() || WR_Carrier()));
	TXT_Channel(&s_link, busy, sq, now);
	if (s_link.my_id != gTxr.id) {        /* made at the first start, or a new one after a clash */
		gTxr.id = s_link.my_id;
		TXR_SaveSoon();
	}
	if (on_freq && !s_rx_on) {
		what = TXT_Next(&s_link, now, s_pkt, &n);
		if (what != TXO_NONE && TXR_Freq() != (what == TXO_REPLY ? s_rep_f : s_out_f)) {
			TXT_Refused(&s_link, what);   /* the side or its frequency changed since: never elsewhere */
			out_sync();
		} else if (what != TXO_NONE)
			tx_begin(what, n, now, 0);
		else if (relay && relay_tick(now, busy, &n))
			tx_begin(TXO_RELAY, n, now, 0);
		else
			id_tick(now, busy);
	}
	out_sync();
}

/* ------------------------------------------------------------------------------------------- for the app */
void TXR_App(bool open)
{
	s_app = open;
	if (open) {
		TXR_Seen();
		gListen = gActive;                /* on the shown side, and dual watch stays there while the app is open */
		APP_Retune();
	} else
		stop_out();                       /* leaving stops the tries (a text is sent from the app only) */
}

const char *TXR_Send(const char *text)
{
	WxTune t;
	const char *why;
	TxrMsg *m;
	uint32_t now = SYSTEM_Ms();
	bool gmrs;

	if (!text[0])
		return "Nothing to send";
	if (s_out >= 0)
		return "Wait: one is going out";
	why = check(&t, true, (uint8_t)wx_strlen(text), 0);
	if (why)
		return why;                       /* GMRS within 30 s of the last: "GMRS: wait 23 s", never queued */
	if (bcl_busy() && WR_TunedRx() == TXR_Freq())
		return "Busy lock is on";         /* busy lock on (S5, above) */
	gmrs = TXP_Service(t.tx) == SVC_GMRS;
	s_link.f = TXR_Freq();
	s_link.mark = ham(s_link.f);
	if (!TXT_Send(&s_link, text, now, gmrs ? 1u : TXT_Tries(&s_link, now)))
		return "Wait: one is going out";
	m = add(true);
	wx_strcpy(m->text, text, sizeof m->text);
	m->id = s_link.my_id;
	m->st = TXM_SENDING;
	m->max = TXT_OutMax(&s_link);
	s_out = s_last = (int8_t)(s_n - 1u);
	s_out_f = TXR_Freq();
	return 0;
}

/* (0.2.0) from the phone, or any screen but TEXT's: the same rules, and the receiver stays on the shown side until the
 * text has its result (scan.c DW_On) */
const char *TXR_PhoneSend(const char *text)
{
	const char *why;

	if (!s_app) {
		if (APPS2_HoldsRadio())
			return "Close the radio's app";
		if (SCAN_On())
			SCAN_Stop();
		if (gListen != gActive) {
			gListen = gActive;
			DW_Reset();
			APP_Retune();
		}
	}
	why = TXR_Send(text);
	return why;
}

bool TXR_Out(void) { return s_out >= 0; }

bool TXR_Stop(void)
{
	if (s_out < 0)
		return false;
	stop_out();
	return true;
}

uint8_t TXR_State(void)
{
	if (s_ts >= TS_ID_LEAD && s_ts <= TS_ID_END)
		return TXR_ID;
	if (s_ts)
		return TXR_SENDING;
	if (s_rx_on)
		return TXR_RECEIVING;
	return s_armed ? TXR_LISTEN : TXR_IDLE;
}

/* the screen waits while a packet comes in (a word every 35.6 ms, read one at a time) and while the ID is keyed (its
 * timing), so a long redraw can't get in between; not in the ID's lead-in (carrier only: "Sending ID" is drawn then) */
bool TXR_Hold(void)
{
	return s_rx_on || (s_ts && ((s_ts != TS_WAIT && s_ts != TS_ID_LEAD) || s_gmrs));   /* GMRS: not at all while keyed */
}

/* ------------------------------------------------------------------------------------------- the name tag (who.c)
 * Inside the voice transmission, after PTT is let go (and after the roger): the sub-audio and the microphone off, 30 ms,
 * the packet (0.96 s), 60 ms of carrier: 1.05 s. A simplex side on a ham band only: a repeater's audio filters would
 * spoil it. app.c ends the transmission after it, or at once when PTT is pressed again, at the time-out, on cable bytes. */
#define TAG_MS 1300u                      /* that much of the time-out has to be left */

bool TXR_TagBegin(uint8_t side, uint32_t talked)
{
	const WxTune *t = &gSide[side & 1u].t;

	if (talked < 500u || talked + TAG_MS > APP_TotMs() || t->tx != t->rx || !ham(t->tx) || !WHO_Tag(s_pkt[0], s_link.my_id))
		return false;
	if (!s_saved) {                       /* the modem's registers as they were: put back at the next tick (or it listens) */
		for (int i = 0; i < 9; i++)
			s_orig[i] = R(MODEM_REGS[i]);
		s_saved = true;
	}
	BK4819_CssOff();
	s_mic = R(0x7D);
	BK4819_SetMicGain(0);
	s_data_in = false;
	s_pk = 0;
	data_in();
	s_t = SYSTEM_Ms();
	s_ts = TS_LEAD;
	s_tag = true;
	return true;
}

bool TXR_TagTick(void)
{
	uint32_t now = SYSTEM_Ms();

	switch (s_ts) {
	case TS_LEAD:
		if (now - s_t < 30u)
			break;
		send_packet();
		s_t = now;
		s_ts = TS_WAIT;
		break;
	case TS_WAIT:
		if ((BK4819_TakeFlags(0x8000u) & 0x8000u) || now - s_t >= 1200u) {
			W(0x59, 0x00F8);
			s_t = now;
			s_ts = TS_TAIL;
		}
		break;
	default:
		return s_tag && now - s_t < 60u;
	}
	return true;
}

void TXR_TagEnd(void)                     /* the voice set-up back, before the transmitter goes off (app.c tx_end) */
{
	if (!s_tag)
		return;
	data_out();
	W(0x7D, s_mic);
	s_ts = TS_OFF;
	s_tag = s_data_out = false;
}

/* PTT comes before a relay's repeat, and on home before the closing ID, which may start minutes after the last text (cut
 * short it is still owed, and goes later) */
bool TXR_Yields(void)
{
	return s_ts != TS_OFF && (s_what == TXO_RELAY || (s_what == TXO_ID && UI_Now() == SCR_MAIN));
}

void TXR_VoiceTx(void)
{
	if (s_saved || s_armed)
		modem_off();                      /* TXR_Tick sets it up again after the voice (WR_Tunes moves) */
	s_mute_win = false;
	WR_DataMute(false);
}

void TXR_Abort(void)
{
	if (s_ts)
		tx_finish(SYSTEM_Ms(), 0);
	else
		APP_DataTxEnd();
}

void TXR_Init(void)
{
	uint32_t seed = SYSTEM_Ms();

	store_load();
	for (int i = 0; i < 8; i++)           /* the receiver's noise for the random start */
		seed = seed * 31u + BK4819_GetRSSI() + (uint32_t)BK4819_GetNoise() * 7u;
	TXT_Init(&s_link, gTxr.id, seed ^ ((uint32_t)gTxr.id << 24), gTxr.learned_ok ? gTxr.learned : TXT_DEFAULT_OFFSET);
	if (s_link.my_id != gTxr.id) {
		gTxr.id = s_link.my_id;
		TXR_SaveSoon();
	}
}
