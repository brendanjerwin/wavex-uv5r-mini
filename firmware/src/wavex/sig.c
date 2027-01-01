/* WaveX Mini / wavexradio.com: what the signalling apps share (sig.h): their settings, their working state, the FSK
 * modem, the screens' parts, the line editor and the dispatch from apps2.c. Our own code. */
#include "wavex/sig.h"
#include "wavex/proglink.h"
#include "wavex/mtap.h"
#include "wavex/txp.h"
#include "app/scratch.h"
#include "driver/bk4819.h"
#include "driver/extflash.h"
#include "driver/keyboard.h"
#include "driver/system.h"
#include "store/settings.h"

#define R(r)    BK4819_ReadRegister(r)
#define W(r, v) BK4819_WriteRegister(r, (uint16_t)(v))

_Static_assert(SIG_MEM_OFF + SIG_MEM_LEN <= SCRATCH_LEN, "the signalling apps' state doesn't fit the scratch block");

/* ============================================================================================ the settings */
SigSet gSig;
static bool s_loaded, s_dirty, s_foreign;

#define ST_SLOTS  (4096u / SIG_REC)

static bool ours(const uint8_t *r) { return r[0] == 'W' && r[1] == 'S'; }

static bool blank(const uint8_t *r)
{
	for (unsigned i = 0; i < SIG_REC; i++)
		if (r[i] != 0xFF)
			return false;
	return true;
}

static void store_load(void)
{
	uint8_t r[SIG_REC];

	s_loaded = true;
	SIG_Defaults(&gSig);
	s_foreign = false;
	if (!APP_MemoryOk())
		return;
	for (unsigned k = 0; k < ST_SLOTS; k++) {
		EXTFLASH_Read(SIG_SECTOR + k * SIG_REC, r, SIG_REC);
		if (blank(r))
			continue;
		if (!ours(r)) {                  /* someone else's bytes in the sector: never written by us */
			s_foreign = true;
			SIG_Defaults(&gSig);
			return;
		}
		SIG_Unpack(r, &gSig);            /* the newest good one is the last read */
	}
}

static void store_save(void)
{
	uint8_t r[SIG_REC];
	unsigned k;

	if (BATT_Empty() || APP_Transmitting())   /* later (the next app left), or never */
		return;
	s_dirty = false;
	if (s_foreign || !APP_MemoryOk())
		return;
	for (k = 0; k < ST_SLOTS; k++) {
		EXTFLASH_Read(SIG_SECTOR + k * SIG_REC, r, SIG_REC);
		if (blank(r))
			break;
		if (!ours(r)) {
			s_foreign = true;
			return;
		}
	}
	if (k == ST_SLOTS) {                 /* full (and all ours): the log starts again */
		if (EXTFLASH_Erase4K(SIG_SECTOR))
			return;
		k = 0;
	}
	SIG_Pack(r, &gSig);
	EXTFLASH_Program(SIG_SECTOR + k * SIG_REC, r, SIG_REC);
}

/* (0.2.0) for the phone's position (phlink.c) and the CPS (proglink.c, the whole record): there without an app open, and
 * kept at once */
void SIG_Load(void)
{
	if (!s_loaded)
		store_load();
}

void SIG_Keep(void)
{
	s_dirty = true;
	store_save();
}

void SIG_GetRec(uint8_t r[SIG_REC])
{
	SIG_Load();
	SIG_Pack(r, &gSig);
}

bool SIG_PutRec(const uint8_t r[SIG_REC])
{
	SigSet n;

	SIG_Load();
	if (!SIG_Unpack(r, &n))
		return false;
	for (unsigned i = 0; i < sizeof n.aprs_cmt; i++) {       /* only what the editor can type */
		if (!n.aprs_cmt[i])
			break;
		if (n.aprs_cmt[i] < 32 || n.aprs_cmt[i] > 126)
			n.aprs_cmt[i] = '?';
	}
	gSig = n;
	SIG_Keep();
	return true;
}

void SIG_Changed(void) { s_dirty = true; }

/* ============================================================================================ working state */
static uint8_t  s_mem_owner;
static uint16_t s_mem_size;
static uint32_t s_mem_sum;

