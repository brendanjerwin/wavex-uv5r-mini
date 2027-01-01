/* WaveX Mini / wavexradio.com: the WaveX extension of the programming protocol ('X' commands, docs/CPS-LINK.md), called
 * by prog.c inside a session, whether its bytes come over the cable or over Bluetooth. Our own code. */
#ifndef WAVEX_PROGLINK_H
#define WAVEX_PROGLINK_H

#include <stdbool.h>
#include <stdint.h>

#define PL_HEAD    9u                    /* 'X' op area off(4) len(2) */
#define PL_MAX     512u                  /* data bytes in one command (0.2.7; 256 before): head and all within the UART's one
                                          * DMA buffer, 0x220 (driver/uart.c), so none is lost while it is re-armed */
#define PL_IN      (PL_HEAD + PL_MAX + 2u)

typedef void (*PlSend)(const uint8_t *p, uint32_t n);

void     PL_Reset(uint8_t *sector, PlSend send);   /* a session starts; sector: 4 KB, prog.c's own (PL_Uses) */
uint32_t PL_Need(const uint8_t *in, uint32_t n);   /* how long the command begun in in[0..n) is; 0: it can't be one */
bool     PL_Uses(const uint8_t *in);               /* it may use the sector buffer: prog.c empties its own first */
void     PL_Abort(void);                           /* a stock write came between: a write begun here is given up */
void     PL_Command(const uint8_t *in);
bool     PL_Only(void);                            /* (0.2.7) a new WaveX is on its way: only 'X' counts, and 'E' when it is all there */
bool     PL_Wrote(void);                           /* something was changed in this session */
bool     PL_Peeks(const uint8_t *in);              /* it only looks (info, the screen, the status): the screen stays */
uint16_t PL_Crc(uint16_t c, const uint8_t *p, uint32_t n);   /* CRC-16/XMODEM */

/* what others keep and only they can check or write (sig.c, txtradio.c; the host tests have stand-ins) */
void     SIG_GetRec(uint8_t r[256]);
bool     SIG_PutRec(const uint8_t r[256]);         /* false: not one (nothing changed) */

#endif
