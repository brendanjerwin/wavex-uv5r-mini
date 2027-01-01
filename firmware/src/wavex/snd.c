/* WaveX Mini / wavexradio.com: sounds through the MCU's audio DAC (snd.h). Our own code. */
#include "wavex/snd.h"
#include "wavex/wx.h"
#include "driver/system.h"
#include "platform/jl_sdk/fmrx.h"

#define SND_IDLE_MS 3000u                    /* closed this long after the last sound, unless held */

static bool     s_open;                      /* we had the DAC opened for sounds (fmrx.c's beeps) */
static uint8_t  s_hold;
static bool     s_voice;                     /* the talking radio has it */
static uint32_t s_last;

static bool ok_now(void) { return !APP_Transmitting() && !FM_On(); }

bool SND_Play(uint16_t hz, uint16_t ms)
{
	if (!ok_now() || !hz || !ms)
		return false;
	/* the first time after a power-on (or after the FM radio had it) this opens the DAC: JieLi's trim (once a
	 * power-on), then its start (fmrx.c FMRX_BeepPrepare) */
	if (!FMRX_Tone2(hz, 0, ms))
		return false;
	s_open = true;
	s_last = SYSTEM_Ms() + ms;
	return true;
}

void SND_Stop(void)
{
	if (s_open)
		FMRX_Tone2(0, 0, 0);
}

bool SND_Voice(bool on)
{
	if (on) {
		if (!ok_now() || !FMRX_PcmStart())
			return false;
		s_open = s_voice = true;
	} else if (s_voice) {
		s_voice = false;
		FMRX_PcmStop();
		s_last = SYSTEM_Ms();
	}
	return true;
}

void SND_Hold(uint8_t who, bool on)
{
	if (on == ((s_hold & who) != 0) && (!on || s_open || !ok_now()))
		return;                              /* nothing new (asked every tick by some) */
	if (on) {
		s_hold |= who;
		if (!s_open && ok_now() && FMRX_BeepPrepare())   /* ready now, so the first sound comes at once */
			s_open = true;
	} else
		s_hold &= (uint8_t)~who;
	s_last = SYSTEM_Ms();
}

void SND_Tick(void)
{
	if (!s_open)
		return;
	if (FM_On()) {                           /* the FM radio took the DAC (fmrx.c closes the beeps for it) */
		s_open = false;
		return;
	}
	FMRX_BeepTick(WX_TICK_MS);
	if (!s_hold && !s_voice && !FMRX_Beeping() && (int32_t)(SYSTEM_Ms() - s_last) > (int32_t)SND_IDLE_MS) {
		FMRX_BeepOff();                      /* nobody needs it: closed (it costs power while open) */
		s_open = false;
	}
}

bool SND_Playing(void) { return s_open && FMRX_Beeping(); }