static uint32_t mem_sum(uint16_t n)    /* FNV-1a */
{
	const uint8_t *p = gScratch + SIG_MEM_OFF;
	uint32_t h = 2166136261u;

	for (unsigned i = 0; i < n; i++)
		h = (h ^ p[i]) * 16777619u;
	return h ^ n;
}

void *SIG_Mem(uint8_t owner, uint16_t size)
{
	uint8_t *p = gScratch + SIG_MEM_OFF;

	if (size > SIG_MEM_LEN)
		size = SIG_MEM_LEN;
	if (owner != s_mem_owner || size != s_mem_size || mem_sum(size) != s_mem_sum) {
		for (unsigned i = 0; i < size; i++)
			p[i] = 0;
		s_mem_owner = owner;
		s_mem_size = size;
	}
	s_mem_sum = ~mem_sum(size);          /* in use: not to be trusted until it is left (mem_leave) */
	return p;
}

static void mem_leave(void)
{
	if (s_mem_owner)
		s_mem_sum = mem_sum(s_mem_size);
}

/* ============================================================================================ the FSK modem */
static const uint8_t MREG[10] = { 0x58, 0x59, 0x5A, 0x5B, 0x5C, 0x5D, 0x5E, 0x70, 0x71, 0x72 };
static uint16_t s_orig[10];
static bool     s_saved, s_armed;
static uint16_t s_tunes;
static SigModem s_m;

void SIG_ModemRestart(void)
{
	W(0x59, 0x4000u | s_m.r59);          /* the receive FIFO cleared */
	W(0x59, s_m.r59);
	BK4819_TakeFlags(BK4819_INT_FSK_RX);
	W(0x59, 0x1000u | s_m.r59);          /* receiving */
}

static void modem_apply(void)
{
	W(0x70, s_m.r70);
	W(0x71, s_m.r71);
	W(0x72, s_m.r72);
	W(0x58, s_m.r58);
	W(0x5A, s_m.r5a);
	W(0x5B, s_m.r5b);
	W(0x5C, s_m.r5c);
	W(0x5D, s_m.r5d);
	W(0x5E, s_m.r5e);
	W(0x3F, R(0x3F) | BK4819_INT_FSK_RX);
	SIG_ModemRestart();
}

static bool same_modem(const SigModem *a, const SigModem *b)
{
	const uint16_t *p = (const uint16_t *)a, *q = (const uint16_t *)b;

	for (unsigned i = 0; i < sizeof *a / 2u; i++)
		if (p[i] != q[i])
			return false;
	return true;
}

/* every tick while an app wants the modem: TEXT lets it go at its next tick once an app here is shown (it stops
 * listening while APPS2_HoldsRadio() is true, txtradio.c); until TEXT is idle nothing is touched. Set up again after
 * every receive set-up (WR_Tunes: a transmission's end retunes) and if anything wrote over it. */
bool SIG_ModemOn(const SigModem *m)
{
	if (APP_Transmitting())
		return false;
	if (!s_saved) {
		if (TXR_State() != TXR_IDLE)
			return false;
		for (unsigned i = 0; i < sizeof MREG; i++)
			s_orig[i] = R(MREG[i]);
		s_saved = true;
		s_armed = false;
	}
	if (!s_armed || !same_modem(m, &s_m) || WR_Tunes() != s_tunes || R(0x58) != m->r58
	    || (R(0x3F) & BK4819_INT_FSK_RX) != BK4819_INT_FSK_RX) {
		s_m = *m;
		modem_apply();
		s_armed = true;
		s_tunes = WR_Tunes();
	}
	return true;
}

bool SIG_ModemReady(void) { return s_saved && s_armed; }

void SIG_ModemOff(void)
{
	if (s_saved) {
		for (unsigned i = 0; i < sizeof MREG; i++)
			W(MREG[i], MREG[i] == 0x59u ? (uint16_t)(s_orig[i] & 0x07FFu) : s_orig[i]);
		W(0x3F, R(0x3F) & (uint16_t)~BK4819_INT_FSK_RX);
		BK4819_TakeFlags(BK4819_INT_FSK_RX);
		s_saved = false;
	}
	s_armed = false;
}

