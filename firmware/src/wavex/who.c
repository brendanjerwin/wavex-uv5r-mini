/* WaveX Mini / wavexradio.com: WHO'S TALKING. At the end of a voice transmission on a ham band the radio can add its name
 * tag, one packet with the operator's name and call sign (txtradio.c TXR_TagBegin; Off as built, Settings > Text > Name
 * tag); a WaveX radio that hears one shows "ALEX N0CALL" in the island for some seconds and in Recent. The packet:
 * docs/AIR-020.md. The tag doesn't replace the spoken call sign. Our own code; the list and the packet are host-tested
 * (air.c, txt.c). */
#include "wavex/air.h"
#include "wavex/ext.h"
#include "wavex/txp.h"
#include "driver/system.h"

#define SHOW_MS 7000u

static WhoList  s_list;
static bool     s_show;
static uint32_t s_show_t;

/* names are listened for only with the tag on: listening keeps the chip's data modem set up on home, and plain receiving stays
 * as it was for everybody who doesn't use the tag */
bool WHO_Listen(void) { return gX.tag_on && !gX.tag_show_off; }

bool WHO_Tag(uint8_t *pkt, uint8_t id)
{
	char name[TXT_NAME + 1];

	if (!gX.tag_on || !TXP_CallOk(gTxr.call))
		return false;
	for (unsigned i = 0; i < TXT_NAME; i++)      /* (gX's field has no end mark when it is full) */
		name[i] = gX.tag_name[i];
	name[TXT_NAME] = 0;
	TXT_BuildTag(pkt, id, name, gTxr.call);
	return true;
}

void WHO_Heard(const char *name, const char *call, uint32_t f)
{
	if (!name[0] && !call[0])
		return;
	s_show_t = SYSTEM_Ms();
	WHO_Add(&s_list, name, call, f, s_show_t);
	s_show = true;
}

void WHO_Tick(void)
{
	if (s_show && (SYSTEM_Ms() - s_show_t > SHOW_MS || gX.tag_show_off))
		s_show = false;
}

static const char *text(const WhoOne *w)
{
	static char b[2 * TXT_NAME + 2];
	return WHO_Text(b, w);
}

const char *WHO_Line(void) { return s_show && s_list.n ? text(&s_list.it[0]) : 0; }

const char *WHO_Said(uint32_t f, uint32_t t0, uint32_t t1)
{
	const WhoOne *w = WHO_Find(&s_list, f, t0, t1);
	return w ? text(w) : 0;
}
