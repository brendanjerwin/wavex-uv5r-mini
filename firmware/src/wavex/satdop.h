/* WaveX Mini / wavexradio.com: SAT's Doppler shift (satdop.c), apart from the app so the PC tests can run it alone
 * (tests/host/sat_host.c: against a circular orbit). Our own code; no hardware here. */
#ifndef WAVEX_SATDOP_H
#define WAVEX_SATDOP_H

#include <stdint.h>

/* the range rate (m/s, + closing) t10 tenths of a second after the rise of a pass len10 tenths long, for an orbit
 * with speed v (m/s, times Re / a) and overhead half pass L (s): a straight flyby at the distance that gives the pass
 * that length (an overhead one lasts 2 L), at v far off */
int32_t  SAT_RangeRate(uint16_t v, uint16_t L, uint32_t len10, int32_t t10);
uint32_t SAT_Heard(uint32_t f10, int32_t rr);    /* what is heard (10 Hz) of f10 sent from something closing at rr */
uint32_t SAT_ToSend(uint32_t f10, int32_t rr);   /* what to send (10 Hz) to be heard on f10 by it */

#endif
