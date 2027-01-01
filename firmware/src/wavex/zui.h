/* WaveX Mini / wavexradio.com: the ZONES app, the channel menu and the channel editor (zui.c), one screen of their own
 * (SCR_ZONES) with its pages. Our own code.
 *
 * ZONES (the app grid): All channels, then each zone with how many channels it holds, then + New zone. MENU puts the
 * shown side in that zone (home: Up / Down and the scan stay in it); # opens the zone (use it, scan it, its channels,
 * rename, delete); * scans it. A zone's channels: + Add channels (a list of all of them to tick), MENU listens, # edits,
 * * takes one out.
 * The channel menu (# on a channel in Channels, or * held on home): Edit channel (on the VFO: Save as channel), Copy as
 * new, Find by name, Zones, Delete channel, Show zone (home shows the side's zone).
 * The editor: Name, Receive, Transmit, Offset, RX tone, TX tone, Power, Width, Scan, Busy lock, Zones. MENU edits a
 * row (Up / Down change it, digits type it, * turns an offset or a DCS code over, # or MENU done, EXIT deletes a digit);
 * EXIT leaves, asking first if anything changed (MENU save, EXIT discard). Saving is one journaled write of the record
 * (wxj.h XJ_PutRecord) and, if its zones changed, one of the zone table. */
#ifndef WAVEX_ZUI_H
#define WAVEX_ZUI_H

#include <stdbool.h>
#include <stdint.h>

void     ZUI_Menu(int ch);            /* the channel menu for channel ch (0-998), or -1: the shown side's (or its VFO) */
void     ZUI_Open(void);              /* APPS_Open(SCR_ZONES) */
void     ZUI_Close(void);
void     ZUI_Draw(void);
void     ZUI_Key(uint8_t key, bool lng, bool rpt);
void     ZUI_Tick(void);
uint16_t ZUI_Every(void);
bool     ZUI_Busy(void);              /* editing: the side key below B (the FM radio) waits (app.c) */
uint32_t ZUI_Where(void);             /* for the emulator's tests: the page, the row, the zone (ui.c gUiWhere[1]) */

#endif
