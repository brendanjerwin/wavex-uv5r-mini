/* WaveX Mini / wavexradio.com: THE TALKING RADIO (0.2.0). It says the channel or the frequency, the battery, the menus,
 * a new text, a weather warning, with our own words (voicedata.c, tools/gen_voice.py) through the MCU's DAC to the
 * speaker (snd.c), never through the radio chip's tone generator: nothing of it is ever sent. Our own code.
 *
 * gX.talk: 0 off, 1 when asked (a key set to Speak: KF_SPEAK), 2 also every new channel, frequency or side, a new text.
 * gX.talk_what bit 0: the apps' and menus' names too. gX.talk_vol: 0 as the radio's volume, 1-15.
 *
 * It never talks over a signal: nothing is said while the squelch is open or the radio sends, and a signal or PTT cuts it
 * short. Turning quickly it waits until the channel has stayed for 0.4 s.
 *
 * The sound doesn't depend on the main loop, which can take 0.1 s for a screen: Timer 1's interrupt (5 ms; nothing else
 * here uses it) decodes 16 ms at a time into fmrx.c's queue (64 ms) and that into the DAC's ring (21 ms). Should the
 * interrupt not come (Bluetooth starting clears the interrupts), the main loop does the same work: worse, but it never
 * hangs. Memory: about 1.3 KB of variables, none from the FM radio's heap, so it works the same with Bluetooth on (the
 * DAC's driver takes no memory either, and its ring is outside what the screen's frame takes then). With the FM radio
 * playing the DAC is the FM radio's: the voice is silent. */
#include "wavex/ext.h"
#include "wavex/snd.h"
#include "wavex/voice.h"
#include "bsp/ac695n.h"
#include "driver/irq.h"
#include "driver/system.h"
#include "platform/jl_sdk/fmrx.h"

extern bool FLASH2_Ok(void);
extern uint16_t BLIFE_MinutesLeft(void) __attribute__((weak));     /* blife.c */

#define Q_MAX      48u
#define Q_PAUSE    0xFEu                     /* a moment of silence between two parts */
#define SETTLE_MS  400u
#define AGAIN_MS   5000u                     /* asked again within this: the battery */

static VoiceDec s_dec;
static int16_t  s_pcm16[VOICE_FRAME];
static uint8_t  s_q[Q_MAX];
static volatile uint8_t s_qn, s_qi, s_gap;   /* words queued, the next one, frames of silence still to go */
static volatile bool    s_run, s_in, s_word; /* speaking; the interrupt is at work; a word is being decoded */
static volatile uint8_t s_beat;              /* the interrupt's sign of life */
static uint8_t  s_beat_was, s_miss;
static uint16_t s_gain;                      /* of 256 */
static uint32_t s_end_ms, s_ask_ms, s_ask_at;
static bool     s_told;                      /* asked a moment ago: again is the battery */

/* ------------------------------------------------------------------------------------------- the sound */
static void feed(void)                       /* a frame if there is room for one, then the DAC */
{
	if (!s_run || s_in)
		return;
	s_in = true;
	if (FMRX_PcmQueued() <= 512u - VOICE_FRAME) {
		bool got = false;
		if (s_gap) {
			s_gap--;
			for (unsigned i = 0; i < VOICE_FRAME; i++)
				s_pcm16[i] = 0;
			got = true;
		} else {
			if (!s_word && s_qi < s_qn) {
				uint8_t w = s_q[s_qi++];
				if (w == Q_PAUSE)
					s_gap = 14;
				else {
					VOICE_Start(&s_dec, w);
					s_word = true;
				}
			}
			if (s_word) {
				got = VOICE_Next(&s_dec, s_pcm16);
				if (!got) {
					s_word = false;
					s_gap = 2;
				}
				for (unsigned i = 0; got && i < VOICE_FRAME; i++)
					s_pcm16[i] = (int16_t)(s_pcm16[i] * (int32_t)s_gain >> 8);
			}
		}
		if (got)
			FMRX_PcmPut(s_pcm16, VOICE_FRAME);
	}
	FMRX_PcmPump();
	s_in = false;
}

