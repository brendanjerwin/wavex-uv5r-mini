/* WaveX Mini / wavexradio.com: 0.2.0's shared part (ext.h): the settings' store and the screens' dispatch. Our own code. */
#include "wavex/look.h"
#include "driver/extflash.h"
#include "driver/system.h"

WxX gX;
static bool     s_loaded, s_foreign, s_dirty;
static uint32_t s_dirty_ms;

uint32_t EXT_Crc32(const uint8_t *p, uint32_t n)
{
	uint32_t c = 0xFFFFFFFFu;
	while (n--) {
		c ^= *p++;
		for (int i = 0; i < 8; i++)
			c = c & 1u ? c >> 1 ^ 0xEDB88320u : c >> 1;
	}
	return ~c;
}

void EXT_Defaults(WxX *x)
{
	uint8_t *p = (uint8_t *)x;
	for (unsigned i = 0; i < sizeof *x; i++)
		p[i] = 0;
	x->magic[0] = 'W';
	x->magic[1] = 'X';
	x->ver = 1;
	for (int i = 0; i < 4; i++)
		x->simple_pin[i] = 0xFF;
	for (int i = 0; i < 16; i++)
		x->simple_ch[i] = 0xFFFF;
}

static void str_clean(char *s, unsigned n)
{
	bool end = false;
	for (unsigned i = 0; i < n; i++) {
		if (!s[i])
			end = true;
		if (end)
			s[i] = 0;
		else if (s[i] < 32 || s[i] > 126)
			s[i] = '?';
	}
}

/* whatever came in, inside its limits (a record from the CPS or an older version never gets a value the menus can't) */
static void limits(WxX *x)
{
	for (int i = 0; i < KEYF_N; i++)
		if (x->key_fn[i] >= KF_COUNT)
			x->key_fn[i] = KF_DEFAULT;
	x->simple_on = x->simple_on == 1;
	for (int i = 0; i < 4; i++)
		if (x->simple_pin[i] > 9)
			for (int j = 0; j < 4; j++)
				x->simple_pin[j] = 0xFF;
	for (int i = 0; i < 16; i++)
		if (x->simple_ch[i] >= 999)
			x->simple_ch[i] = 0xFFFF;
	x->tag_on = x->tag_on == 1;
	x->relay_on = x->relay_on == 1;
	x->pos_set = x->pos_set == 1 && x->pos_lat >= -9000000 && x->pos_lat <= 9000000 && x->pos_lon >= -18000000 && x->pos_lon <= 18000000;
	if (x->wx_alert > 2) x->wx_alert = 0;
	if (x->wx_ch > 6) x->wx_ch = 0;
	x->smart_scan = x->smart_scan == 1;
	x->light_dim = x->light_dim == 1;
	x->key_beep = x->key_beep == 1;
	if (x->light_long > 3) x->light_long = 0;
	if (x->talk > 2) x->talk = 0;
	if (x->talk_vol > 15) x->talk_vol = 0;
	x->bt_on = x->bt_on == 1;
	if (x->wx_same > 2) x->wx_same = 0;
	if (x->id_quiet > 9) x->id_quiet = 0;
	if (x->home_style > 3) x->home_style = 0;
	if (x->wallpaper > 2) x->wallpaper = 0;
	if (x->boot_ms10 > 50) x->boot_ms10 = 50;
	str_clean(x->tag_name, sizeof x->tag_name);
	str_clean(x->boot_text, sizeof x->boot_text);
	for (int i = 0; i < 3; i++)
		str_clean(x->sos[i], sizeof x->sos[i]);
}

static bool good(const WxX *x)
{
	return x->magic[0] == 'W' && x->magic[1] == 'X' && x->ver == 1 && x->crc == EXT_Crc32((const uint8_t *)x, EXT_REC - 4u);
}

static bool blank(const uint8_t *r)
{
	for (unsigned i = 0; i < EXT_REC; i++)
		if (r[i] != 0xFF)
			return false;
	return true;
}

