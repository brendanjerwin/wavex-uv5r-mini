/* WaveX Mini / wavexradio.com: a time of day for the radio, from the FM radio's RDS clock time (group 4A), and the
 * station's RadioText (2A / 2B) in the FM app. Our own code (wxtime.c), on what Open UV-5R Mini's RDS decoder
 * (radio/rds.c) decodes: it gives the groups' contents, not the raw groups.
 *
 * The radio keeps no time: this is a software clock, set when a station's clock time is heard (FM playing), counted
 * on the radio's crystal millisecond clock (SYSTEM_Ms), corrected each time a new clock time arrives (once a minute
 * while a station sends it), and lost at power-off. Local time is the UTC the station sends plus the local offset it
 * sends with it (as right as the station's own clock). */
#ifndef WAVEX_WXTIME_H
#define WAVEX_WXTIME_H

#include <stdbool.h>
#include <stdint.h>

bool     WXT_TimeValid(void);                   /* a clock time was heard since power-on */
uint32_t WXT_Seconds(void);                     /* the local time of day, 0-86399 s (0 when not valid) */
void     WXT_Date(uint16_t *y, uint8_t *m, uint8_t *d);   /* the local date (0s when not valid) */
uint32_t WXT_Age(void);                         /* seconds since the last clock time heard */
int8_t   WXT_Offset(void);                      /* the local offset the station sent, half hours */
char    *WXT_Format(char *b);                   /* "3:07 PM", "12:00 AM"; b >= 9 bytes ("" when not valid) */

/* set from a clock time: UTC date and time to the minute (the group comes at the minute's start), the local
 * offset in half hours, and SYSTEM_Ms when it arrived. false: not a valid one (ignored) */
bool     WXT_Set(uint16_t y, uint8_t mo, uint8_t d, uint8_t h, uint8_t mi, int8_t off, uint32_t ms);
void     WXT_Rds(void);                         /* fm.c FM_Poll: a new clock time decoded is taken */

/* the RadioText now (spaces trimmed and runs of them made one), "" when none: returns its length */
int      WXT_Text(char *out, int max);

#endif