static volatile bool s_beeps;                /* (1.0.5) a beep plays: fed here too (a key's screen took longer than the DAC's 21 ms) */
#ifdef __PI32V2__
#define T1_CON REG32(0x001E0500u)            /* as Timer 2 (driver/system.c): bit 0 count, 2-3 = 2 the crystal, 4-7 = 3 / 64, */
#define T1_CNT REG32(0x001E0504u)            /* bit 14 clears the interrupt; interrupt 5 (driver/wire.c, not used here) */
#define T1_PRD REG32(0x001E0508u)
static IRQ_HANDLER void t1_irq(void)
{
	T1_CON |= 1u << 14;
	s_beat++;
	feed();
	if (s_beeps)
		FMRX_BeepPump();
}

static void timer(bool on)
{
	if (on) {
		if (!IRQ_GlobalIsOn())
			IRQ_InitKeep();                  /* every source off first, as driver/wire.c does */
		T1_CON = 1u << 14;
		T1_CNT = 0;
		T1_PRD = 375u * 5u - 1u;             /* 5 ms */
		T1_CON = 1u << 0 | 2u << 2 | 3u << 4;
		IRQ_Request(5, 3, t1_irq);
		IRQ_GlobalOn();
	} else {
		IRQ_Free(5);
		T1_CON = 1u << 14;
	}
}
#else
static void timer(bool on) { (void)on; }
#endif

static void beep_feed(bool on)
{
	if (on == s_beeps)
		return;
	s_beeps = on;
	if (!s_run)
		timer(on);
}

static void quiet(void)                      /* silent, now */
{
	if (!s_run)
		return;
	s_run = false;
	timer(s_beeps);
	s_qn = s_qi = 0;
	s_word = false;
	SND_Voice(false);
}

static bool may(void) { return !APP_Transmitting() && !WR_Open() && !FM_On() && FLASH2_Ok(); }

static bool begin(void)                      /* before the words are queued */
{
	unsigned v = gX.talk_vol ? gX.talk_vol : gWxVolume;

	quiet();
	if (!may())
		return false;
	if (gListen != gActive && DW_On())
		DW_Reset();                          /* dual watch was looking away: home first, it waits while we talk */
	if (!SND_Voice(true))
		return false;
	s_gain = (uint16_t)(v ? 8u + v * v * 172u / 225u : 6u);
	s_qn = s_qi = 0;
	s_gap = 3;                               /* 48 ms: the speaker's amp is on before the first word */
	s_word = false;
	return true;
}

/* what it was saying is old: faded out; TALK_Tick ends it once that has played (0.2.2, a tester: "audio artifacts") */
static void hush(void)
{
	uint32_t was;

	if (!s_run)
		return;
	was = IRQ_Save();
	s_qn = s_qi = 0;
	s_word = false;
	s_gap = 0;
	FMRX_PcmFade();
	IRQ_Restore(was);
}

static void put(uint8_t w)
{
	if (s_qn < Q_MAX)
		s_q[s_qn++] = w;
}

static void go(void)
{
	if (!s_qn) {
		SND_Voice(false);
		return;
	}
	s_end_ms = 0;
	s_miss = 0;
	s_beat_was = s_beat;
	s_run = true;
	timer(true);
}

