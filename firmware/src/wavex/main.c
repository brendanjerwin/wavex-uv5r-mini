/* WaveX Mini / wavexradio.com: the entry of the system (src/open/start.S calls main). It runs after Open UV-5R Mini's
 * core has checked the update-mode keys (PTT-A and = at power-on) and this system's header. */
#include "wavex/wx.h"
#include "wavex/fup.h"
#include "driver/system.h"
#include "driver/io.h"
#include "board.h"

/* the system header's build name (src/wavex/system.ld puts it in the 64-byte header the core checks) */
const char gSysBuild[40] __attribute__((section(".syshead.build"), used)) = "WaveX Mini " WX_VERSION;

/* For the WaveX installer: this image keeps the cable update mode. It is Open UV-5R Mini's core, which runs before this
 * system at every power-on, so no WaveX code can take it away. */
const char gWxUpdateMark[] __attribute__((section(".wxmark"), used)) = "WAVEX-UPDATE-MODE/1 core=open-uv5r-mini";

#ifdef WX_TRY
__asm__(".section .entry,\"ax\"\n.space 128\n.text\n");
#endif

int main(void)
{
	uint32_t next;

	SYSTEM_TimeInit();
	if (!FLASH2_Ok()) {              /* half an image (an update cut off, never seen): its fonts aren't there, so nothing is
	                                  * drawn or sent; the light says so, and PTT-A + the three-line key updates it again */
		BOARD_Init();
		IO_Lamp(true);
		for (;;)
			SYSTEM_WatchdogClear();
	}
	FUP_Boot();                      /* (0.2.7) a new WaveX that came over the cable waits: it goes in now */
	APP_Init();
	next = SYSTEM_Ms();
	for (;;) {
		APP_Tick();
		next += WX_TICK_MS;
		if ((int32_t)(SYSTEM_Ms() - next) > 100)
			next = SYSTEM_Ms();          /* far behind (a long draw or flash write): start counting again */
		SYSTEM_WaitUntil(next);
	}
}
