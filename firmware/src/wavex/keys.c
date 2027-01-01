/* WaveX Mini / wavexradio.com: what the keys do that can be given another job (Settings > Keys, the CPS): the three-line
 * side key, the flashlight key, * and # on home, PTT B. Our own code.
 *
 * As they come: * and # as on the stock Mini (the maker's manual for the same radio, GT-5R Mini: "press and hold [*] to
 * lock the keypad", "scan ... on or off by long pressing the # key", "short press [*] in relay mode" swaps the two
 * frequencies; stock gives # pressed no job on home, WaveX keeps power High / Low there). The channel menu, which was
 * on * held until 0.1.9, is V/M held.
 * Locked keys: * held always unlocks them, whatever it was given, so the note's "hold *" is always true; a key given
 * the key lock unlocks them as well (app.c key_event). */
#include "wavex/ext.h"
#include "wavex/zone.h"
#include "driver/bk4819.h"
#include "driver/io.h"
#include "driver/system.h"
#include "store/settings.h"

static const uint8_t DEF[KEYF_N] = {
	[KEYF_SIDE] = KF_FM, [KEYF_SIDE_HOLD] = KF_MONITOR, [KEYF_LAMP] = KF_LAMP, [KEYF_LAMP_HOLD] = KF_NONE,
	[KEYF_STAR] = KF_REVERSE, [KEYF_STAR_HOLD] = KF_LOCK, [KEYF_HASH] = KF_POWER, [KEYF_HASH_HOLD] = KF_SCAN,
	[KEYF_PTTB] = KF_DEFAULT,
};
static const char *const NAME[KF_COUNT] = {
	"Side B", "None", "Scan", "Key lock", "FM radio", "Monitor", "Light", "Power", "Dual watch", "Text", "Weather", "Reverse",
	"Talkaround", "Speak", "Can't talk?", "Doctor", "Battery", "Scope", "Recent", "SOS card", "Brightness", "Bluetooth",
	"Next zone", "Signal graph",
};

uint8_t KEYS_Fn(uint8_t k)
{
	uint8_t f = k < KEYF_N ? gX.key_fn[k] : (uint8_t)KF_NONE;
	return f == KF_DEFAULT || f >= KF_COUNT ? (k < KEYF_N ? DEF[k] : (uint8_t)KF_NONE) : f;
}

const char *KEYS_Name(uint8_t k)
{
	uint8_t f = KEYS_Fn(k);
	if (f == KF_DEFAULT)                     /* PTT B, transmitting */
		return gOwn.ptt_mode ? "Shown side" : gOwn.swap_ptt ? "Side A" : "Side B";
	return NAME[f];
}

void KEYS_Step(uint8_t k, int dir)
{
	uint8_t f = gX.key_fn[k];
	do {                                      /* as it comes is one of the choices already: not twice */
		f = (uint8_t)((f + (dir > 0 ? 1u : KF_COUNT - 1u)) % KF_COUNT);
	} while (f != KF_DEFAULT && f == DEF[k]);
	gX.key_fn[k] = f;
	EXT_SaveSoon();
}

/* a screen, or back from it when it is shown already. From home EXIT comes back home, else to the grid (two screens
 * opened from each other in turn would never let EXIT out) */
static void screen(Screen_t s)
{
	if (UI_Now() == s)
		UI_Back();
	else if (UI_Now() == SCR_MAIN)
		UI_Open(s);
	else
		UI_Go(s);
}

/* (0.2.1) the shown side's next zone, after the last one all channels; a zone with no channels is passed over */
static void next_zone(void)
{
	uint8_t n = ZN_Count(), z = gZone[gActive] <= n ? gZone[gActive] : 0;
	char name[ZN_NAME_LEN + 1];

	if (!n) {
		UI_Note("No zones yet", C_ORANGE);
		return;
	}
	SCAN_Stop();
	for (uint8_t i = 0; i <= n; i++) {
		z = (uint8_t)(z < n ? z + 1u : 0u);
		if (ZN_Use(gActive, z))
			break;
	}
	if (UI_Now() != SCR_MAIN)
		UI_Go(SCR_MAIN);
	if (gZone[gActive]) {
		ZN_Name(gZone[gActive], name);
		UI_Note(name, C_TEAL);
	} else
		UI_Note("All channels", C_TEAL);
}

