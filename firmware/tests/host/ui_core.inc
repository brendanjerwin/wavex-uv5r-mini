/* 0.2.0's CAN'T TALK?, DOCTOR, simple mode, the emergency card, Settings > Keys and the battery, drawn on the PC
 * (ui_host.c includes this). Every text's box is checked against its neighbours (tshot). */
#include "wavex/ext.h"
#include "wavex/blifel.h"
#include "wavex/docl.h"
uint8_t SCAN_Busy(void) { return s_scan ? 3 : 0; }
bool APP_LightOn(void) { return true; }
static uint8_t co_poll = KEY_INVALID;
KEY_Code_t KEYBOARD_Poll(void) { return (KEY_Code_t)co_poll; }

static uint16_t co_t;
static uint16_t co_tone(uint32_t f) { (void)f; return co_t; }
/* the radio held next to it: its frequency (0: quiet) and its tone */
static void co_count(uint32_t f, uint16_t tone)
{
	m_count_f = f;
	co_t = tone;
	m_tone = co_tone;
}

static void co_run(int ms)
{
	for (int t = 0; t < ms; t += 10) {
		now_ms += 10;
		UI_Tick();
	}
}

static void co_match(const char *name, uint32_t f, uint16_t tone)
{
	r_open = true;
	r_dbm = -50;
	UI_Go(SCR_MATCH);
	co_count(f, tone);
	co_run(9000);
	tshot(name);
	r_open = false;
	r_dbm = -130;
}

