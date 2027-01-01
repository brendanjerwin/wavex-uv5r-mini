/* WaveX Mini / wavexradio.com: the signalling apps' settings record (sig.h SIG_Pack / SIG_Unpack). Our own code; no
 * hardware here (host-tested). */
#include "wavex/sig.h"

#define ST_LAYOUT 2u                     /* 2: APRS added (a layout 1 record is still read) */

static uint16_t crc16(const uint8_t *p, unsigned n)   /* CRC-16/XMODEM */
{
	uint16_t c = 0;

	while (n--) {
		c ^= (uint16_t)(*p++ << 8);
		for (int i = 0; i < 8; i++)
			c = (uint16_t)(c & 0x8000u ? (unsigned)c << 1 ^ 0x1021u : (unsigned)c << 1);
	}
	return c;
}

void SIG_Defaults(SigSet *s)
{
	for (unsigned i = 0; i < sizeof *s; i++)
		((uint8_t *)s)[i] = 0;
	s->aprs_ssid = 7;
}

static void put32(uint8_t *p, int32_t v)
{
	for (int i = 0; i < 4; i++)
		p[i] = (uint8_t)((uint32_t)v >> (8 * i));
}

static int32_t get32(const uint8_t *p)
{
	return (int32_t)((uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24);
}

/* 0-1 "WS", 2 layout, 3 MDC-1200 decoding's flags (bit 0: the data inverted), 4-52 APRS, the rest 0xFF (room),
 * 254-255 the CRC */
void SIG_Pack(uint8_t r[SIG_REC], const SigSet *s)
{
	uint16_t c;

	for (unsigned i = 0; i < SIG_REC; i++)
		r[i] = 0xFF;
	r[0] = 'W';
	r[1] = 'S';
	r[2] = ST_LAYOUT;
	r[3] = (uint8_t)(s->mdc_inv ? 1u : 0u);
	/* 4-63 APRS: 4 SSID, 5 symbol, 6 position set, 7-10 latitude, 11-14 longitude, 15 beacon, 16 band, 17 path,
	 * 18 auto ack, 19 polarity, 20-52 the comment (zero-ended) */
	r[4] = (uint8_t)(s->aprs_ssid & 15u);
	r[5] = s->aprs_sym;
	r[6] = s->aprs_pos ? 1u : 0u;
	put32(r + 7, s->aprs_lat);
	put32(r + 11, s->aprs_lon);
	r[15] = s->aprs_every == 3u ? 1u : s->aprs_every == 5u ? 2u : s->aprs_every == 6u ? 3u : 0u;	/* (0.1.3's 10/20/30) */
	r[16] = s->aprs_band;
	r[17] = s->aprs_path;
	r[18] = s->aprs_ack ? 1u : 0u;
	r[19] = s->aprs_inv ? 1u : 0u;
	for (unsigned i = 0; i < sizeof s->aprs_cmt; i++)
		r[20 + i] = (uint8_t)s->aprs_cmt[i];
	r[20 + sizeof s->aprs_cmt - 1u] = 0;
	r[53] = s->aprs_modem ? (uint8_t)((s->aprs_modem & 3u) + 1u) : 0u;      /* (0.1.7: 2 the other modem; 0.1.4-0.1.6's 1 and FF are the default now) */
	put32(r + 54, (int32_t)s->aprs_cfreq);   /* 0.1.5: 54-57 the custom frequency, 58 the beacon interval (0-7) */
	r[58] = (uint8_t)(s->aprs_every & 7u);
	c = crc16(r, SIG_REC - 2u);
	r[SIG_REC - 2u] = (uint8_t)c;
	r[SIG_REC - 1u] = (uint8_t)(c >> 8);
}

bool SIG_Unpack(const uint8_t r[SIG_REC], SigSet *s)
{
	if (r[0] != 'W' || r[1] != 'S' || (r[2] != ST_LAYOUT && r[2] != 1u)
	    || crc16(r, SIG_REC - 2u) != (uint16_t)(r[SIG_REC - 2u] | r[SIG_REC - 1u] << 8))
		return false;
	SIG_Defaults(s);
	s->mdc_inv = r[3] & 1u;
	if (r[2] == 1u)
		return true;                     /* written before APRS: its defaults */
	s->aprs_ssid = r[4] & 15u;
	s->aprs_sym = r[5] < 8u ? r[5] : 0u;
	s->aprs_pos = r[6] & 1u;
	s->aprs_lat = get32(r + 7);
	s->aprs_lon = get32(r + 11);
	s->aprs_every = r[58] <= 7u ? r[58] : r[15] == 1u ? 3u : r[15] == 2u ? 5u : r[15] == 3u ? 6u : 0u;
	s->aprs_cfreq = (uint32_t)get32(r + 54);
	if (s->aprs_cfreq < 14400000u || s->aprs_cfreq > 14800000u)
		s->aprs_cfreq = 0;
	s->aprs_band = r[16] <= 9u && (r[16] != 9u || s->aprs_cfreq) ? r[16] : 0u;
	s->aprs_path = r[17] <= 2u ? r[17] : 0u;
	s->aprs_ack = r[18] & 1u;
	s->aprs_inv = r[19] & 1u;
	for (unsigned i = 0; i < sizeof s->aprs_cmt; i++)
		s->aprs_cmt[i] = (char)r[20 + i];
	s->aprs_cmt[sizeof s->aprs_cmt - 1u] = 0;
	s->aprs_modem = r[53] >= 2u && r[53] <= 4u ? (uint8_t)(r[53] - 1u) : 0u;
	if (s->aprs_lat < -9000000 || s->aprs_lat > 9000000 || s->aprs_lon < -18000000 || s->aprs_lon > 18000000)
		s->aprs_pos = 0;
	return true;
}
