/* WaveX Mini / wavexradio.com: typing on the keypad (multi-tap, as every keypad radio does). Our own code; no
 * hardware here (host-tested). Upper case, up to 50 characters (two TEXT packets).
 *   1 . , ? ! - / @ ' : 1   2 A B C 2   3 D E F 3   4 G H I 4   5 J K L 5   6 M N O 6   7 P Q R S 7   8 T U V 8
 *   9 W X Y Z 9   0 space 0. The same key again within a second moves to its next character; a pause or another key
 *   ends the letter. 123 mode types the digits themselves. */
#ifndef WAVEX_MTAP_H
#define WAVEX_MTAP_H

#include <stdbool.h>
#include <stdint.h>

#define MTAP_MAX     50u
#define MTAP_WAIT_MS 1000u
enum { MTAP_ABC = 0, MTAP_123 };

typedef struct {
	char     s[MTAP_MAX + 1];
	uint8_t  n;            /* characters, the one being chosen included */
	int8_t   key;          /* the key of the character being chosen; -1: none */
	uint8_t  idx;          /* which of that key's characters */
	uint32_t t;            /* when the key was last pressed */
	uint8_t  mode;         /* MTAP_ABC / MTAP_123 */
} Mtap;

void    MTAP_Init(Mtap *m);
void    MTAP_Key(Mtap *m, uint8_t digit, uint32_t now);   /* 0-9 */
void    MTAP_Tick(Mtap *m, uint32_t now);                 /* the pause ends the letter */
void    MTAP_Commit(Mtap *m);
void    MTAP_Del(Mtap *m);                                /* the last character */
void    MTAP_Clear(Mtap *m);
void    MTAP_Set(Mtap *m, const char *s);                 /* a quick reply into the line */
void    MTAP_Mode(Mtap *m, uint8_t mode);
bool    MTAP_Choosing(const Mtap *m);                     /* the last character is still being chosen */
const char *MTAP_Chars(uint8_t digit);                    /* that key's characters, in order */

#endif