static void core_shots(void)
{
	UI_Go(SCR_MAIN);
	reset();
	gX.simple_on = 0;
	/* ---- can't talk? */
	UI_Go(SCR_MATCH);
	co_count(0, 0);
	co_run(200);
	tshot("c0-match-looking");
	co_count(46256250, 0);
	r_open = true; r_dbm = -48;
	co_run(2100);
	tshot("c0a-match-tone");
	r_open = false;
	gSide[0].rx_tone = gSide[0].tx_tone = 1000;
	side_tune(0);
	co_match("c1-match-tone-differs", 14652000, 1413);
	co_match("c1a-match-no-tone", 14652000, 0);
	co_match("c1b-match-freq", 46256250, 1413);
	gSide[0].rx_tone = gSide[0].tx_tone = 0;
	side_tune(0);
	co_match("c1c-match-same", 14652000, 0);
	gSide[0].freq = 14694000;
	side_tune(0);
	co_match("c1d-match-rpt-input", 14634000, 1035);
	key(KEY_MENU);                                    /* and fixed */
	uq_check(UI_Now() == SCR_MAIN && gSide[0].mode == MODE_VFO && gSide[0].t.tx == 14634000 && gSide[0].t.rx == 14694000 && gSide[0].t.tx_tone == 1035,
	         "can't talk?: MENU gives the VFO the repeater's offset and tone");
	settle(2);
	tshot("c1e-match-fixed");
	co_match("c1f-match-direct", 14694000, 1035);
	gSide[0].mode = MODE_CH; gSide[0].ch = 5;        /* a channel: the VFO gets the values, the channel stays */
	side_tune(0);
	co_match("c1g-match-channel", 14760000, 1413);
	key(KEY_MENU);                                    /* 0.2.2: only the tone differs: into the channel */
	uq_check(gSide[0].mode == MODE_CH && gSide[0].ch == 5 && cht_on && cht_tx == 1413 && cht_rx != 1000,
	         "can't talk?: on a channel, only the tone wrong: MENU puts it into the channel");
	co_match("c1i-match-channel-freq", 46256250, 1413);
	key(KEY_MENU);
	uq_check(gSide[0].mode == MODE_VFO && gSide[0].t.rx == 46256250, "can't talk?: another frequency: the VFO, never the channel");
	gSide[0].mode = MODE_CH; gSide[0].ch = 5;
	side_tune(0);
	co_match("c1j-match-channel", 14760000, 1413);
	key(KEY_HASH);
	uq_check(gSide[0].mode == MODE_VFO && gSide[0].t.tx_tone == 1413 && gSide[0].t.tx == 14760000, "can't talk?: from a channel: into the VFO");
	co_count(0, 0);

	for (int i = 0; i < DC_COUNT; i++) {              /* every explanation fits its four lines */
		const char *t = DOC_TEXT[i].why;
		int lines = 1, x = 0;
		while (t && *t) {
			char w[24];
			int n = 0, k;
			while (t[n] && t[n] != ' ' && n < 23) { w[n] = t[n]; n++; }
			w[n] = 0;
			k = gfx_text_w(&F_SMALL, w);
			if (x && x + 4 + k > 108) { lines++; x = k; } else x += (x ? 4 : 0) + k;
			t += n;
			while (*t == ' ') t++;
		}
		if (lines > 4) { printf("FAIL doctor: \"%s\" takes %d lines\n", DOC_TEXT[i].title, lines); fails++; }
		if (gfx_text_w(&F_SMALLB, DOC_TEXT[i].title) > 92) { printf("FAIL doctor: title %s\n", DOC_TEXT[i].title); fails++; }
	}
	/* ---- doctor: a page for each finding, one after the other */
	reset();
	gTxr.receipts = true;
	strcpy(gTxr.call, "N0CALL");
	gSide[0].power = 0;
	side_tune(0);
	UI_Go(SCR_DOCTOR);
	settle(2);
	tshot("c2-doctor-good");
	r_calib = false; r_batt = 14; gWxVolume = 0; gLocked = true; gWxReverse = true; m_range = TXRANGE_LISTEN; gOwn.range_set = 1;
	gStock.raw[SET_SQUELCH] = 8; gStock.raw[SET_BCL] = 1; gStock.raw[SET_DUAL_WATCH] = 1; gStock.raw[SET_BACKLIGHT] = 0;
	gTxr.receipts = false; gTxr.call[0] = 0; r_mon = true;
	gX.key_fn[KEYF_PTTB] = KF_SCAN;
	gSide[0].rx_tone = 1000;
	side_tune(0);
	for (int i = 0; i < 24; i++) {
		char n[32];
		snprintf(n, sizeof n, "c3-doctor-%02d", i);
		tshot(n);
		key(KEY_DOWN);
	}
	gWxReverse = false; m_range = TXRANGE_HAM; r_calib = true; gStock.raw[SET_SQUELCH] = 3; r_mon = false; gWxVolume = 10;
	gX.key_fn[KEYF_PTTB] = 0; gLocked = false; r_batt = 84;
	gSide[0].rx_tone = 0; gSide[0].freq = 14694000; gSide[0].power = 1;
	gStock.raw[SET_BCL] = 0; gTxr.receipts = true; strcpy(gTxr.call, "N0CALL"); gStock.raw[SET_DUAL_WATCH] = 0;
	side_tune(0);
	UI_Go(SCR_DOCTOR);
	settle(1);
	tshot("c4-doctor-no-offset");
	key(KEY_MENU);
	uq_check(gSide[0].t.tx == 14634000, "doctor: MENU adds the repeater's offset");
	settle(1);
	tshot("c4a-doctor-no-tone");
	key(KEY_MENU);
	uq_check(UI_Now() == SCR_SETTINGS, "doctor: MENU opens the tone page");
	settle(1);
	shot("c4b-doctor-tone-page");
	key(KEY_EXIT);
	uq_check(UI_Now() == SCR_DOCTOR, "doctor: EXIT there comes back");
	gSide[0].freq = 30000000; gSide[0].shift = 0; side_tune(0);
	settle(1);
	tshot("c4c-doctor-not-here");

	/* ---- the emergency card */
	reset();
	UI_Go(SCR_SOS);
	settle(1);
	tshot("c5-sos-empty");
	strcpy(gX.sos[0], "ALEX SAMPLE");
	strcpy(gX.sos[1], "CALL 555-0100");
	strcpy(gX.sos[2], "ALLERGIC TO PENICILLIN.");
	settle(1);
	tshot("c5a-sos");
	key(KEY_MENU);
	settle(1);
	tshot("c5b-sos-edit");
	key(KEY_EXIT);

	/* ---- simple mode */
	for (int i = 0; i < 16; i++)
		gX.simple_ch[i] = 0xFFFF;
	UI_Go(SCR_SIMPLE);
	settle(1);
	tshot("c6-simple-setup");
	key(KEY_MENU);                                    /* no channels yet: to the list */
	settle(1);
	tshot("c6a-simple-pick");
	key(KEY_MENU); key(KEY_DOWN); key(KEY_DOWN); key(KEY_MENU); key(KEY_DOWN); key(KEY_DOWN); key(KEY_DOWN); key(KEY_MENU);
	settle(1);
	now_ms += 3000; settle(1);
	tshot("c6b-simple-picked");
	key(KEY_EXIT); key(KEY_DOWN); key(KEY_DOWN); key(KEY_MENU);
	key(KEY_1); key(KEY_2);
	settle(1);
	tshot("c6c-simple-new-code");
	key(KEY_3); key(KEY_4);
	key(KEY_DOWN); key(KEY_DOWN); key(KEY_DOWN);
	now_ms += 3000; settle(1);
	tshot("c6d-simple-setup-end");
	key(KEY_MENU); key(KEY_DOWN); key(KEY_MENU); key(KEY_DOWN); key(KEY_MENU);      /* 1.0.5: games, FM radio, squelch */
	uq_check((gX.simple_flags & 0x1C) == 0x1C && !SIMPLE_On(), "simple mode: games, FM radio and squelch allowed");
	settle(1);
	tshot("c6e-simple-allowed");
	key(KEY_DOWN); key(KEY_MENU);                      /* 1.0.6: on at each switch-on */
	uq_check(gX.simple_flags & 0x20, "simple mode: each switch-on");
	settle(1);
	tshot("c6g-simple-each");
	key(KEY_DOWN); key(KEY_DOWN); key(KEY_MENU);
	uq_check(SIMPLE_On() && UI_Now() == SCR_SIMPLE, "simple mode: on");
	key(KEY_MENU);
	settle(1); now_ms += 3000; settle(1);
	tshot("c6f-simple-more");
	key(KEY_MENU);
	uq_check(UI_Now() == SCR_GAMES, "simple mode: MENU, Games");
	key(KEY_1);
	uq_check(UI_Now() == SCR_SNAKE, "simple mode: a game");
	UI_Go(SCR_SETTINGS);
	uq_check(UI_Now() == SCR_SIMPLE, "simple mode: from a game too, nothing else opens");
	key(KEY_MENU); key(KEY_MENU); key(KEY_EXIT);
	uq_check(UI_Now() == SCR_SIMPLE, "simple mode: EXIT from the games comes back");
	key(KEY_MENU); key(KEY_DOWN); key(KEY_MENU);
	uq_check(UI_Now() == SCR_FM, "simple mode: the FM radio");
	key(KEY_EXIT);
	uq_check(UI_Now() == SCR_SIMPLE, "simple mode: EXIT from the FM radio comes back");
	{
		uint8_t was = gStock.raw[SET_SQUELCH];
		gStock.raw[SET_SQUELCH] = 9;
		key(KEY_MENU); key(KEY_DOWN); key(KEY_DOWN); key(KEY_DOWN); key(KEY_MENU);
		uq_check(gStock.raw[SET_SQUELCH] == 1, "simple mode: squelch 9, then 1 (never 0)");
		gStock.raw[SET_SQUELCH] = was;
		key(KEY_EXIT);
	}
	gX.simple_flags = 0;
	key(KEY_MENU); key(KEY_MENU);
	uq_check(UI_Now() == SCR_SIMPLE && !SIMPLE_May(SCR_GAMES) && !SIMPLE_May(SCR_FM), "simple mode: not allowed: MENU opens nothing");
	settle(1);
	now_ms += 3000; settle(1);
	tshot("c7-simple");
	UI_Go(SCR_TEXT);
	uq_check(UI_Now() == SCR_SIMPLE, "simple mode: nothing else opens a screen");
	{                                                 /* 1.0.7: quick steps say the channel, never the battery */
		uint8_t tk = gX.talk;
		uint32_t w;
		int b = 0;
		gX.talk = 0;
		gX.simple_flags = 2;
		TALK_Tick();
		for (int i = 0; i < 6; i++) {
			r_cv_n = 0;
			UI_Key(i < 3 ? KEY_DOWN : KEY_UP, false, false);
			b += r_cv_n;
			uq_check(TALK_Speaking(), "say channel: each step speaks");
			now_ms += 200;
		}
		uq_check(!b, "say channel: quick steps never say the battery");
		now_ms += 6000;
		r_cv_n = 0; TALK_Where(); uq_check(!r_cv_n, "the Speak key: the channel first");
		now_ms += 1000;
		TALK_Where(); uq_check(r_cv_n, "the Speak key again: the battery");
		now_ms += 6000; TALK_Where(); now_ms += 300;
		UI_Key(KEY_DOWN, false, false); now_ms += 300;
		r_cv_n = 0; TALK_Where(); uq_check(!r_cv_n, "the Speak key after a step: the channel");
		w = gSide[gActive].t.rx;
		now_ms += 300; gSide[gActive].t.rx += 2500;
		r_cv_n = 0; TALK_Where(); uq_check(!r_cv_n, "the Speak key on another frequency: that one");
		gSide[gActive].t.rx = w;
		UI_Key(KEY_UP, false, false);
		for (int i = 0; i < 400 && TALK_Speaking(); i++) { now_ms += 10; TALK_Tick(); }
		gX.simple_flags = 0;
		gX.talk = tk;
	}
	key(KEY_UP);
	r_open = true; r_dbm = -82;
	settle(3);
	tshot("c7a-simple-rx");
	r_open = false; r_dbm = -130; r_tx = true; r_txside = 0;
	settle(3);
	tshot("c7b-simple-tx");
	r_tx = false;
	key(KEY_UP);
	settle(3);
	tshot("c7c-simple-long-name");
	key_long(KEY_STAR);
	uq_check(UI_Now() == SCR_SOS, "simple mode: * held: the emergency card");
	settle(1);
	tshot("c7d-simple-sos");
	key(KEY_EXIT);
	uq_check(UI_Now() == SCR_SIMPLE, "simple mode: and back");
	key_long(KEY_MENU);
	key(KEY_9);
	settle(1);
	tshot("c7e-simple-code");
	key(KEY_9); key(KEY_9); key(KEY_9);
	uq_check(SIMPLE_On(), "simple mode: a wrong code keeps it");
	key(KEY_1); key(KEY_2); key(KEY_3); key(KEY_4);
	uq_check(!SIMPLE_On() && UI_Now() == SCR_MAIN, "simple mode: the code leaves it");
	for (int i = 0; i < 16; i++)
		gX.simple_ch[i] = 0xFFFF;
	gX.simple_ch[0] = 900;                            /* a channel deleted since */
	gX.simple_on = 1;
	UI_Go(SCR_MAIN);
	now_ms += 3000; settle(2);
	tshot("c7f-simple-no-channels");
	uq_check(SIMPLE_Ptt() != 0, "simple mode: no channel: PTT is refused");
	co_poll = KEY_EXIT;
	SIMPLE_Rescue();
	uq_check(!SIMPLE_On(), "simple mode: EXIT held at power-on leaves it");
	gX.simple_flags = 0x20;
	SIMPLE_Rescue();
	uq_check(!SIMPLE_On(), "simple mode: each switch-on, but no channel in it: not on");
	co_poll = KEY_INVALID;
	gX.simple_ch[0] = 0xFFFF;

	/* ---- the keys, scan, the battery */
	reset();
	UI_Go(SCR_SETTINGS);
	key(KEY_DOWN); key(KEY_DOWN); key(KEY_MENU);
	settle(1);
	shot("c8-keys");
	for (int i = 0; i < 12; i++)
		key(KEY_DOWN);
	settle(1);
	shot("c8a-keys-end");
	for (int i = 0; i < 4; i++)
		key(KEY_UP);
	settle(1);
	shot("c8b-keys-mid");
	key(KEY_EXIT); key(KEY_DOWN); key(KEY_MENU); key(KEY_DOWN);
	settle(1);
	shot("c8c-scan");
	gX.smart_scan = 1;
	s_scan = true; s_scan_f = 14694000;
	UI_Go(SCR_SCAN);
	settle(1);
	tshot("c8d-scanner-smart");
	s_scan = false;
	gX.batt_n = 0;
	UI_Go(SCR_BATTERY);
	settle(1);
	tshot("c9-battery");
	for (int i = 0; i < 200; i++) { now_ms += 1000; BLIFE_Tick(); }
	gX.batt_n = 1; gX.batt_sag = 90;
	settle(1);
	tshot("c9a-battery-time-weak");
	r_batt = 100; r_cv = 792;
	gX.batt_sag = 20;
	r_cv = 820;
	for (int i = 0; i < 20; i++) { now_ms += 1000; BLIFE_Tick(); }
	settle(1);
	tshot("c9b-battery-charging");
	r_cv = 792; r_batt = 84; m_tone = 0; m_count_f = 0;
	UI_Go(SCR_MAIN);
	reset();
}
