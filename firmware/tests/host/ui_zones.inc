/* WaveX Mini / wavexradio.com: ZONES, the channel menu and the channel editor on the PC (src/wavex/zui.c, with the real
 * zone table and journal code, zone.c and wxj.c, and chrec.c), included by ui_host.c. The external flash is a model:
 * the channel area is the harness's made-up channels (CH[] above) as stock records, the zone sector and the journal's two
 * sectors are RAM, everything else reads blank. Every screen drawn (build/ui/z*.ppm), with checks: the home card's zone
 * line whole and 4 pixels clear of the page dots, every name of 12 letters whole, nothing off the screen. */
#include "wavex/chrec.h"
#include "wavex/wxj.h"
#include "wavex/zone.h"
#include "wavex/zui.h"
#include "app/scratch.h"
#include "driver/extflash.h"

static uint8_t uz_zone[4096], uz_log[4096], uz_img[4096];
static int uz_outside;

static void uz_bcd(uint8_t *p, uint32_t v)
{
	for (int i = 0; i < 4; i++, v /= 100u)
		p[i] = (uint8_t)((v % 100u / 10u) << 4 | v % 10u);
}

static void uz_record(uint16_t n, uint8_t *r)        /* CH[]'s channel n as the stock record, or an empty slot */
{
	int i = ch_i(n);
	memset(r, 0xFF, 32);
	if (i < 0)
		return;
	memset(r, 0, 32);
	uz_bcd(r, CH[i].rx);
	if (CH[i].tx)
		uz_bcd(r + 4, CH[i].tx);
	else
		memset(r + 4, 0xFF, 4);
	r[8] = (uint8_t)CH[i].rt; r[9] = (uint8_t)(CH[i].rt >> 8);
	r[10] = (uint8_t)CH[i].tt; r[11] = (uint8_t)(CH[i].tt >> 8);
	r[14] = CH[i].low ? 1 : 0;
	r[15] = (uint8_t)((CH[i].nar ? 0x40 : 0) | (CH[i].scan ? 0x04 : 0));
	memcpy(r + 20, CH[i].name, strlen(CH[i].name) < 12 ? strlen(CH[i].name) : 12);
}

static uint8_t *uz_region(uint32_t a, uint32_t n)
{
	if (a >= 0xC000u && a + n <= 0xD000u)
		return uz_zone + (a - 0xC000u);
	if (a >= XJ_LOG && a + n <= XJ_LOG + 0x1000u)
		return uz_log + (a - XJ_LOG);
	if (a >= XJ_IMAGE && a + n <= XJ_IMAGE + 0x1000u)
		return uz_img + (a - XJ_IMAGE);
	return 0;
}

void uz_flash_read(uint32_t a, uint8_t *b, uint32_t n)
{
	for (uint32_t i = 0; i < n; i++) {
		uint32_t x = a + i;
		uint8_t *p = uz_region(x, 1);
		if (x < 999u * 32u) {
			uint8_t r[32];
			uz_record((uint16_t)(x / 32u), r);
			b[i] = r[x % 32u];
		} else
			b[i] = p ? *p : 0xFF;
	}
}

uint32_t EXTFLASH_ReadId(void) { return EXTFLASH_ID; }
int uz_erase(uint32_t a)
{
	uint8_t *p = uz_region(a, 0x1000u);
	if (a < 0x8000u)
		return 0;                                     /* the channel area: the made-up channels stay as they are */
	if (!p) {
		uz_outside++;
		return -1;
	}
	memset(p, 0xFF, 0x1000u);
	return 0;
}
int uz_program(uint32_t a, const uint8_t *b, uint32_t n)
{
	uint8_t *p = uz_region(a, n);
	if (a + n <= 0x8000u)
		return 0;
	if (!p) {
		uz_outside++;
		return -1;
	}
	for (uint32_t i = 0; i < n; i++)
		p[i] &= b[i];
	return 0;
}
uint16_t BATT_ReadNow(void) { return r_cv; }
void SYSTEM_WatchdogClear(void) {}