uint16_t SIG_ModemFlags(void) { return BK4819_TakeFlags(BK4819_INT_FSK_RX); }
uint16_t SIG_ModemWord(void) { return R(0x5F); }

/* ============================================================================================ the transmitter */
static bool     s_txon, s_tone;
static uint16_t s_mic;
static uint32_t s_tx_t0;

void SIG_TxIn(SigTxIn *in, const WxTune *t, uint32_t ms)
{
	in->f = t->tx;
	in->gate = WR_TxRefusal(t);
	in->armed = APP_PttArmed();
	in->cable = APP_CableBusy();
	in->busy_tx = APP_Transmitting();
	in->flat = BATT_Empty();
	in->busy = gStock.raw[SET_BCL] && (WR_Open() || WR_Carrier());   /* busy lock, as PTT (the receiver is on t's side) */
	in->ms = ms;
	in->tot = APP_TotMs();
}

const char *SIG_TxBegin(const WxTune *t)
{
	const char *why;

	if (s_txon)
		return "Already sending";
	why = APP_DataTxBegin(t);          /* the transmit gate and PTT's refusals; the FM radio closes for it */
	if (why)
		return why;
	s_mic = R(0x7D);
	BK4819_SetMicGain(0);              /* nothing of the room goes out with the tones */
	s_txon = true;
	s_tone = false;
	s_tx_t0 = SYSTEM_Ms();
	return 0;
}

void SIG_TxTone(uint16_t hz)
{
	if (!s_txon)
		return;
	if (!hz) {
		if (s_tone)
			W(0x70, 0x0000);           /* tone 1 off, the tone path kept: silence (the microphone stays out) */
		return;
	}
	if (!s_tone) {
		WR_TxTone(hz);                 /* tone 1 at hz, REG_30 in tone mode (the microphone out), on */
		s_tone = true;
	} else {
		W(0x71, BK4819_ToneWord(hz));
		W(0x70, 0xBC00);
	}
}

void SIG_TxEnd(void)
{
	if (!s_txon)
		return;
	s_txon = false;
	if (APP_DataTx()) {                /* still ours (app.c didn't end it itself) */
		if (s_tone)
			WR_TxTone(0);
		W(0x7D, s_mic);
		APP_DataTxEnd();               /* unkeyed; the receiver set up again */
	}
	s_tone = false;
}

bool SIG_TxOn(void) { return s_txon; }
uint32_t SIG_TxMs(void) { return SYSTEM_Ms() - s_tx_t0; }

const char *SIG_TxWatch(void)
{
	if (!s_txon)
		return 0;
	if (!APP_DataTx()) {               /* app.c ended it (the power switch, an empty battery): nothing more to do */
		s_txon = s_tone = false;
		return "TX ended";
	}
	if (APP_CableBusy())
		return "Cable busy: no TX";
	if (SYSTEM_Ms() - s_tx_t0 >= APP_TotMs())
		return "TX time-out";
	return 0;
}

/* ============================================================================================ the screens' parts */
int SIG_Digit(uint8_t k)
{
	switch (k) {
	case KEY_0: return 0;
	case KEY_1: return 1;
	case KEY_2: return 2;
	case KEY_3: return 3;
	case KEY_4: return 4;
	case KEY_5: return 5;
	case KEY_6: return 6;
	case KEY_7: return 7;
	case KEY_8: return 8;
	case KEY_9: return 9;
	default:    return -1;
	}
}

void SIG_Freq(char *b, uint32_t f)     /* MHz: three decimals, or as many as it needs (446.00625, 462.5625) */
{
	int n, dot = 0;

	wx_freq(b, f);                       /* "146.52000" */
	n = wx_strlen(b);
	while (b[dot] && b[dot] != '.')
		dot++;
	while (n > dot + 4 && b[n - 1] == '0')
		b[--n] = 0;
}

