/* WaveX Mini / wavexradio.com: what 0.2.0's features share: their settings (gX, kept by ext.c), their screens' dispatch
 * and what they tell each other. Our own code.
 *
 * External flash (the apps area; Open UV-5R Mini's modules would be there, WaveX has none):
 *   0x100000-0x173FFF  PICTURES: 4 slots of 0x1D000 bytes (pics.h)
 *   0x174000-0x17FFFF  a fast update on its way (0.2.7, fup.h; and 0x0C9000-0x0FFFFF)
 *   0x180000-0x1BFFFF  TIME MACHINE (tmring.h)
 *   0x1C0000-0x1F7FFF  a fast update on its way
 *   0x1F8000           its mark
 *   0x1F9000           gX, a log of 256-byte records (EXT_SECTOR)
 *   0x1FA000-0x1FFFFF  the journal, the signalling apps, the games, Text (wxj.h, sig.h, keep.h, txtradio.c)
 * The calibration (0xF000-0xF27F) is never written by anything. */
#ifndef WAVEX_EXT_H
#define WAVEX_EXT_H

#include "wavex/wx.h"

#define EXT_SECTOR 0x1F9000u
#define EXT_REC    256u

/* What a key can be given to do (Settings > Keys, the CPS). Kept as numbers: never renumber, only add. */
enum { KF_DEFAULT = 0, KF_NONE, KF_SCAN, KF_LOCK, KF_FM, KF_MONITOR, KF_LAMP, KF_POWER, KF_DUAL, KF_TEXT, KF_WEATHER, KF_REVERSE,
       KF_TALKAROUND, KF_SPEAK, KF_MATCH, KF_DOCTOR, KF_BATTERY, KF_SCOPE, KF_RECENT, KF_SOS, KF_BRIGHT, KF_BLUETOOTH,
       KF_ZONE, KF_SIGNAL /* 0.2.1 (testers) */, KF_COUNT };
/* which key: the index in gX.key_fn */
enum { KEYF_SIDE = 0 /* the three-line side key pressed */, KEYF_SIDE_HOLD, KEYF_LAMP, KEYF_LAMP_HOLD, KEYF_STAR, KEYF_STAR_HOLD,
       KEYF_HASH, KEYF_HASH_HOLD, KEYF_PTTB /* PTT B as a function key: KF_DEFAULT = it transmits */, KEYF_N };

/* The settings, 256 bytes exactly as the CPS reads and writes them (little-endian; docs/CPS-LINK.md has the table: keep both the
 * same). New fields only from the reserved bytes; a reserved byte is 0. Everything that transmits by itself is 0 = off here. */