/* store/channels.c's reading of a record (CHANNEL_Decode), for chrec.c: the harness has no channels.c */
bool CHANNEL_Decode(const uint8_t rec[32], Channel_t *ch)
{
	uint32_t v[2] = { 0, 0 };
	int i;
	if (rec[0] == 0xFF)
		return false;
	for (int k = 0; k < 2; k++)
		for (i = 3; i >= 0; i--)
			v[k] = v[k] * 100u + (rec[4 * k + i] >> 4) * 10u + (rec[4 * k + i] & 15u);
	memset(ch, 0, sizeof *ch);
	ch->rx = v[0];
	ch->tx = (rec[4] & rec[5] & rec[6] & rec[7]) == 0xFF ? 0 : v[1] ? v[1] : v[0];
	ch->rx_tone = TONE_Normalise((uint16_t)(rec[8] | rec[9] << 8));
	ch->tx_tone = TONE_Normalise((uint16_t)(rec[10] | rec[11] << 8));
	ch->low_power = (rec[14] & 3u) != 0;
	ch->narrow = (rec[15] & 0x40u) != 0;
	ch->scan = (rec[15] & 0x04u) != 0;
	for (i = 0; i < 12 && rec[20 + i] && rec[20 + i] != 0xFF; i++)
		ch->name[i] = (char)rec[20 + i];
	ch->name[i] = 0;
	return ch->rx != 0;
}

static void uz_zone_make(const char *name, const uint16_t *ch, int n)
{
	uint8_t bits[ZN_BITS_LEN];
	ZnEdit e = { ZE_NEW, 0, false, name, bits, 0, 0, 0 };
	memset(bits, 0, sizeof bits);
	for (int i = 0; i < n; i++)
		bits[ch[i] >> 3] |= (uint8_t)(1u << (ch[i] & 7u));
	if (ZN_Edit(&e) != XJ_OK) {
		printf("FAIL the zones on the PC: making zone %s\n", name);
		fails++;
	}
}

/* the zone line on home: from its left edge to the dots' pill, 4 clear pixels (rows 117-127) */
static void uz_line_check(const char *what)
{
	int last = -1, pill = 128;
	UI_Draw(true);
	for (int x = 0; x < 128; x++)
		for (int y = 117; y < 128; y++) {
			uint16_t c = lcd[y * 128 + x];
			if (c == C_TEXT && y >= 120 && y <= 124 && x >= 100 && x < pill)
				pill = x;                                 /* the dots' white pill */
		}
	for (int x = 14; x < pill - 1; x++)
		for (int y = 117; y < 128; y++)
			if (lcd[y * 128 + x] && x > last)
				last = x;
	if (pill == 128 || last < 0 || pill - last - 1 < 4) {
		printf("FAIL the zone line, %s: %d clear pixels before the dots (text to %d, pill at %d)\n", what, pill - last - 1,
		       last, pill);
		fails++;
	} else
		printf("ok   the zone line, %s: whole, %d clear pixels before the dots\n", what, pill - last - 1);
}

