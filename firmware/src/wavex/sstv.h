/* WaveX Mini / wavexradio.com: SSTV, Robot 36 colour: which tone goes out when. Pure (host-tested by making the sound on
 * the PC and reading it with a decoder of its own, tests/host/sstv_host.c). Our own code, from the mode's public
 * timing (the Dayton paper, "Proposal for SSTV Mode Specifications").
 *
 * Time is counted in the radio's timer ticks, 375000 a second (2.67 us; driver/system.c), from the start of the VIS
 * header and, in the picture, from the start of a line. A line is 150 ms = 56250 ticks exactly, so line n starts at
 * SSTV_VIS + n * SSTV_LINE and nothing ever adds up. Whoever sends asks "what tone now?" again and again (SSTV_LineTone)
 * and writes it to the radio chip when it changes: a slow moment leaves a pixel out, and the next one is on time.
 *
 * A line: 9 ms 1200 Hz, 3 ms 1500 Hz, 88 ms brightness (320 pixels), 4.5 ms 1500 Hz (even lines: R-Y follows) or
 * 2300 Hz (odd: B-Y), 1.5 ms 1900 Hz, 44 ms colour (160 pixels). Values 0-255 are 1500-2300 Hz. */
#ifndef WAVEX_SSTV_H
#define WAVEX_SSTV_H

#include <stdint.h>

#define SSTV_TPS    375000u                  /* ticks a second */
#define SSTV_MS(x10) ((uint32_t)(x10) * 375u / 10u)   /* tenths of a millisecond in ticks */
#define SSTV_VIS    SSTV_MS(9100)            /* the header: 300 + 10 + 300 + 10 x 30 ms */
#define SSTV_LINE   SSTV_MS(1500)
#define SSTV_LINES  240u
#define SSTV_TOTAL  (SSTV_VIS + SSTV_LINES * SSTV_LINE)          /* 36.91 s */
#define SSTV_SYNC_END SSTV_MS(90)            /* the sync and the porch: time to get the next line (12 ms) */
#define SSTV_Y_AT   SSTV_MS(120)
#define SSTV_C_AT   SSTV_MS(1060)

/* tones as the radio chip's words: Hz x 10.32444 (bk4819.c BK4819_ToneWord) */
#define SSTV_WORD(hz) ((uint16_t)(((uint32_t)(hz) * 1032444u + 50000u) / 100000u))
static inline uint16_t SSTV_Pixel(uint32_t v) { return (uint16_t)(SSTV_WORD(1500) + ((v * 8292u + 128u) >> 8)); }

uint16_t SSTV_VisTone(uint32_t t);           /* t ticks into the header */
/* t ticks into line n: y 320 bytes, c 160 bytes (pics.h: R-Y in even lines, B-Y in odd ones) */
uint16_t SSTV_LineTone(unsigned n, uint32_t t, const uint8_t *y, const uint8_t *c);

/* the values a colour is sent as (pics.h has the sums) */
static inline uint8_t SSTV_Y(int r, int g, int b)  { return (uint8_t)(16 + ((r * 16829 + g * 33039 + b * 6416 + 32768) >> 16)); }
static inline uint8_t SSTV_RY(int r, int g, int b) { return (uint8_t)(128 + ((r * 28784 - g * 24103 - b * 4681 + 32768) >> 16)); }
static inline uint8_t SSTV_BY(int r, int g, int b) { return (uint8_t)(128 + ((-r * 9714 - g * 19070 + b * 28784 + 32768) >> 16)); }
/* and back, RGB565 for the screen */
uint16_t SSTV_Rgb(int y, int ry, int by);

#endif
