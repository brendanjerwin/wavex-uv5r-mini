/* WaveX Mini / wavexradio.com: stands in for Open UV-5R Mini's app/apps.h (their app list and app interface, which
 * WaveX Mini does not have: its apps are its own, src/wavex/apps.c). Their FM receiver glue (platform/jl_sdk/fmrx.c)
 * takes two switches from it, both off here: their debug output and the FM bring-up's start by itself. */
#ifndef APP_APPS_H
#define APP_APPS_H
#define DEBUG_ON 0
#define FM_DEV_AUTOSTART 0
#endif
