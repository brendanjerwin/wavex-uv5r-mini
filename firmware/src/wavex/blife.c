/* WaveX Mini / wavexradio.com: BATTERY's time left and health: the radio's side (the arithmetic: blifel.c). Our own code.
 *
 * Health is how far the voltage drops while the radio sends at High: a tired pack drops further. Only a PTT transmission
 * counts, only its steady part (from 1 s on), and the readings go nowhere else: battery.c's percentage, its warning and
 * the switch-off never see them. The limits (blifel.c BL_Health) are a guess until good and old packs were measured. */
#include "wavex/ext.h"
#include "wavex/blifel.h"
#include "driver/system.h"

static Blife    s_b;
static bool     s_init, s_txd;
static uint32_t s_ms, s_tx_ms, s_rd_ms, s_keep_ms;
static uint16_t s_before, s_sum;
static uint8_t  s_n;

static void health_tick(uint32_t now)
{
	bool tx = APP_Transmitting() && !APP_DataTx() && gSide[APP_TxSide()].t.power == 0;

	if (tx && !s_txd) {
		s_txd = true;
		s_tx_ms = s_rd_ms = now;
		s_sum = 0;
		s_n = 0;
		s_before = BATT_CentiVolts();
	} else if (tx) {
		if (now - s_tx_ms >= 1000u && now - s_rd_ms >= 300u && s_n < 8u) {
			uint16_t v = BATT_ReadNow();
			s_rd_ms = now;
			if (v >= 400u) {
				s_sum = (uint16_t)(s_sum + v);
				s_n++;
			}
		}
	} else if (s_txd) {
		s_txd = false;
		/* a nearly empty pack drops a lot even when it is new: only from 30 % up */
		if (s_n >= 3u && s_before >= 500u && BATT_Percent() != 0xFF && BATT_Percent() >= 30u && !s_b.charging) {
			uint16_t during = (uint16_t)(s_sum / s_n);
			uint16_t d = s_before > during ? (uint16_t)(s_before - during) : 1u;
			if (d > 250u)
				d = 250u;
			gX.batt_sag = (uint8_t)(gX.batt_n ? (gX.batt_sag * 3u + d + 2u) / 4u : d);
			if (!gX.batt_sag)
				gX.batt_sag = 1;
			if (gX.batt_n < 255u)
				gX.batt_n++;
			if (gX.batt_n <= 3u)             /* kept now; later with the rest, not a flash write for each PTT */
				EXT_SaveSoon();
		}
	}
}

void BLIFE_Tick(void)
{
	uint32_t now = SYSTEM_Ms();
	uint8_t doing = 0;

	if (!s_init) {
		s_init = true;
		s_ms = s_keep_ms = now;
		BL_Init(&s_b, gX.batt_scale, gX.batt_avg);
	}
	health_tick(now);
	if (now - s_ms < 1000u)
		return;
	s_ms += 1000u;
	if (now - s_ms > 5000u)                  /* the main loop stood still (a cable session): don't catch up */
		s_ms = now;
	if (APP_Transmitting())
		doing = gSide[APP_TxSide()].t.power ? BLU_TXLO : BLU_TXHI;
	else if (WR_Open() || WR_MonitorOn())
		doing = BLU_OPEN;
	if (APP_LightOn())
		doing |= BLU_LIGHT;
	if (PHONE_On() || FM_On())
		doing |= BLU_EXTRA;
	BL_Second(&s_b, BATT_CentiVolts(), BATT_Percent(), doing);
	/* kept when something was learned, and the average twice a day of use at most */
	if (s_b.learned || (now - s_keep_ms > 6u * 3600000u && gX.batt_avg != BL_Avg4(&s_b))) {
		s_b.learned = false;
		s_keep_ms = now;
		gX.batt_scale = s_b.scale;
		gX.batt_avg = BL_Avg4(&s_b);
		EXT_SaveSoon();
	}
}

uint16_t BLIFE_MinutesLeft(void) { return s_init ? BL_Minutes(&s_b) : BL_UNKNOWN; }
void BLIFE_Line(char *b) { BL_Text(b, BLIFE_MinutesLeft(), s_b.charging); }
uint8_t BLIFE_Health(void) { return BL_Health(gX.batt_n ? gX.batt_sag : 0); }