/* the newest good record; a sector with anything else in it is someone else's: read as defaults, never written */
void EXT_Load(void)
{
	WxX r;

	s_loaded = true;
	s_foreign = s_dirty = false;
	EXT_Defaults(&gX);
	if (!APP_MemoryOk()) {
		s_foreign = true;
		return;
	}
	for (unsigned k = 0; k < 4096u / EXT_REC; k++) {
		EXTFLASH_Read(EXT_SECTOR + k * EXT_REC, (uint8_t *)&r, EXT_REC);
		if (blank((const uint8_t *)&r))
			continue;
		if (r.magic[0] != 'W' || r.magic[1] != 'X') {
			s_foreign = true;
			EXT_Defaults(&gX);
			return;
		}
		if (good(&r))
			gX = r;
	}
	limits(&gX);
}

static bool store(void)
{
	uint8_t r[EXT_REC];
	unsigned k;

	if (!s_loaded || s_foreign || !APP_MemoryOk() || BATT_Empty())
		return false;
	limits(&gX);
	gX.crc = EXT_Crc32((const uint8_t *)&gX, EXT_REC - 4u);
	for (k = 0; k < 4096u / EXT_REC; k++) {
		EXTFLASH_Read(EXT_SECTOR + k * EXT_REC, r, EXT_REC);
		if (blank(r))
			break;
	}
	if (k == 4096u / EXT_REC) {
		if (EXTFLASH_Erase4K(EXT_SECTOR))
			return false;
		k = 0;
	}
	return EXTFLASH_Program(EXT_SECTOR + k * EXT_REC, (const uint8_t *)&gX, EXT_REC) == 0;
}

void EXT_SaveSoon(void)
{
	s_dirty = true;
	s_dirty_ms = SYSTEM_Ms();
}

void EXT_SaveNow(void)
{
	if (s_dirty)
		(void)store();
	s_dirty = false;
}

bool EXT_Put(const uint8_t *rec)
{
	WxX x;
	for (unsigned i = 0; i < EXT_REC; i++)
		((uint8_t *)&x)[i] = rec[i];
	if (!good(&x))
		return false;
	gX = x;
	s_dirty = false;
	limits(&gX);
	LOOK_Apply();
	UI_GridSet();
	return store();
}

void EXT_Tick(void)
{
	BLIFE_Tick();
	WHO_Tick();
	RELAY_Tick();
	ALERT_Tick();
	TALK_Tick();
	PHONE_Tick();
	if (s_dirty && !APP_Transmitting() && !WR_Open() && SYSTEM_Ms() - s_dirty_ms > 2500u)
		EXT_SaveNow();
}

/* ------------------------------------------------------------------------------------------- the screens */
static const ExtApp *const X[] = { &X_MATCH, &X_DOCTOR, &X_SIMPLE, &X_PICS, &X_PHONE, &X_ALERTS, &X_WHERE, &X_SOS };

static const ExtApp *app(Screen_t s)
{
	for (unsigned i = 0; i < sizeof X / sizeof X[0]; i++)
		if (X[i]->scr == s)
			return X[i];
	return 0;
}

bool EXT_Open(Screen_t s)
{
	const ExtApp *a = app(s);
	if (!a)
		return false;
	if (a->holds) {
		SCAN_Stop();
		WR_Monitor(false);
		gListen = gActive;
	}
	if (a->open)
		a->open();
	return true;
}

bool EXT_Close(Screen_t s)
{
	const ExtApp *a = app(s);
	if (!a)
		return false;
	if (a->close)
		a->close();
	if (a->holds) {
		WR_Mute(false);
		gListen = gActive;
		DW_Reset();
		APP_Retune();
	}
	return true;
}

bool EXT_Draw(Screen_t s)
{
	const ExtApp *a = app(s);
	if (a && a->draw)
		a->draw();
	return a != 0;
}

bool EXT_TickScr(Screen_t s)
{
	const ExtApp *a = app(s);
	if (a && a->tick)
		a->tick();
	return a != 0;
}

bool EXT_Key(Screen_t s, uint8_t k, bool lng, bool rpt)
{
	const ExtApp *a = app(s);
	if (a && a->key)
		a->key(k, lng, rpt);
	return a != 0;
}

uint16_t EXT_Every(Screen_t s)
{
	const ExtApp *a = app(s);
	return a ? a->every : 0;
}

bool EXT_HoldsRadio(Screen_t s)
{
	const ExtApp *a = app(s);
	return a && a->holds;
}
