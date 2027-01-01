/* WaveX Mini / wavexradio.com: Open UV-5R Mini's cable update mode (src/open/update/update.c, the code in the core every
 * WaveX image starts with) on a PC: the cable on stdin/stdout, the internal flash a 1 MB array. At the hand-over it
 * writes the flash and the hand-over record to files and exits 0; a failure result exits 1.
 *
 *     update_host FLASH_OUT.bin RECORD_OUT.bin */
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "update/update.h"

static uint8_t flash[0x100000];
static const char *flash_out, *rec_out;

static int rd(uint8_t *b, int max, uint32_t ms)
{
	struct pollfd p = { 0, POLLIN, 0 };
	int n;
	if (poll(&p, 1, (int)ms) <= 0)
		return 0;
	n = (int)read(0, b, (size_t)max);
	if (n <= 0) {
		fprintf(stderr, "cable closed\n");
		exit(4);
	}
	return n;
}
static void wr(const uint8_t *b, int n) { fwrite(b, 1, (size_t)n, stdout); fflush(stdout); }
static void baud(uint32_t b) { fprintf(stderr, "baud %u\n", b); }
static int f_read(uint32_t a, uint8_t *b, uint32_t n) { if (a + n > sizeof flash) return -1; memcpy(b, flash + a, n); return 0; }
static int f_erase(uint32_t a)
{
	if ((a & 0xFFFu) || a + 0x1000u > sizeof flash)
		return -1;
	fprintf(stderr, "erase %05X\n", a);
	memset(flash + a, 0xFF, 0x1000);
	return 0;
}
static int f_prog(uint32_t a, const uint8_t *b, uint32_t n)
{
	if (a + n > sizeof flash)
		return -1;
	for (uint32_t i = 0; i < n; i++)
		flash[a + i] &= b[i];
	return 0;
}
static void handover(const uint8_t *rec, uint32_t n)
{
	FILE *f = fopen(flash_out, "wb");
	fwrite(flash, 1, sizeof flash, f);
	fclose(f);
	f = fopen(rec_out, "wb");
	fwrite(rec, 1, n, f);
	fclose(f);
	fprintf(stderr, "HANDOVER after step %u\n", gUpdateStep);
	exit(0);
}

const Variant_t gVariant = { "test", 0x95000u, 0xFD000u, 0x9D1Fu, 0x3Fu };   /* NRFB: src/open/variant/nrfb.c */

int main(int argc, char **argv)
{
	static const UPDATE_Port port = { rd, wr, baud, f_read, f_erase, f_prog, handover };
	int r;
	if (argc < 3)
		return 2;
	flash_out = argv[1];
	rec_out = argv[2];
	memset(flash, 0xFF, sizeof flash);
	r = UPDATE_Run(&port);
	fprintf(stderr, "UPDATE_Run returned 0x%02X at step %u\n", r, gUpdateStep);
	return 1;
}
