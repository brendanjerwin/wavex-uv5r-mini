/* WaveX Mini CPS, wavexradio.com: tests only. The firmware's own code for the 0.2.0 records (ext.c, zone.c, sigset.c,
 * txp.c, proglink.c's checks through prog_host), built on the PC, answering one line at a time:
 *   O                 every field of WxX: name offset size
 *   G <512 hex>       EXT_Put: the record as the radio keeps it, or "no"
 *   A <512 hex>       SIG_Unpack then SIG_Pack, or "no"
 *   C <text>          TXP_CallOk
 *   Z <8192 hex>      ZN_ImageOk and the zone count, or "no"
 *   B <op> <z> <name hex or -> <256 hex bits or -> <8192 hex old>   ZN_Build: the new sector
 *   L <512 hex> <n>   LOOK_Grid of a gX over 0..n-1: the ids */
#include <stddef.h>
#include "link_stubs.inc"
#include "wavex/txp.h"
bool APP_Transmitting(void) { return false; }
bool WR_Open(void) { return false; }
void APP_SideChanged(uint8_t s) { (void)s; }
static void unhex(const char *s, uint8_t *o, int n) { for (int i = 0; i < n; i++) { unsigned v = 0; sscanf(s + 2 * i, "%2x", &v); o[i] = (uint8_t)v; } }
static void hex(const uint8_t *p, int n) { for (int i = 0; i < n; i++) printf("%02x", p[i]); putchar('\n'); }
#define F(f) printf("%s %u %u;", #f, (unsigned)offsetof(WxX, f), (unsigned)sizeof gX.f)
int main(void)
{
	static char line[20000];
	static uint8_t a[4096], b[4096], w[ZN_STREAM_LEN * 2];
	memset(ext, 0xFF, sizeof ext); x_seen = true;
	while (fgets(line, sizeof line, stdin)) {
		if (line[0] == 'O') {
			F(key_fn); F(simple_on); F(simple_flags); F(simple_pin); F(simple_ch); F(tag_on); F(tag_show_off); F(tag_name); F(relay_on);
			F(pos_lat); F(pos_lon); F(pos_set); F(wx_alert); F(wx_ch); F(smart_scan); F(talk); F(talk_vol); F(talk_what); F(bt_on); F(bt_flags); F(id_quiet); F(wx_same); F(light_dim); F(light_long); F(key_beep);
			F(th_accent); F(th_bg); F(th_card); F(th_text); F(th_dim); F(home_style); F(home_items); F(wallpaper); F(boot_ms10); F(boot_text);
			F(apps_off); F(apps_order); F(sos); F(crc); printf("KF_COUNT %u 0;KEYF_N %u 0\n", (unsigned)KF_COUNT, (unsigned)KEYF_N);
		} else if (line[0] == 'G') {
			unhex(line + 2, a, 256); memset(ext + EXT_SECTOR, 0xFF, 4096); EXT_Load();
			if (!EXT_Put(a)) puts("no"); else hex((const uint8_t *)&gX, 256);
		} else if (line[0] == 'A') {
			SigSet s; unhex(line + 2, a, 256);
			if (!SIG_Unpack(a, &s)) puts("no"); else { SIG_Pack(b, &s); hex(b, 256); }
		} else if (line[0] == 'C') {
			line[strcspn(line, "\n")] = 0; puts(TXP_CallOk(line + 2) ? "yes" : "no");
		} else if (line[0] == 'Z') {
			uint8_t n = 0; unhex(line + 2, a, 4096);
			if (ZN_ImageOk(a, &n)) printf("%u\n", n); else puts("no");
		} else if (line[0] == 'B') {
			int op, z, r; static char nm[64], bits[300], name[16]; static uint8_t bm[128]; char *old; ZnEdit e;
			if (sscanf(line + 2, "%d %d %63s %299s", &op, &z, nm, bits) != 4) { puts("bad"); continue; }
			old = strrchr(line, ' ') + 1; unhex(old, a, 4096); memset(name, 0, sizeof name); memset(&e, 0, sizeof e);
			if (nm[0] != '-') unhex(nm, (uint8_t *)name, (int)strlen(nm) / 2);
			if (bits[0] != '-') unhex(bits, bm, 128);
			e.op = (uint8_t)op; e.z = (uint8_t)z; e.name = nm[0] != '-' ? name : 0; e.bits = bits[0] != '-' ? bm : 0;
			r = ZN_Build(&e, a, ZN_ImageOk(a, 0), b, w);
			if (r) printf("err %d\n", r); else hex(b, 4096);
		}
		fflush(stdout);
	}
	return 0;
}
