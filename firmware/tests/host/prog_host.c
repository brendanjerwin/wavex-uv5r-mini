/* WaveX Mini / wavexradio.com: src/wavex/prog.c (the cable programming server) on a PC, its cable on stdin/stdout and
 * its external flash a file. The flash stub is strict: any erase or program outside 0x0000-0xAFFF (what CHIRP and the
 * installer's restore may change) is counted and fails the run.
 *
 * WX_X=1: the run uses the WaveX commands (proglink.c, tests/link_cross.mjs), whose areas may change too. Everything around
 * the server is link_stubs.inc.
 *
 *     prog_host IN.bin OUT.bin      (OUT.bin is written when stdin closes; exit 3 if anything outside was touched) */
#include <poll.h>
#include "link_stubs.inc"

void UART_Init(uint32_t b) { (void)b; }
void UART_FixedPinsOff(void) {}
uint32_t UART_RouteBits(int r) { (void)r; return 0; }
void UART_RouteSkip(int r, uint32_t m) { (void)r; (void)m; }
void UART_Send(const uint8_t *d, uint32_t n) { fwrite(d, 1, n, stdout); fflush(stdout); }
void FM_Stop(void) {}                     /* fm.c: the FM radio off for a session */

int UART_Receive(uint8_t *b, int max, uint32_t timeout_ms)
{
	struct pollfd p = { 0, POLLIN, 0 };
	int n;
	if (poll(&p, 1, (int)timeout_ms) <= 0)
		return 0;
	n = (int)read(0, b, (size_t)max);
	if (n <= 0)
		finish();
	return n;
}

/* no phone here (phone_host.c has one) */
bool PHONE_Hello(void) { return false; }
int  PHONE_ProgReceive(uint8_t *b, int max, uint32_t ms) { (void)b; (void)max; (void)ms; return -1; }
void PHONE_ProgSend(const uint8_t *p, uint32_t n) { (void)p; (void)n; }
bool APP_Transmitting(void) { return false; }
bool WR_Open(void) { return false; }
void APP_SideChanged(uint8_t s) { (void)s; }

int main(int argc, char **argv)
{
	host_start(argc, argv);
	PROG_Init();
	for (;;) {
		int r = PROG_Poll();
		if (r)
			fprintf(stderr, "session ended: %s\n", r == 2 ? "written" : r == 3 ? "looked" : "read");
		usleep(500);
	}
}