bool KEYS_Do(uint8_t fn)
{
	WxSide *d = &gSide[gActive];

	switch (fn) {
	case KF_SCAN:
		if (SCAN_On())
			SCAN_Stop();
		else {
			if (UI_Now() != SCR_MAIN && UI_Now() != SCR_SCAN)
				UI_Go(SCR_MAIN);
			SCAN_Start(gActive);
		}
		break;
	case KF_LOCK:
		APP_SetLocked(!gLocked);
		UI_Note(gLocked ? "Locked: hold *" : "Keys unlocked", C_ORANGE);
		break;
	case KF_FM:                               /* on (its screen) or off (home) */
		if (FM_On()) {
			FM_Stop();
			if (UI_Now() == SCR_FM)
				UI_Go(SCR_MAIN);
		} else {
			FM_Start();
			if (FM_On())
				UI_Open(SCR_FM);          /* EXIT goes back to where it was started from, FM playing on */
		}
		break;
	case KF_MONITOR:                          /* pressed: on, or off again (held: app.c, while it is held) */
		if (UI_Now() != SCR_MAIN && UI_Now() != SCR_SMETER && UI_Now() != SCR_SIGNAL && UI_Now() != SCR_WEATHER)
			return false;
		WR_Monitor(!WR_MonitorOn());
		break;
	case KF_LAMP: IO_Lamp(!IO_LampIsOn()); break;
	case KF_POWER:
		if (d->mode == MODE_VFO) {
			d->power ^= 1u;
			APP_SideChanged(gActive);
			UI_Note(d->power ? "Power: Low" : "Power: High", C_ORANGE);
		} else if (APP_ChPower(gActive))
			UI_Note(d->t.power ? "Low for now" : "High for now", C_ORANGE);
		else
			UI_Note("Receive only", C_DIM);
		break;
	case KF_DUAL:
		gStock.raw[SET_DUAL_WATCH] = gStock.raw[SET_DUAL_WATCH] ? 0 : 1;
		UI_Note(gStock.raw[SET_DUAL_WATCH] ? "Dual watch on" : "Dual watch off", C_TEAL);
		DW_Reset();
		APP_SaveSoon();
		break;
	case KF_REVERSE:
	case KF_TALKAROUND: {
		bool *w = fn == KF_REVERSE ? &gWxReverse : &gWxTalkaround, *other = fn == KF_REVERSE ? &gWxTalkaround : &gWxReverse;
		if (!*w && !*other && d->t.tx == d->t.rx) {
			UI_Note(fn == KF_REVERSE ? "No offset to reverse" : "No offset here", C_DIM);
			break;
		}
		SCAN_Stop();
		*w = !*w;
		if (*w)
			*other = false;
		APP_SideChanged(0);
		APP_SideChanged(1);
		UI_Note(fn == KF_REVERSE ? (*w ? "Reverse on" : "Reverse off") : *w ? "Talkaround on" : "Talkaround off", C_ORANGE);
		break;
	}
	case KF_SPEAK:     TALK_Where(); break;
	case KF_BRIGHT:
		{
			char b[24];
			APP_BrightStep(1);                   /* brighter, then round */
			wx_strcpy(b, "Brightness ", sizeof b);
			wx_dec(b + 11, APP_BrightPct(), 0);
			wx_cat(b, "%");
			UI_Note(b, C_TEAL);
		}
		APP_SaveSoon();
		break;
	case KF_ZONE:      next_zone(); break;
	case KF_SIGNAL:    screen(SCR_SIGNAL); break;
	case KF_TEXT:      screen(SCR_TEXT); break;
	case KF_WEATHER:   screen(SCR_WEATHER); break;
	case KF_MATCH:     screen(SCR_MATCH); break;
	case KF_DOCTOR:    screen(SCR_DOCTOR); break;
	case KF_BATTERY:   screen(SCR_BATTERY); break;
	case KF_SCOPE:     screen(SCR_SCOPE); break;
	case KF_RECENT:    screen(SCR_RECENT); break;
	case KF_SOS:       screen(SCR_SOS); break;
	case KF_BLUETOOTH:
		PHONE_Set(!PHONE_Wanted());
		UI_Note(PHONE_Wanted() ? "Bluetooth on" : "Bluetooth off", C_BLUE);
		break;
	default: return false;
	}
	UI_Draw(true);
	return true;
}