void SIG_Age(char *b, uint32_t ms)
{
	uint32_t s = ms / 1000u;

	if (s < 60u) {
		wx_dec(b, s, 0);
		wx_cat(b, "s");
	} else if (s < 3600u) {
		wx_dec(b, s / 60u, 0);
		wx_cat(b, "m");
	} else {
		wx_dec(b, s / 3600u > 99u ? 99u : s / 3600u, 0);
		wx_cat(b, "h");
	}
}

void SIG_Hex4(char *b, uint16_t v)
{
	for (int i = 0; i < 4; i++)
		b[i] = "0123456789ABCDEF"[v >> (12 - 4 * i) & 15u];
	b[4] = 0;
}

void SIG_Head(const char *left, const char *state, uint16_t col)
{
	gfx_text_fit(&F_SMALLB, 4, 23, 66, left, C_TEXT);
	if (state) {
		int w = gfx_text_w(&F_SMALL, state);
		gfx_text(&F_SMALL, 124 - w, 23, state, col);
		gfx_disc16((124 - w - 5) * 16 + 8, 19 * 16 + 8, 40, col);
	}
	gfx_fill(4, 26, 120, 1, C_HAIR);
}

void SIG_Empty(uint8_t icon, uint16_t col, const char *l1, const char *l2, const char *l3)
{
	gfx_rrect(SIG_LIST_X, 33, 122, 72, 10, C_CARD);
	gfx_tile(icon, 54, 39, 20, 12, col);
	gfx_text_c(&F_ROW, 64, 75, l1, C_TEXT);
	if (l2)
		gfx_text_c(&F_SMALL, 64, 88, l2, C_DIM);
	if (l3)
		gfx_text_c(&F_SMALL, 64, 99, l3, C_DIM2);
}

/* ============================================================================================ the line editor */
static Mtap        s_ed;
static bool        s_ed_on;
static char       *s_ed_buf;
static uint8_t     s_ed_max, s_ed_kind;
static const char *s_ed_title, *s_ed_note;
static void      (*s_ed_done)(void);

void SIG_EdOpen(const char *title, char *buf, uint8_t max, uint8_t kind, const char *note, void (*done)(void))
{
	s_ed_title = title;
	s_ed_buf = buf;
	s_ed_max = max > MTAP_MAX ? (uint8_t)MTAP_MAX : max;
	s_ed_kind = kind;
	s_ed_note = note;
	s_ed_done = done;
	MTAP_Init(&s_ed);
	MTAP_Set(&s_ed, buf);
	if (kind == SED_NUM)
		MTAP_Mode(&s_ed, MTAP_123);
	s_ed_on = true;
}

bool SIG_EdOn(void) { return s_ed_on; }

static void ed_draw(void)
{
	char b[12];
	int end, start = 0;

	UI_Title(s_ed_title ? s_ed_title : "Edit");
	gfx_rrect(SIG_LIST_X, 38, 122, 24, 10, C_CARD);
	while (s_ed.s[start] && gfx_text_w(&F_ROW, s_ed.s + start) > 106)
		start++;                         /* a long line: its end shown */
	end = gfx_text(&F_ROW, SIG_LIST_X + 7, 54, s_ed.s + start, C_TEXT);
	if (MTAP_Choosing(&s_ed)) {
		char c[2] = { s_ed.s[s_ed.n - 1], 0 };
		int a = gfx_text_w(&F_ROW, c);
		gfx_fill(end - a, 57, a, 2, C_BLUE);
	} else
		gfx_fill(end + 1, 44, 1, 13, C_BLUE);
	wx_dec(b, s_ed.n, 0);                /* how many of how many, under the field's right end */
	wx_cat(b, " of ");
	wx_dec(b + wx_strlen(b), s_ed_max, 0);
	gfx_text_r(&F_SMALL, SIG_LIST_X + 118, 73, b, C_DIM2);
	if (s_ed_note)
		gfx_text_c(&F_SMALL, 64, 86, s_ed_note, C_DIM);
	gfx_text_c(&F_SMALL, 64, 100, s_ed_kind == SED_NUM ? "Digits only" : "2-9 letters  1 . / ?  0 space", C_DIM2);
	gfx_text_c(&F_SMALL, 64, 111, s_ed.mode == MTAP_123 ? "* delete   # letters" : "* delete   # digits", C_DIM2);
	UI_Hint("MENU save   EXIT cancel");
}

