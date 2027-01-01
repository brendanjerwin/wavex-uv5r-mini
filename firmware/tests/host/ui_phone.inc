/* 0.2.0: Bluetooth's calls (bt/bt.h) for the screens on the PC, and PHONE's screens (phone.c). */
#include "wavex/ext.h"
static bool h_bt_on, h_bt_link, h_bt_pairable, h_bt_fail;
static int32_t h_bt_key = -1;
static BT_PairState_t h_bt_st;
static BT_ReceiveHandler_t h_bt_rx;
void BTLE_Tick(void) { }
bool BTLE_IsOn(void) { return h_bt_on; }
void BT_Private(bool on) { (void)on; }
void BT_Init(BT_ReceiveHandler_t rx) { h_bt_rx = rx; h_bt_on = rx && !h_bt_fail; if (!rx) h_bt_link = false; }
bool BT_IsConnected(void) { return h_bt_link; }
int  BT_Send(const uint8_t *d, uint16_t n) { (void)d; (void)n; return h_bt_link ? 0 : -1; }
int  BT_SendStart(const uint8_t *d, uint16_t n) { (void)d; return h_bt_link ? (n > 20 ? 20 : n) : -1; }
void BT_SetPairable(bool on) { h_bt_pairable = on; }
bool BT_Pairable(void) { return h_bt_pairable; }
void BT_Quiet(bool on) { (void)on; }
BT_PairState_t BT_PairState(void) { return h_bt_st; }
int32_t BT_Passkey(void) { return h_bt_key; }
bool BT_GetAddress(uint8_t a[6]) { for (int i = 0; i < 6; i++) a[i] = (uint8_t)(0xC0 + i * 11); return h_bt_on; }
void FMGLUE_Lend(bool on) { (void)on; }
void CRASH_Tick(uint32_t ms) { (void)ms; }
void CRASH_CleanOff(void) { }
bool CRASH_Safe(void) { return false; }
uint32_t FMRX_TimerRate(void) { return 0; }
void SYSTEM_SetTicksPerSec(uint32_t t) { (void)t; }
void SYSTEM_WaitUs(uint32_t us) { (void)us; }
void TXR_Phone(bool on) { (void)on; }
void APP_Beep(void) { }
const char *TXR_PhoneSend(const char *t) { return TXR_Send(t); }

static void ph_ticks(int n) { while (n--) { now_ms += 10; PHONE_Tick(); } }
static void ph_down(int n) { while (n--) key(KEY_DOWN); }
static void ph_check(bool c, const char *what) { printf("%s phone: %s\n", c ? "ok  " : "FAIL", what); if (!c) fails++; }

/* a frame from the phone (docs/PHONE-LINK.md) */
#include "wavex/proglink.h"
static void ph_frame(uint8_t type, const uint8_t *p, uint8_t n)
{
	uint8_t b[110] = { 0xA5, type, 1, n };
	uint16_t c;
	memcpy(b + 4, p, n);
	c = PL_Crc(0, b + 1, n + 3u);
	b[4 + n] = (uint8_t)c;
	b[5 + n] = (uint8_t)(c >> 8);
	for (unsigned i = 0; i < n + 6u; i += 20)
		h_bt_rx(b + i, (uint16_t)(n + 6u - i > 20 ? 20 : n + 6u - i));
	ph_ticks(3);
}

static void phone_shots(void)
{
	uint8_t was = gSide[0].mode;
	uint32_t f = gSide[0].freq;

	gSide[0].mode = MODE_VFO;
	gSide[0].freq = 14652000;
	APP_SideChanged(0);
	gX.bt_flags = 0;
	UI_Go(SCR_PHONE); settle(1); shot("p0-phone-off");
	key(KEY_MENU);
	ph_check(PHONE_Wanted() && !PHONE_On(), "MENU switches it on, the main loop starts it");
	settle(1); shot("p1-phone-starting");
	ph_ticks(2);
	ph_check(PHONE_On() && h_bt_pairable, "started; the first time it is open for pairing");
	settle(1); shot("p2-phone-pairing-open");
	key(KEY_DOWN); key(KEY_MENU); settle(1); shot("p3-phone-pair");
	key(KEY_EXIT); UI_Go(SCR_MAIN);
	h_bt_key = 40719; h_bt_st = BT_PAIR_PAIRING; ph_ticks(2);
	ph_check(UI_Now() == SCR_PHONE, "the digits come up by themselves from home");
	settle(1); shot("p4-phone-digits");
	h_bt_key = -1; h_bt_st = BT_PAIR_PAIRED; h_bt_link = true; ph_ticks(3);
	ph_check(!h_bt_pairable && (gX.bt_flags & 1u), "paired: the window shut, remembered");
	settle(1); shot("p5-phone-connected");
	ph_frame(11, (const uint8_t[]){ 0, 0, 0, 0, 0 }, 5);
	ph_check(gSide[0].freq > 14652000, "channel up from the phone steps the VFO");
	ph_frame(11, (const uint8_t[]){ 2, 0x31, 0x8D, 0xA8, 0x02 }, 5);
	ph_check(gSide[0].freq == 44600625, "446.00625 from the phone");
	ph_frame(11, (const uint8_t[]){ 2, 1, 0, 0, 0 }, 5);
	ph_check(gSide[0].freq == 44600625, "10 Hz is refused");
	settle(1); shot("p6-phone-did");
	ph_down(3); settle(1); shot("p7-phone-list-end");
	key(KEY_MENU); settle(1); shot("p8-phone-how-to");
	key(KEY_MENU); settle(1); shot("p9-phone-code");
	key(KEY_EXIT); key(KEY_EXIT);	/* the code, the page of words */
	/* the window's time is up; pairing failed */
	key(KEY_UP); key(KEY_UP); key(KEY_MENU);
	h_bt_st = BT_PAIR_NONE; h_bt_link = false; ph_ticks(12100);
	ph_check(!h_bt_pairable, "after two minutes the window shuts");
	settle(1); shot("pa-phone-time-up");
	h_bt_st = BT_PAIR_FAILED; settle(1); shot("pb-phone-failed");
	key(KEY_EXIT);
	/* the FM radio takes over, and gives back */
	m_fm = FM_PLAY; ph_ticks(3); settle(1); shot("pc-phone-waits-for-fm");
	ph_check(!PHONE_On() && PHONE_Wanted(), "it waits while FM is on");
	m_fm = FM_OFF; ph_ticks(3);
	ph_check(PHONE_On(), "and comes back");
		PHONE_Set(false); ph_ticks(3); ph_check(!PHONE_On(), "off");
	h_bt_fail = true; PHONE_Set(true); ph_ticks(3); settle(1); shot("pd-phone-didnt-start");
	ph_check(!PHONE_Wanted(), "a start that fails says so and stays off");
	h_bt_fail = false;
	/* the longest call sign */
	{
		char c[TXR_CALL_MAX + 1];
		strcpy(c, gTxr.call);
		strcpy(gTxr.call, "WW0WWW/MMM");
		PHONE_Set(true); ph_ticks(3);
		UI_Go(SCR_PHONE); key(KEY_DOWN); key(KEY_MENU); settle(1); shot("pe-phone-pair-long-call");
		PHONE_Set(false); ph_ticks(3);
		strcpy(gTxr.call, c);
	}
	gSide[0].mode = was; gSide[0].freq = f; APP_SideChanged(0);
	UI_Go(SCR_MAIN);
}
