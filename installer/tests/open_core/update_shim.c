/* WaveX UV-5R Mini installer: a PC shim around Open UV-5R Mini's cable update mode (their src/update/update.c).
 * WaveX / wavexradio.com. Our own code; Open's sources are compiled next to it from a copy, under their licence.
 *
 * The cable is this process's stdin (bytes from the host) and stdout (bytes to the host). The internal flash is a
 * 1 MiB array in memory. Every erase and program is logged to stderr, and refused outside the loader store
 * (0xF9000-0xFD000 on NRFB), so a write anywhere else shows up as an error. At the hand-over, the store and the
 * hand-over record are written to the file named by argv[1] and the process exits 0. If UPDATE_Run returns (a
 * failure), the code is printed and the process exits 3.
 *
 * usage: update_shim OUT.bin            (run it under `unshare -rn`: no network)
 */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "update/update.h"

#define FLASH_SIZE  0x100000u
#define STORE_LO    0xF9000u       /* NRFB: VM end 0xFD000 - 0x4000 */
#define STORE_HI    0xFD000u

static uint8_t g_flash[FLASH_SIZE];
static const char *g_out;
static unsigned g_erases, g_programs, g_refused;

static int port_read(uint8_t *buf, int max, uint32_t timeout_ms)
{
	struct pollfd p = { .fd = 0, .events = POLLIN };
	int t = timeout_ms >= 0x7FFFFFFFu ? -1 : (int)timeout_ms;
	int r;
	do r = poll(&p, 1, t); while (r < 0 && errno == EINTR);
	if (r <= 0)
		return 0;
	ssize_t n = read(0, buf, (size_t)max);
	if (n <= 0) {
		fprintf(stderr, "SHIM host closed the line\n");
		exit(4);
	}
	return (int)n;
}

static void port_write(const uint8_t *buf, int len)
{
	while (len > 0) {
		ssize_t n = write(1, buf, (size_t)len);
		if (n <= 0) {
			if (errno == EINTR)
				continue;
			exit(5);
		}
		buf += n;
		len -= (int)n;
	}
}

static void port_set_baud(uint32_t baud) { fprintf(stderr, "SHIM baud %u\n", baud); }

static int port_flash_read(uint32_t addr, uint8_t *buf, uint32_t len)
{
	if (addr >= FLASH_SIZE || len > FLASH_SIZE - addr)
		return -1;
	memcpy(buf, &g_flash[addr], len);
	return 0;
}

static int in_store(uint32_t addr, uint32_t len) { return addr >= STORE_LO && len <= STORE_HI - addr; }

static int port_flash_erase_4k(uint32_t addr)
{
	if ((addr & 0xFFFu) || !in_store(addr, 0x1000u)) {
		fprintf(stderr, "SHIM REFUSED erase 0x%05X\n", addr);
		g_refused++;
		return -1;
	}
	memset(&g_flash[addr], 0xFF, 0x1000u);
	g_erases++;
	fprintf(stderr, "SHIM erase 0x%05X\n", addr);
	return 0;
}

static int port_flash_program(uint32_t addr, const uint8_t *buf, uint32_t len)
{
	if (!len || !in_store(addr, len) || (addr & ~0xFFu) != ((addr + len - 1u) & ~0xFFu)) {
		fprintf(stderr, "SHIM REFUSED program 0x%05X + %u\n", addr, len);
		g_refused++;
		return -1;
	}
	for (uint32_t i = 0; i < len; i++)
		g_flash[addr + i] &= buf[i];           /* NOR flash: programming only clears bits */
	g_programs++;
	return 0;
}

static void port_handover(const uint8_t *record, uint32_t len)
{
	FILE *f = fopen(g_out, "wb");
	if (!f)
		exit(6);
	/* OUT.bin: the store window 0xF9000-0xFD000 as it is in flash, then the RAM hand-over record */
	fwrite(&g_flash[STORE_LO], 1, STORE_HI - STORE_LO, f);
	fwrite(record, 1, len, f);
	fclose(f);
	fprintf(stderr, "SHIM handover record %u bytes; %u erases, %u programs, %u refused\n", len, g_erases, g_programs, g_refused);
	exit(g_refused ? 7 : 0);
}

int main(int argc, char **argv)
{
	static const UPDATE_Port port = {
		port_read, port_write, port_set_baud, port_flash_read, port_flash_erase_4k, port_flash_program, port_handover,
	};
	if (argc < 2) {
		fprintf(stderr, "usage: update_shim OUT.bin\n");
		return 2;
	}
	g_out = argv[1];
	/* the flash as an earlier update could leave it: settings in the VM banks, an old loader in the store */
	memset(g_flash, 0xFF, sizeof(g_flash));
	for (uint32_t i = 0; i < 0x100u; i++)
		g_flash[0x95000u + i] = (uint8_t)i;
	memset(&g_flash[0xF9100u], 'Z', 0xF0Cu);
	setvbuf(stderr, NULL, _IONBF, 0);
	int r = UPDATE_Run(&port);
	fprintf(stderr, "SHIM UPDATE_Run returned 0x%02X (step %u, offset 0x%X, retries %u)\n", r, gUpdateStep, gUpdateOff, gUpdateRetries);
	return 3;
}