/* ------------------------------------------------------------------------------------------- the words */
static bool alnum(char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); }
static char low(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

static void letters(const char *w, unsigned n)
{
	for (unsigned i = 0; i < n; i++) {
		int v = VOICE_Find(w + i, 1);
		if (v >= 0)
			put((uint8_t)v);
	}
}

static int find(char *w, unsigned n)         /* the word, or the same with or without an s at its end; w has room for one more */
{
	int v = VOICE_Find(w, n);
	if (v < 0 && n > 3u && w[n - 1u] == 's')
		v = VOICE_Find(w, n - 1u);
	else if (v < 0 && n > 3u) {
		w[n] = 's';
		v = VOICE_Find(w, n + 1u);
	}
	return v;
}

/* a text: its known words; numbers digit by digit with their point; ABBREVIATIONS letter by letter; any other word not
 * known is left out, or (spell: a channel's name) read letter by letter too. A comma is a pause */
static void words(const char *t, bool spell)
{
	char w[16];
	unsigned n = 0;
	bool caps = true;

	for (;; t++) {
		char c = low(*t);
		bool digit = c >= '0' && c <= '9';
		if (c == '\'' && n)
			continue;                        /* can't */
		if (alnum(c) && n < sizeof w - 1u && (!n || digit == (w[n - 1u] >= '0' && w[n - 1u] <= '9'))) {
			if (*t >= 'a' && *t <= 'z')
				caps = false;
			w[n++] = c;                      /* (a number and a word written together are two words) */
			continue;
		}
		if (n) {
			int v = find(w, n);
			if (n == 1u && !spell && !caps)
				;                            /* "5 s", "12.5k": the number says it */
			else if (v >= 0)
				put((uint8_t)v);
			else if (spell || caps)
				letters(w, n);
			else                             /* "Scanner": what it starts with, if that is a word */
				for (unsigned k = n - 1u; k >= 4u; k--)
					if ((v = VOICE_Find(w, k)) >= 0) {
						put((uint8_t)v);
						break;
					}
			n = 0;
			caps = true;
			if (alnum(c)) {
				if (*t >= 'a' && *t <= 'z')
					caps = false;
				w[n++] = c;
				continue;
			}
		}
		if (c == '.' && t[1] >= '0' && t[1] <= '9')
			words("point", false);
		else if (c == '%')
			words("percent", false);
		else if (c == '+')
			words("plus", false);
		else if (c == ',')
			put(Q_PAUSE);
		if (!c)
			return;
	}
}

static void frequency(uint32_t f10)
{
	char b[16];
	int n;
	wx_freq(b, f10);
	n = wx_strlen(b);
	while (n > 5 && b[n - 1] == '0' && b[n - 2] != '.')
		b[--n] = 0;
	words(b, false);
}

static void number(uint32_t v)
{
	char b[12];
	wx_dec(b, v, 0);
	words(b, false);
}

static void where(bool asked)
{
	const WxSide *d = &gSide[gActive];

	if (d->mode == MODE_CH && d->ch_ok) {
		words("channel", false);
		number(d->ch + 1u);
		put(Q_PAUSE);
		if (d->name[0])
			words(d->name, true);
		else
			frequency(d->t.rx);
	} else
		frequency(d->t.rx);
	if (!asked)
		return;
	if (!d->t.tx)
		words(",receive only", false);
	else if (d->t.tx != d->t.rx)
		words(d->t.tx > d->t.rx ? ",plus offset" : ",minus offset", false);
}

static void battery(void)
{
	uint16_t cv = BATT_CentiVolts(), m = 0xFFFF;

	words("battery", false);
	if (BATT_Percent() != 0xFFu) {
		number(BATT_Percent());
		words("percent", false);
	}
	if (cv) {
		char b[16];
		wx_dec(b, cv / 100u, 0);
		words(b, false);
		words("point", false);
		number(cv / 10u % 10u);
		words("volts", false);
	}
	if (BLIFE_MinutesLeft)
		m = BLIFE_MinutesLeft();
	if (m != 0xFFFFu) {
		put(Q_PAUSE);
		if (m >= 60u) {
			number(m / 60u);
			words("hours", false);
		} else {
			number(m);
			words("minutes", false);
		}
		words("left", false);
	}
}

void TALK_Say(const char *w)
{
	if (!gX.talk || !begin())
		return;
	words(w, false);
	go();
}

static uint32_t place(void)                  /* the shown side and what it is on */
{
	const WxSide *d = &gSide[gActive];
	return d->t.rx ^ (uint32_t)d->mode << 31 ^ (d->mode == MODE_CH ? (uint32_t)d->ch << 21 : 0) ^ (uint32_t)gActive << 30;
}

void TALK_Channel(void)                      /* (1.0.7) a step to another channel: never the battery, however quick */
{
	s_told = false;
	if (!begin())
		return;
	where(true);
	go();
}

void TALK_Where(void)
{
	uint32_t now = SYSTEM_Ms(), at = place();
	bool batt = s_told && now - s_ask_ms < AGAIN_MS && at == s_ask_at;

	if (!begin())                            /* (1.0.6, ) asked for, so said with Voice off too: that is for by itself */
		return;                              /* a signal is heard, or the FM radio plays */
	if (batt)
		battery();
	else
		where(true);
	s_told = !batt;
	s_ask_ms = now;
	s_ask_at = at;
	go();
}

bool TALK_Speaking(void) { return s_run; }

/* ------------------------------------------------------------------------------------------- by itself */
static uint32_t s_was, s_said, s_new_ms;     /* what the shown side is on: last seen, last said */
static bool     s_new, s_first = true;
static uint8_t  s_side = 0xFF, s_texts;
static const char *s_menu, *s_menu_said;
static uint32_t s_menu_ms;
static char     s_val[14];                   /* the menu row's value last seen */

static bool same_val(const char *a)
{
	int i = 0;
	while (i < (int)sizeof s_val - 1 && a[i] && a[i] == s_val[i])
		i++;
	return i == (int)sizeof s_val - 1 || a[i] == s_val[i];
}

static void by_itself(uint32_t now)
{
	const WxSide *d = &gSide[gActive];
	uint32_t is = d->t.rx ^ (uint32_t)d->mode << 31 ^ (d->mode == MODE_CH ? (uint32_t)d->ch << 21 : 0);

	if (is != s_was || gActive != s_side) {
		s_new = true;
		s_new_ms = now;
		s_was = is;
		if (gActive != s_side && !s_first)
			s_said = ~is;                    /* the other side: always said */
		s_side = gActive;
		if (s_run && gX.talk >= 2u)
			hush();                          /* turning on: what it was saying is old */
	}
	if (s_new && now - s_new_ms >= SETTLE_MS && !SCAN_On() && !gEntryN) {
		s_new = false;
		if (gX.talk >= 2u && is != s_said && UI_Now() == SCR_MAIN && begin()) {
			where(false);
			go();
		}
		s_said = is;
		s_first = false;
	}
	if (TXR_Unread() > s_texts && gX.talk >= 2u && !APP_Transmitting())
		TALK_Say("new text message");
	s_texts = TXR_Unread();
}

static void menus(uint32_t now)              /* the app or the row chosen, and its value */
{
	char v[24] = "";
	const char *m = UI_Speak(v);

	if (!m) {
		s_menu = s_menu_said = 0;
		return;
	}
	if (m != s_menu || !same_val(v)) {
		s_menu = m;
		wx_strcpy(s_val, v, sizeof s_val);
		s_menu_ms = now;
		hush();
		return;
	}
	if (s_menu_ms && now - s_menu_ms >= SETTLE_MS - 100u) {
		s_menu_ms = 0;
		if (begin()) {
			if (m != s_menu_said)
				words(m, false);
			if (v[0]) {
				if (m != s_menu_said)
					put(Q_PAUSE);
				words(v, false);
			}
			go();
		}
		s_menu_said = m;
	}
}

void TALK_Tick(void)
{
	uint32_t now = SYSTEM_Ms();

	gBeepFeed = beep_feed;
	SND_Hold(SND_TALK, gX.talk >= 2u);       /* the DAC ready, so a word comes at once */
	SND_Hold(SND_KEYS, gX.key_beep != 0);    /* (1.0.4) and the key beep */
	if (s_run) {
		if (!may())
			quiet();
		else if (s_beat == s_beat_was) {     /* no interrupt since the last look (they come every 5 ms) */
			if (++s_miss >= 2u) {
				uint32_t was = IRQ_Save();
				feed();
				IRQ_Restore(was);
			}
		} else {
			s_beat_was = s_beat;
			s_miss = 0;
		}
		if (s_run && s_qi >= s_qn && !s_word && !s_gap && !FMRX_PcmQueued()) {
			if (!s_end_ms)
				s_end_ms = now | 1u;
			else if (now - s_end_ms >= 40u)  /* the DAC's ring has played out */
				quiet();
		}
	}
	if (!gX.talk) {
		s_first = true;
		return;
	}
	by_itself(now);
	if (gX.talk_what & 1u)
		menus(now);
}
