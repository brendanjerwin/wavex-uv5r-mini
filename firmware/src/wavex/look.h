/* WaveX Mini / wavexradio.com: the radio's look (0.2.0): the theme's colours, home's style, the app grid's order, the
 * power-on picture and the soft colours of it behind home. All from gX (ext.h), set in the CPS's Studio; Settings >
 * Display & sound > Theme steps through the built-in themes. Our own code. */
#ifndef WAVEX_LOOK_H
#define WAVEX_LOOK_H

#include "wavex/ext.h"

#define PIC_AT   0x0C0000u              /* the power-on picture: 128 x 128 RGB565, high byte first (Open UV-5R Mini's place for one) */

/* the apps' numbers: kept by the CPS in gX.apps_off / apps_order, so never renumbered, only added to */
enum { AP_TEXT = 0, AP_SCAN, AP_SCOPE, AP_FINDER, AP_RECENT, AP_ZONES, AP_APRS, AP_SAT, AP_LISTS, AP_WEATHER, AP_FOX, AP_DFIND,
       AP_GAMES, AP_TOOLS, AP_RFI, AP_ABOUT, AP_MATCH, AP_DOCTOR, AP_PICS, AP_PHONE, AP_ALERTS, AP_WHERE, AP_SIMPLE, AP_SOS, AP_COUNT };

typedef struct { const char *name; uint16_t accent, bg, card, text, dim; } LookTheme;
#define LOOK_THEMES 12u
extern const LookTheme LOOK_TH[LOOK_THEMES];

void     LOOK_Apply(void);              /* gX changed (EXT_Load, EXT_Put, a menu): the colours, the grid, home's background */
int      LOOK_Theme(void);              /* which built-in theme is on; -1: one of the user's own */
void     LOOK_SetTheme(unsigned i);
void     LOOK_StepTheme(int dir);        /* the next one, round: the built-in ones, then the user's own if there is one */
bool     LOOK_Boot(void);               /* the user's power-on picture drawn into the frame; false: none */
bool     LOOK_Backdrop(int y0, int y1); /* home's background from the picture; false: none, fill it */
uint8_t  LOOK_Home(void);               /* gX.home_style */
bool     LOOK_Hides(unsigned bit);      /* gX.home_items */
/* the grid: ids[] in order as shown; returns how many (always AP_TOOLS or more: nobody can hide the way to everything) */
unsigned LOOK_Grid(uint8_t *ids, const uint8_t *built, unsigned n);

#endif
