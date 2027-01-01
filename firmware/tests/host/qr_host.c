/* WaveX Mini / wavexradio.com: the QR encoder (src/wavex/qr.c) on the PC. Encodes payloads of every length that
 * changes the version or the level (1 to 106 bytes), with every mask forced and with the best one, checks the version
 * and level chosen against the standard's capacity table, and writes each code as a picture (4 pixels a module, a
 * border of 4 modules) with what it holds, for tests/qr_check.py to read with a decoder of its own and OpenCV's.
 *
 *     ./build/qr_host build/qr
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wavex/qr.h"

static int fails;
static FILE *manifest, *best;           /* best: the codes made with the mask the encoder chose */
static int count;

/* the byte-mode capacities of ISO/IEC 18004 table 7, versions 1-5, levels L and M */
static const int CAP[5][2] = { { 17, 14 }, { 32, 26 }, { 53, 42 }, { 78, 62 }, { 106, 84 } };

static void write_pgm(const QrCode *q, const char *path)
{
	int border = 4, sc = 4, n = (q->size + 2 * border) * sc;
	FILE *f = fopen(path, "wb");
	fprintf(f, "P5\n%d %d\n255\n", n, n);
	for (int y = 0; y < n; y++)
		for (int x = 0; x < n; x++)
			fputc(QR_Dark(q, x / sc - border, y / sc - border) ? 0 : 255, f);
	fclose(f);
}

static void one(const char *dir, const uint8_t *data, int len, int mask, uint8_t ecl_max)
{
	QrCode q;
	char path[256];
	int want_v = 0, want_e = 0;

	for (int v = 1; v <= 5 && !want_v; v++) {
		if (ecl_max == QR_ECL_M && len <= CAP[v - 1][1]) {
			want_v = v;
			want_e = QR_ECL_M;
		} else if (len <= CAP[v - 1][0]) {
			want_v = v;
			want_e = QR_ECL_L;
		}
	}
	if (!QR_Encode(&q, data, (uint16_t)len, mask, ecl_max)) {
		if (want_v) {
			printf("FAIL %d bytes: refused, version %d fits\n", len, want_v);
			fails++;
		}
		return;
	}
	if (!want_v || q.ver != want_v || q.ecl != want_e || q.size != 17 + 4 * want_v || (mask >= 0 && q.mask != mask)) {
		printf("FAIL %d bytes: version %d-%c mask %d, expected %d-%c\n", len, q.ver, q.ecl ? 'M' : 'L', q.mask, want_v,
		       want_e ? 'M' : 'L');
		fails++;
	}
	snprintf(path, sizeof path, "%s/qr%03d.pgm", dir, count);
	write_pgm(&q, path);
	fprintf(manifest, "qr%03d.pgm %d %c %d ", count, q.ver, q.ecl ? 'M' : 'L', q.mask);
	for (int i = 0; i < len; i++)
		fprintf(manifest, "%02x", data[i]);
	fprintf(manifest, "\n");
	if (mask < 0)
		fprintf(best, "qr%03d.pgm\n", count);
	count++;
}

int main(int argc, char **argv)
{
	const char *dir = argc > 1 ? argv[1] : "build/qr";
	char path[256];
	uint8_t d[120];
	static const char *URLS[] = {
		"https://wavexradio.com/c#f=146.52",
		"https://wavexradio.com/c#f=146.94&o=-0.6&t=100.0&r=100.0&n=RPT+146.940",
		"https://wavexradio.com/c#f=462.675&o=5&t=141.3&r=141.3&n=GMRS+20",
		"https://wavexradio.com/c#f=446.00625&w=n",
		"https://wavexradio.com/c#f=1296&x=1",
		"https://wavexradio.com/c#f=118.3&x=1&m=am&n=AIR+TWR",
		"https://wavexradio.com/c#f=442.1&o=5&t=D023N&r=D023I&w=n&n=%23%25%26%2B%3D%2F%3F%40%27%2C%3A%21",
	};
	unsigned seed = 12345;

	snprintf(path, sizeof path, "%s/manifest.txt", dir);
	manifest = fopen(path, "w");
	snprintf(path, sizeof path, "%s/best.txt", dir);
	best = fopen(path, "w");
	if (!manifest) {
		printf("FAIL can't write %s\n", path);
		return 1;
	}
	/* every length at the edges of the table, both level rules, the best mask */
	for (int len = 1; len <= 107; len++) {
		bool edge = len <= 3 || len == 107;
		for (int v = 0; v < 5; v++)
			for (int e = 0; e < 2; e++)
				if (len >= CAP[v][e] - 1 && len <= CAP[v][e] + 1)
					edge = true;
		if (!edge)
			continue;
		for (int i = 0; i < len; i++) {
			seed = seed * 1103515245u + 12345u;
			d[i] = (uint8_t)(seed >> 16);
		}
		one(dir, d, len, -1, QR_ECL_M);
		one(dir, d, len, -1, QR_ECL_L);
	}
	/* every mask, in every version and level */
	for (int v = 1; v <= 5; v++)
		for (int e = 0; e < 2; e++)
			for (int m = 0; m < 8; m++) {
				int len = CAP[v - 1][e] - (m % 3);
				if (len <= (v > 1 ? CAP[v - 2][e] : 0))
					len = CAP[v - 1][e];
				for (int i = 0; i < len; i++)
					d[i] = (uint8_t)("WaveX Mini QR ")[i % 14];
				one(dir, d, len, m, (uint8_t)e);
			}
	/* the links SHARE makes */
	for (unsigned i = 0; i < sizeof URLS / sizeof URLS[0]; i++)
		one(dir, (const uint8_t *)URLS[i], (int)strlen(URLS[i]), -1, QR_ECL_M);
	fclose(manifest);
	fclose(best);
	/* too long: refused */
	{
		QrCode q;
		memset(d, 'A', sizeof d);
		if (QR_Encode(&q, d, 107, -1, QR_ECL_M)) {
			printf("FAIL 107 bytes were taken\n");
			fails++;
		}
	}
	printf(fails ? "FAILED %d\n" : "ok   %d codes written (versions 1-5, L and M, every mask)\n", fails ? fails : count);
	return fails != 0;
}
