/* WaveX Mini / wavexradio.com: a QR code encoder (ISO/IEC 18004 model 2): byte mode, versions 1-5, error correction
 * M where the data fits, else L, the smallest version that holds it, the mask with the lowest penalty. Our own code. */
#ifndef WAVEX_QR_H
#define WAVEX_QR_H

#include <stdbool.h>
#include <stdint.h>

#define QR_MAXV 5u                          /* 37 x 37 modules: 111 px at 3 px a module, on the 128 px screen */
#define QR_MAXN (17u + 4u * QR_MAXV)
enum { QR_ECL_L = 0, QR_ECL_M = 1 };

typedef struct {
	uint8_t ver, size, ecl, mask;           /* size = 17 + 4 x ver modules */
	uint8_t m[(QR_MAXN * QR_MAXN + 7u) / 8u];   /* the modules, a bit each, row by row: 1 = dark */
} QrCode;

/* data: up to 106 bytes (version 5-L). mask: 0-7 to force one (tests), -1 the best. ecl_max: QR_ECL_M (M where it
 * fits, else L) or QR_ECL_L (L only). false: too long. */
bool    QR_Encode(QrCode *q, const uint8_t *data, uint16_t len, int mask, uint8_t ecl_max);
bool    QR_Dark(const QrCode *q, int x, int y);
uint8_t QR_Capacity(uint8_t ver, uint8_t ecl);   /* bytes in byte mode */

#endif
