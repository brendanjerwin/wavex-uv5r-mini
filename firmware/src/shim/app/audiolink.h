/* WaveX Mini / wavexradio.com: stands in for Open UV-5R Mini's app/audiolink.h (their audio link to a phone, which
 * WaveX Mini does not have). Their FM receiver glue (platform/jl_sdk/fmrx.c) hands an app's decoded voice to it from
 * FMRX_PcmPut; WaveX Mini's AUDIO_Pcm8k (src/wavex/fm.c) does nothing with it. */
#ifndef APP_AUDIOLINK_H
#define APP_AUDIOLINK_H
#include <stdint.h>
void AUDIO_Pcm8k(const int16_t *x, uint32_t n);
#endif
