/* WaveX Mini / wavexradio.com: the head of the image's second part (system.ld flash2). FLASH2_Ok says whether it belongs to
 * this system: a radio is always sent the whole image, so it does, and nothing big is read before that is known. */
#include "wavex/wx.h"

const char gFlash2[40] __attribute__((section(".flash2.head"), used, aligned(4))) = "WX2FLASH" WX_VERSION;

bool FLASH2_Ok(void)
{
	static const char want[] = "WX2FLASH" WX_VERSION;
	const volatile char *p = gFlash2;
	for (unsigned i = 0; i < sizeof want; i++)
		if (p[i] != want[i])
			return false;
	return true;
}
