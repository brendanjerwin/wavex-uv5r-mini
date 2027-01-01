/* 0.2.0: the signal report, the name tag, the position, the relay, drawn (ui_host.c air_shots). Made-up values. */
#include "wavex/air.h"
static void air_shots(void)
{
	uint8_t pk[2][32];
	TxtPkt k;

	(void)k;
	gTxr.asked = true;
	gTxr.receipts = true;
	strcpy(gTxr.call, "N0CALL");
	strcpy(m_by, "N0CALL");
	m_n = 0;
	m_unread = 0;
	m_cansend = 0;
	gX.pos_set = 0;
	UI_Go(SCR_WHERE);
	settle(2);
	tshot("a01-position-not-set");
	gX.pos_lat = 4171000; gX.pos_lon = -7273000; gX.pos_set = 1;
	gSig.aprs_pos = 0;
	settle(1);
	tshot("a02-position-set");
	key(KEY_UP);
	tshot("a03-position-last-row");
	key(KEY_UP);
	key(KEY_MENU);
	settle(1);
	tshot("a04-position-editor");
	key(KEY_UP); key(KEY_DOWN); key(KEY_DOWN);
	tshot("a05-position-editor-typed");
	key(KEY_EXIT);
	UI_Go(SCR_TEXT);
	msg(true, 0x57, TXM_DELIVERED, 1, "WHERE ARE YOU?");
	m_msg[0].rdbm = -83;
	settle(2);
	tshot("a06-text-delivered-s7");
	msg(false, 0x5A, TXM_HEARD, 0, "POS 41.80000,-72.60000 AT THE GATE");
	msg(true, 0x57, TXM_NOREPLY, 3, "ON MY WAY");
	m_msg[2].max = 3;
	settle(2);
	tshot("a07-text-no-receipt");
	key(KEY_UP);
	key(KEY_MENU);
	tshot("a08-message-no-receipt");
	m_msg[2].text[0] = 0;
	strcpy(m_msg[2].text, "MEET AT THE NORTH TRAILHEAD AT 5:30, BRING WATER..");
	tshot("a09-message-no-receipt-long");
	m_msg[2].hops = 1;
	strcpy(m_msg[2].text, "ON MY WAY");
	tshot("a10-message-relay-passed-it-on");
	m_msg[2].st = TXM_DELIVERED;
	tshot("a11-message-delivered-relay");
	key(KEY_UP);
	tshot("a12-message-position");
	key(KEY_MENU);
	settle(2);
	tshot("a13-position-heard");
	key(KEY_MENU);
	settle(1);
	shot("a14-position-code");
	key(KEY_MENU);
	settle(1);
	shot("a15-position-code-geo");
	key(KEY_EXIT);
	gX.pos_set = 0;
	tshot("a16-position-heard-mine-not-set");
	gX.pos_set = 1;
	key(KEY_EXIT);
	if (UI_Now() != SCR_TEXT) { printf("FAIL EXIT from a text's position isn't TEXT\n"); fails++; }
	key(KEY_UP); key(KEY_UP); key(KEY_UP); key(KEY_MENU);
	tshot("a17-message-delivered-report");
	key(KEY_EXIT); key(KEY_EXIT);
	key(KEY_MENU);
	key(KEY_UP);
	tshot("a18-quick-my-position");
	key(KEY_MENU);
	settle(1);
	tshot("a19-position-in-the-line");
	key_long(KEY_STAR);

	/* the settings */
	UI_Go(SCR_SETTINGS);
	for (int i = 0; i < 6; i++)
		key(KEY_DOWN);
	key(KEY_MENU);
	key(KEY_DOWN);
	settle(1);
	tshot("a20-settings-text-receipts");
	for (int i = 0; i < 4; i++)
		key(KEY_DOWN);
	tshot("a21-settings-text-morse");
	key(KEY_DOWN);
	key(KEY_MENU);
	settle(1);
	tshot("a22-name-tag");
	key(KEY_MENU);
	strcpy(gX.tag_name, "ALEXANDER");
	settle(30);
	tshot("a23-name-tag-on");
	if (!gX.tag_on) { printf("FAIL the name tag's switch\n"); fails++; }
	key(KEY_DOWN);
	tshot("a23b-name-tag-name");
	key(KEY_MENU);
	settle(1);
	tshot("a24-name-editor");
	key(KEY_EXIT);
	key(KEY_EXIT);
	key(KEY_DOWN);
	UI_Go(SCR_SETTINGS);
	for (int i = 0; i < 6; i++)
		key(KEY_DOWN);
	key(KEY_MENU);
	for (int i = 0; i < 7; i++)
		key(KEY_DOWN);
	key(KEY_MENU);
	settle(1);
	tshot("a25-relay-off");
	key(KEY_MENU);
	if (!RELAY_On()) { printf("FAIL the relay's switch\n"); fails++; }
	TXT_BuildMsg(pk, 0x2B, 1, "FROM AN OLDER RADIO");
	RELAY_Heard(pk[0], 0x57);
	settle(30);
	tshot("a26-relay-on");
	key(KEY_DOWN); key(KEY_DOWN); key(KEY_DOWN); key(KEY_DOWN);
	tshot("a27-relay-left-out");
	gTxr.gmrs_on = false;
	UI_Go(SCR_MAIN);
	settle(6);
	shot("a28-home-relay-on");
	RELAY_Set(false);
	/* a name heard: the island, and Recent */
	WHO_Heard("ALEX", "N0CALL", 14652000);
	settle(8);
	shot("a29-home-name-heard");
	WHO_Heard("ALEXANDERX", "KE7ABC/P9", 14652000);
	settle(8);
	shot("a30-home-long-name-heard");
	now_ms += 8000;
	WHO_Tick();
	if (WHO_Line()) { printf("FAIL the name stays\n"); fails++; }
	settle(4);
	gListen = 0; m_tuned = 14652000; r_open = true; r_dbm = -75;
	for (int t = 0; t < 300; t++) { now_ms += 10; APPS2_Background(); }
	WHO_Heard("ALEX", "N0CALL", 14652000);
	r_open = false;
	for (int t = 0; t < 30; t++) { now_ms += 10; APPS2_Background(); }
	now_ms += 60000;
	WHO_Tick();
	UI_Go(SCR_RECENT);
	settle(2);
	tshot("a31-recent-name");
	gX.tag_on = 0;
	r_dbm = -130;
	m_n = 0;
	UI_Go(SCR_MAIN);
	settle(4);
}
