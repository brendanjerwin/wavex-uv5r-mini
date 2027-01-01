/* WaveX Mini / wavexradio.com: LISTS' tables (lists.c), for the screens and the PC tests. Our own code. */
#ifndef WAVEX_LISTS_H
#define WAVEX_LISTS_H

#include <stdbool.h>
#include <stdint.h>

enum { LP_N = 1, LP_RX = 2, LP_AM = 4 };     /* narrow; receive only (the VFO only receives there); AM */

uint8_t     LISTS_Count(void);
const char *LISTS_Name(uint8_t l);
uint8_t     LISTS_Size(uint8_t l);
bool        LISTS_Entry(uint8_t l, uint8_t i, char *b, uint32_t *f, uint8_t *flags);   /* b: 24 bytes */
uint16_t    LISTS_Number(const char *label);  /* the first number in a label: what typing a channel number finds */
char       *LISTS_Freq(char *b, uint32_t f);  /* "156.800", "462.5625", "446.00625" */

#endif