static void ed_key(uint8_t k, bool lng)
{
	int d = SIG_Digit(k);

	if (d >= 0) {
		MTAP_Key(&s_ed, (uint8_t)d, SYSTEM_Ms());
		if (s_ed.n > s_ed_max)
			MTAP_Del(&s_ed);
		return;
	}
	switch (k) {
	case KEY_STAR:
		if (lng)
			MTAP_Clear(&s_ed);
		else
			MTAP_Del(&s_ed);
		break;
	case KEY_HASH:
		if (!lng)
			MTAP_Mode(&s_ed, s_ed.mode == MTAP_ABC ? MTAP_123 : MTAP_ABC);
		break;
	case KEY_MENU:
		MTAP_Commit(&s_ed);
		while (s_ed.n && s_ed.s[s_ed.n - 1] == ' ')
			MTAP_Del(&s_ed);             /* spaces at the end go */
		if (s_ed_kind == SED_CALL && s_ed.n && !TXP_CallOk(s_ed.s)) {
			UI_Note("A-Z, 0-9, / and a digit", C_ORANGE);
			break;
		}
		wx_strcpy(s_ed_buf, s_ed.s, s_ed_max + 1);
		s_ed_on = false;
		if (s_ed_done)
			s_ed_done();
		break;
	case KEY_EXIT:
		s_ed_on = false;
		break;
	default:
		break;
	}
}

/* ============================================================================================ the dispatch */
static const SigApp *app_of(Screen_t s)
{
	switch (s) {
	case SCR_SIGNALS: return &SIG_APP_SIGNALS;
	case SCR_DTMF:    return &SIG_APP_DTMF;
	case SCR_APRS:    return &SIG_APP_APRS;
	default:          return 0;
	}
}

bool SIG_Owns(Screen_t s) { return app_of(s) != 0; }

/* these apps have the receiver while shown, on the shown side unless the app tunes it (no dual watch, no scan, no TEXT
 * in the background: APPS2_HoldsRadio) */
bool SIG_HoldsRadio(void) { return app_of(UI_Now()) != 0; }

void SIG_Open(Screen_t s)
{
	const SigApp *a = app_of(s);

	if (!a)
		return;
	if (!s_loaded)
		store_load();
	s_ed_on = false;
	SCAN_Stop();
	WR_Monitor(false);
	gListen = gActive;
	APP_Retune();
	a->open();
}

void SIG_Close(Screen_t s)
{
	const SigApp *a = app_of(s);

	if (!a)
		return;
	s_ed_on = false;
	a->close();
	SIG_TxEnd();                         /* (the apps end their own; this is the net under them) */
	SIG_ModemOff();
	WR_Mute(false);
	gListen = gActive;
	DW_Reset();
	APP_Retune();
	mem_leave();
	if (s_dirty)
		store_save();
}

void SIG_Draw(Screen_t s)
{
	const SigApp *a = app_of(s);

	if (!a)
		return;
	if (s_ed_on)
		ed_draw();
	else
		a->draw();
}

uint16_t SIG_Every(Screen_t s)
{
	const SigApp *a = app_of(s);

	return !a ? 100u : s_ed_on ? 100u : a->every;
}

void SIG_Tick(Screen_t s)
{
	const SigApp *a = app_of(s);

	if (!a)
		return;
	if (s_ed_on)
		MTAP_Tick(&s_ed, SYSTEM_Ms());
	a->tick();
}

void SIG_Key(Screen_t s, uint8_t k, bool lng, bool rpt)
{
	const SigApp *a = app_of(s);

	if (!a) {
		if (k == KEY_EXIT)
			UI_Back();
		return;
	}
	if (s_ed_on)
		ed_key(k, lng);
	else
		a->key(k, lng, rpt);
}

bool SIG_Hold(void)
{
	const SigApp *a = app_of(UI_Now());

	return a && a->hold && a->hold();
}

uint32_t SIG_Where(void)
{
	const SigApp *a = app_of(UI_Now());

	return a && a->where ? a->where() | (s_ed_on ? 0x80000000u : 0u) : 0u;
}