typedef struct __attribute__((packed)) {
	uint8_t  magic[2];          /*   0 "WX" */
	uint8_t  ver;               /*   2 1 */
	uint8_t  res3;
	uint8_t  key_fn[9];         /*   4 KF_* by KEYF_* */
	uint8_t  res13[3];
	uint8_t  simple_on;         /*  16 SIMPLE MODE runs (from power-on too) */
	uint8_t  simple_flags;      /*  17 bit 0: no transmitting in it; 1: speak the channel; (1.0.5) 2 games, 3 the FM radio, 4 the squelch allowed; (1.0.6) 5 on at every switch-on */
	uint8_t  simple_pin[4];     /*  18 digits 0-9; FF: no code, hold MENU leaves it */
	uint16_t simple_ch[16];     /*  22 channel numbers from 0; FFFF: none */
	uint16_t res54;
	uint8_t  tag_on;            /*  56 WHO: send my name at the end of a transmission (ham only; Off) */
	uint8_t  tag_show_off;      /*  57 1: don't show the names heard (they are only listened for while tag_on is 1) */
	char     tag_name[10];      /*  58 the name sent (padded with 0; the call sign goes with it from gTxr.call) */
	uint8_t  relay_on;          /*  68 RELAY (ham only; Off at every power-on, not read: relay.c) */
	uint8_t  res69[3];
	int32_t  pos_lat, pos_lon;  /*  72 my position, 1/100000 degree */
	uint8_t  pos_set;           /*  80 */
	uint8_t  wx_alert;          /*  81 weather warnings: 0 off, 1 on the weather channel, 2 watch in the background */
	uint8_t  wx_ch;             /*  82 the weather channel watched, 0-6 */
	uint8_t  smart_scan;        /*  83 busy channels looked at more often */
	uint8_t  talk;              /*  84 the voice: 0 off, 1 when asked (its key), 2 every channel or frequency change too */
	uint8_t  talk_vol;          /*  85 0 as the radio, 1-15 */
	uint8_t  talk_what;         /*  86 bit 0 keys and menus too */
	uint8_t  bt_on;             /*  87 Bluetooth from power-on */
	uint8_t  bt_flags;          /*  88 bit 0: a phone was paired once (turning Bluetooth on doesn't open the pairing by itself) */
	uint8_t  id_quiet;          /*  89 minutes a chat has to be quiet before its closing Morse ID: 0 = the default (2) */
	uint8_t  wx_same;           /*  90 which of wxalert.c's modem settings hears the warnings' data: 0-2, found by itself */
	uint8_t  light_dim;         /*  91 (0.2.6) after its time the light 0: goes off, 1: dims and stays on */
	uint8_t  light_long;        /*  92 (0.2.6) with stock's setting at 20 s: 1 = 30 s, 2 = 1 min, 3 = 2 min instead; 0: 20 s */
	uint8_t  key_beep;          /*  93 (1.0.4) 1: a short tone at each key, through the DAC (never on the air) */
	uint8_t  res94[2];
	uint16_t th_accent;         /*  96 the theme, RGB565; 0: as built (black is 0x0020 here where it is wanted) */
	uint16_t th_bg, th_card, th_text, th_dim;   /* 98-105 */
	uint8_t  home_style;        /* 106 0 as built, 1 big digits, 2 channel name big, 3 minimal */
	uint8_t  home_items;        /* 107 home without: bit 0 the meter, 1 the tone, 2 the step, 3 the other side in the island; bit 4: the battery as a number */
	uint8_t  wallpaper;         /* 108 1: the picture at 0x0C0000 at power-on, 2: behind home too (dimmed) */
	uint8_t  boot_ms10;         /* 109 how long the power-on picture stays, 0.1 s; 0: as built */
	char     boot_text[14];     /* 110 a line under it */
	uint8_t  apps_off[8];       /* 124 bit n: the app with id n isn't on the grid */
	uint8_t  apps_order[32];    /* 132 app ids in the grid's order; FF: the end (the rest follow as built); all 0: as built */
	char     sos[3][24];        /* 164 the emergency card's lines */
	uint8_t  batt_scale;        /* 236 the battery's time left, learned (blifel.h): percent, 0: nothing learned yet */
	uint8_t  batt_avg;          /* 237 the average current, mA / 4; 0: none kept */
	uint8_t  batt_sag;          /* 238 the voltage's drop while sending at High, 0.01 V; 0: not measured */
	uint8_t  batt_n;            /* 239 how many times it was measured (up to 255) */
	uint16_t my_theme[5];       /* 240 (0.2.5) the user's own colours (accent, bg, card, text, dim) while a built-in theme is on; all 0: none */
	uint8_t  res250[2];
	uint32_t crc;               /* 252 CRC-32 of 0-251 */
} WxX;
_Static_assert(sizeof(WxX) == EXT_REC, "gX is one record");
extern WxX gX;

void     EXT_Load(void);                 /* at power-on (app.c), and after the CPS wrote it */
void     EXT_SaveSoon(void);
void     EXT_SaveNow(void);              /* power-off */
void     EXT_Defaults(WxX *x);
bool     EXT_Put(const uint8_t *rec);    /* a whole record from the CPS: checked, limits applied, kept. false: not one */
uint32_t EXT_Crc32(const uint8_t *p, uint32_t n);
void     EXT_Tick(void);                 /* every 10 ms (app.c): the features' background work */

/* a screen of 0.2.0 */
typedef struct {
	uint8_t  scr;                        /* Screen_t */
	bool     holds;                      /* it has the receiver: no scan, no dual watch, no TEXT */
	void     (*open)(void);
	void     (*close)(void);
	void     (*draw)(void);              /* the whole screen under the status bar, from scratch */
	void     (*tick)(void);              /* every 10 ms while shown */
	void     (*key)(uint8_t k, bool lng, bool rpt);     /* EXIT included */
	uint16_t every;                      /* drawn again this often, ms (0: on changes and keys) */
} ExtApp;
bool     EXT_Open(Screen_t s);           /* each: true when the screen is one of these */
bool     EXT_Close(Screen_t s);
bool     EXT_Draw(Screen_t s);
bool     EXT_TickScr(Screen_t s);
bool     EXT_Key(Screen_t s, uint8_t k, bool lng, bool rpt);
uint16_t EXT_Every(Screen_t s);
bool     EXT_HoldsRadio(Screen_t s);

/* the features' background parts, called by EXT_Tick / EXT_Load (each in its own file) */
extern const ExtApp X_MATCH, X_DOCTOR, X_SIMPLE, X_PICS, X_PHONE, X_ALERTS, X_WHERE, X_SOS;
void BLIFE_Tick(void);                   /* blife.c: battery time left and health */
void WHO_Tick(void);                     /* who.c: the names heard */
void RELAY_Tick(void);                   /* relay.c */
void ALERT_Tick(void);                   /* wxalert.c */
void TALK_Tick(void);                    /* talk.c */
void PHONE_Tick(void);                   /* phone.c: Bluetooth */
void PHONE_Init(void);