static void zones_shots(void)
{
	static const uint16_t LOCAL[] = { 0, 1, 5, 200, 201 }, GMRS[] = { 2, 3, 7, 78, 79 }, NOAA[] = { 4 }, TOP[] = { 107 };

	reset();
	memset(uz_zone, 0xFF, sizeof uz_zone);
	memset(uz_log, 0xFF, sizeof uz_log);
	memset(uz_img, 0xFF, sizeof uz_img);
	ZN_Check();
	uz_zone_make("LOCAL", LOCAL, 5);
	uz_zone_make("GMRS", GMRS, 5);
	uz_zone_make("NOAA", NOAA, 1);
	uz_zone_make("MOUNTAIN TOP", TOP, 1);
	if (ZN_Count() != 4 || uz_outside) {
		printf("FAIL the zones on the PC: 4 zones made through the journal (%d, %d outside)\n", ZN_Count(), uz_outside);
		fails++;
	}
	/* home: side A in GMRS on GMRS 20 */
	gSide[0].mode = MODE_CH; gSide[0].ch = 7; side_tune(0);
	gZone[0] = 2;
	UI_Go(SCR_MAIN);
	settle(2);
	shot("z01-home-zone");
	uz_line_check("GMRS");
	gZone[0] = 4; gSide[0].ch = 107; side_tune(0);
	settle(1);
	shot("z02-home-zone-12-letters");
	uz_line_check("MOUNTAIN TOP (12 letters)");
	r_open = true; r_dbm = -61;
	settle(2);
	shot("z03-home-zone-signal");
	r_open = false; r_dbm = -130;
	{
		ZnEdit e = { ZE_RENAME, 4, false, "WWWWWWWWWWWW", 0, 0, 0, 0 };
		ZN_Edit(&e);
		settle(1);
		shot("z04-home-zone-widest-name");
		uz_line_check("WWWWWWWWWWWW (the widest 12 letters)");
		e.name = "MOUNTAIN TOP";
		ZN_Edit(&e);
	}
	ZN_SetShow(false);
	settle(1);
	shot("z05-home-show-zone-off");
	ZN_SetShow(true);
	gSide[0].mode = MODE_VFO; side_tune(0);
	settle(1);
	shot("z06-home-vfo-no-zone");
	gSide[0].mode = MODE_CH; gSide[0].ch = 7; gZone[0] = 2; side_tune(0);
	/* the grid's third page */
	UI_Go(SCR_APPS);
	{
		extern volatile uint32_t gUiWhere[4];
		key(KEY_0);
		for (int i = 0; i < 3 && (gUiWhere[0] >> 16 & 0xFFu) != 2u; i++)
			key(KEY_0);                              /* the third page, its first app chosen: Zones */
	}
	settle(1);
	shot("z07-apps-page3-zones");
	/* ZONES */
	key(KEY_MENU);
	settle(1);
	shot("z10-zones");
	key(KEY_DOWN); key(KEY_DOWN); key(KEY_DOWN); key(KEY_DOWN);
	settle(1);
	shot("z11-zones-new-zone-row");
	key(KEY_UP); key(KEY_UP); key(KEY_UP);
	key(KEY_HASH);                                       /* LOCAL's page */
	settle(1);
	shot("z12-zone-page");
	key(KEY_DOWN); key(KEY_DOWN); key(KEY_MENU);          /* its channels */
	settle(1);
	shot("z13-zone-channels");
	key(KEY_MENU);                                       /* + Add channels */
	key(KEY_DOWN); key(KEY_DOWN); key(KEY_MENU);
	settle(1);
	shot("z14-add-channels-ticked");
	key(KEY_EXIT);
	settle(1);
	shot("z15-ask-save-zone");
	key(KEY_EXIT);                                       /* discard */
	key(KEY_DOWN);
	key(KEY_STAR);
	settle(1);
	shot("z16-ask-take-out");
	key(KEY_EXIT);
	key(KEY_EXIT);                                       /* back to the zone's page */
	key(KEY_DOWN); key(KEY_DOWN);
	key(KEY_MENU);                                       /* Delete zone */
	settle(1);
	shot("z17-ask-delete-zone");
	key(KEY_EXIT);
	key(KEY_UP);
	key(KEY_MENU);                                       /* Rename */
	settle(1);
	shot("z18-zone-rename");
	key(KEY_EXIT);
	key(KEY_EXIT); key(KEY_EXIT);
	/* a new zone: its name, then its channels (the list opens on the side's zone: All channels here) */
	gZone[0] = 0;
	UI_Go(SCR_ZONES);
	for (int i = 0; i < 5; i++)
		key(KEY_DOWN);
	key(KEY_MENU);
	key(KEY_4); key(KEY_6); key(KEY_6); key(KEY_6); now_ms += 1200; key(KEY_7); key(KEY_7); key(KEY_7);
	settle(1);
	shot("z19-new-zone-name");
	now_ms += 1200;
	key(KEY_MENU);
	key(KEY_MENU); key(KEY_DOWN); key(KEY_MENU);
	settle(1);
	shot("z20-new-zone-channels");
	key(KEY_EXIT);
	settle(1);
	shot("z21-ask-save-new-zone");
	key(KEY_MENU);                                       /* saved: 5 zones */
	settle(1);
	if (ZN_Count() != 5) {
		printf("FAIL a new zone saved from the screens: %d zones\n", ZN_Count());
		fails++;
	} else
		printf("ok   a new zone made on the screens: its name typed, two channels ticked, saved through the journal\n");
	key(KEY_EXIT);
	/* the zone area holding something else; no zones yet */
	memcpy(uz_img, uz_zone, sizeof uz_img);              /* (kept: put back below) */
	memset(uz_zone, 0xA5, 64);
	gZone[0] = 0;
	UI_Go(SCR_ZONES);
	settle(1);
	shot("z22-zones-other-data");
	key(KEY_DOWN);
	key(KEY_MENU);
	key(KEY_2);
	now_ms += 1200;
	key(KEY_MENU);
	key(KEY_EXIT);
	key(KEY_MENU);                                       /* save: the area isn't ours: the radio asks */
	settle(1);
	shot("z23-ask-erase-zone-area");
	key(KEY_EXIT);
	memset(uz_zone, 0xFF, sizeof uz_zone);
	UI_Go(SCR_ZONES);
	settle(1);
	shot("z24-zones-none-yet");
	memcpy(uz_zone, uz_img, sizeof uz_zone);
	memset(uz_img, 0xFF, sizeof uz_img);
	ZN_Check();
	UI_Go(SCR_MAIN);
	/* the channel menu: a channel, then the VFO */
	gSide[0].mode = MODE_CH; gSide[0].ch = 5; gZone[0] = 1; side_tune(0);
	ZUI_Menu(-1);
	settle(1);
	shot("z30-channel-menu");
	key(KEY_DOWN);                                       /* 0.2.5: in the scan list or not (the saving: tests/s_scanmark.txt) */
	settle(1);
	shot("z30b-channel-menu-scan");
	for (int i = 0; i < 5; i++)
		key(KEY_DOWN);
	settle(1);
	shot("z31-channel-menu-show-zone");
	key(KEY_EXIT);
	gSide[0].mode = MODE_VFO; side_tune(0);
	ZUI_Menu(-1);
	settle(1);
	shot("z32-vfo-menu-save-as-channel");
	key(KEY_MENU);
	settle(1);
	shot("z33-new-channel-from-vfo");
	key(KEY_EXIT);
	settle(1);
	shot("z34-ask-save-new-channel");
	key(KEY_EXIT);
	key(KEY_EXIT);
	/* the editor on RPT TEST (147.000, +0.600, 100.0 Hz sent) */
	gSide[0].mode = MODE_CH; gSide[0].ch = 5; side_tune(0);
	ZUI_Menu(5);
	key(KEY_MENU);
	settle(1);
	shot("z40-edit-channel");
	key(KEY_DOWN);
	key(KEY_MENU);
	key(KEY_UP);
	settle(1);
	shot("z41-edit-receive-step");
	key(KEY_1); key(KEY_4); key(KEY_6); key(KEY_5);
	settle(1);
	shot("z42-edit-receive-typing");
	key(KEY_HASH);
	key(KEY_DOWN); key(KEY_DOWN);
	key(KEY_MENU);
	settle(1);
	shot("z43-edit-offset");
	key(KEY_EXIT);
	key(KEY_DOWN);
	key(KEY_8); key(KEY_8); key(KEY_5);
	settle(1);
	shot("z44-edit-rx-tone-typing");
	key(KEY_HASH);
	key(KEY_DOWN);
	key(KEY_0); key(KEY_2); key(KEY_3); key(KEY_HASH);
	key(KEY_MENU); key(KEY_STAR);
	settle(1);
	shot("z45-edit-tx-tone-dcs-inverted");
	key(KEY_MENU);
	for (int i = 0; i < 5; i++)
		key(KEY_DOWN);
	settle(1);
	shot("z46-edit-lower-rows");
	key(KEY_MENU);                                       /* Zones: its zones, ticked */
	key(KEY_DOWN); key(KEY_MENU);
	settle(1);
	shot("z47-edit-its-zones");
	key(KEY_EXIT);
	for (int i = 0; i < 11; i++)
		key(KEY_DOWN);                                   /* round to Name */
	key(KEY_MENU);
	settle(1);
	shot("z48-edit-name");
	key(KEY_EXIT);
	key(KEY_EXIT);
	settle(1);
	shot("z49-ask-save-changes");
	key(KEY_EXIT);
	/* delete, find */
	ZUI_Menu(5);
	for (int i = 0; i < 4; i++)
		key(KEY_DOWN);
	key(KEY_MENU);
	settle(1);
	shot("z50-ask-delete-channel");
	key(KEY_EXIT);
	key(KEY_UP); key(KEY_UP);
	key(KEY_MENU);                                       /* Find by name */
	key(KEY_4); key(KEY_6); key(KEY_7);                  /* G M R */
	settle(1);
	shot("z51-find-gmr");
	key(KEY_DOWN);
	settle(1);
	shot("z52-find-second");
	key(KEY_EXIT); key(KEY_EXIT); key(KEY_EXIT);
	key(KEY_EXIT); key(KEY_EXIT);
	/* the journal's area holding something else: asked before anything is erased */
	memset(uz_log, 0x5A, 64);
	ZUI_Menu(5);
	key(KEY_MENU);
	key(KEY_DOWN); key(KEY_DOWN); key(KEY_DOWN); key(KEY_DOWN); key(KEY_DOWN); key(KEY_DOWN);
	key(KEY_MENU);                                       /* Power: Low <-> High */
	key(KEY_EXIT);
	key(KEY_MENU);                                       /* save */
	settle(1);
	shot("z53-ask-erase-journal-area");
	key(KEY_EXIT);
	memset(uz_log, 0xFF, sizeof uz_log);
	UI_Go(SCR_MAIN);
	if (uz_outside) {
		printf("FAIL the screens wrote outside the zone table and the journal (%d)\n", uz_outside);
		fails++;
	} else
		printf("ok   the screens' writes stayed in the zone table and the journal's two sectors\n");
}
