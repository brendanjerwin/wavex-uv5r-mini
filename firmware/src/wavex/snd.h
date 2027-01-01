/* WaveX Mini / wavexradio.com: sounds through the MCU's audio DAC (0.1.2): CLOCK's alarm, FOX's pitch and clicks, the
 * key beep. Never the BK4819's tone generator (on these radios its key tone was heard
 * on the air: Open UV-5R Mini's notes). Our own code, on Open UV-5R Mini's DAC beeps (platform/jl_sdk/fmrx.c:
 * FMRX_Tone2, FMRX_BeepTick; JieLi's DAC library): the speaker amp is on only while a sound plays. No sound while
 * transmitting, and none while the FM radio has the DAC. The DAC opens at the first sound and closes again 3 s after
 * the last one, unless something holds it open (FOX while shown; the key beep while it is on): opening
 * it takes a moment, so a sound that must come at once has it ready.
 * With Bluetooth on (0.2.0) all this goes on: the DAC's driver takes no memory from the FM radio's heap (the screen's
 * frame is there then), its ring is outside it, and the DAC, opened before Bluetooth starts, isn't closed until it stops. */
#ifndef WAVEX_SND_H
#define WAVEX_SND_H

#include <stdbool.h>
#include <stdint.h>

enum { SND_KEYS = 1, SND_APP = 2, SND_TALK = 4 };   /* who holds the DAC open (SND_Hold) */
bool SND_Play(uint16_t hz, uint16_t ms);     /* false: not now (sending, the FM radio plays, the DAC didn't open) */
void SND_Stop(void);                         /* the sound playing ends now (softly) */
void SND_Hold(uint8_t who, bool on);         /* keep the DAC open (opened now) / let it close when idle */
void SND_Tick(void);                         /* every 10 ms (APPS3_Background): feeds the DAC, the amp off after */
bool SND_Playing(void);
bool SND_Voice(bool on);                     /* (0.2.0) talk.c has the DAC for its words (no beep over them); off: silent at once */

#endif