/* who.c: the name tag */
bool WHO_Tag(uint8_t *pkt, uint8_t id);  /* the packet to send, whitened; false: none is sent (off, no call sign) */
void WHO_Heard(const char *name, const char *call, uint32_t f);
const char *WHO_Line(void);              /* a name heard in the last seconds, for the island; or 0 */
const char *WHO_Said(uint32_t f, uint32_t t0, uint32_t t1);   /* who said so at the end of that conversation, or 0 */
bool WHO_Listen(void);                   /* names heard are shown */
/* relay.c. Its switch isn't kept: always off at power-on, gX.relay_on is not read */
bool RELAY_On(void);
const char *RELAY_Set(bool on);          /* 0, or why it can't be turned on here */
void RELAY_Heard(const uint8_t *wire, uint8_t my_id);
bool RELAY_Next(uint32_t quiet, uint8_t (*pkt)[32], uint8_t *n);
void RELAY_Sent(bool went, uint32_t ms);
void RELAY_Forget(void);                 /* the frequency changed */
enum { RELAY_TEXTS = 0, RELAY_RECEIPTS, RELAY_LEFT };
uint16_t RELAY_Count(uint8_t what);
const char *RELAY_Why(void);             /* why the last one was left out, or 0 */
const char *RELAY_Now(void);             /* "Listening", or why it waits */
/* where.c */
bool WHERE_Mine(int32_t *la, int32_t *lo);   /* my position (gX.pos_*) */
void WHERE_Show(uint8_t msg);            /* the position in that text (TXR_At), as a screen over the one shown */

/* what others may ask of them */
uint16_t BLIFE_MinutesLeft(void);        /* 0xFFFF: unknown (just switched on, or charging) */
void BLIFE_Line(char *b);                /* "About 6 h left", "Charging", "Working it out"; b >= 24 */
uint8_t BLIFE_Health(void);              /* blifel.h BLH_*: 0 not measured yet, 1 good, 2 worn, 3 weak */
void TALK_Say(const char *words);        /* "channel 1 2 point 5": words of the vocabulary with spaces; unknown ones are left out */
void TALK_Where(void);                   /* the shown side's channel or frequency; again within 5 s, still there: the battery */
void TALK_Channel(void);                 /* the channel stepped to, never the battery */
bool TALK_Speaking(void);
const char *UI_Speak(char *value);       /* (ui.c) the app or menu row chosen, to say it, and its value (24 bytes); 0: none */
bool ALERT_Holds(void);                  /* wxalert.c looks at the weather channel now: no dual watch, no TEXT (APPS2_HoldsRadio) */
bool ALERT_Hold(void);                   /* a warning's data is coming in: the screen waits */
bool ALERT_CheckOpen(void);
bool ALERT_TxBegin(void);                /* before anything keys up (app.c); true: the receiver was on the weather channel */
bool PHONE_On(void);                     /* Bluetooth runs: no FM radio (FM_Start stops it and it comes back by itself). The
                                          * DAC's sounds go on: they need none of the memory it takes */
bool PHONE_Wanted(void);                 /* it is switched on (it may be waiting: the FM radio, a transmission) */
void PHONE_Set(bool on);                 /* the switch, until power-off (gX.bt_on: from power-on) */
void PHONE_Breathe(void);                /* in any loop that keeps the main loop waiting over half a second (a long sending, an
                                          * erase of many sectors): the link stays up. Costs nothing while Bluetooth is off;
                                          * about 50-200 us while it is on, so call it where that doesn't matter */
void PHONE_ForFm(void);                  /* fm.c: the FM radio is about to open */
void PHONE_Off(void);                    /* app.c: power-off, an empty battery */
bool PHONE_Hello(void);                  /* prog.c: the programming hello came over Bluetooth; then the session's bytes: */
int  PHONE_ProgReceive(uint8_t *b, int max, uint32_t ms);   /* -1: the link is gone */
void PHONE_ProgSend(const uint8_t *p, uint32_t n);
bool SIMPLE_On(void);                    /* simple mode runs: only its screen, the emergency card, what was allowed, PTT and the light */
const char *SIMPLE_Ptt(void);            /* PTT in simple mode: 0 it may send, else why not */
bool SIMPLE_May(uint8_t scr);            /* (1.0.5) a screen allowed in it: the games, the FM radio */
void SIMPLE_Rescue(void);                /* app.c at power-on: EXIT held 5 s leaves simple mode, whatever the code */
bool KEYS_Do(uint8_t fn);                /* keys.c: a KF_* function; false: nothing to do */
uint8_t KEYS_Fn(uint8_t keyf);           /* what that key does now (KF_*, the defaults filled in; PTT B: KF_DEFAULT = it transmits) */
const char *KEYS_Name(uint8_t keyf);     /* the same as a short word for Settings > Keys */
void KEYS_Step(uint8_t keyf, int dir);   /* the next choice */

#endif
