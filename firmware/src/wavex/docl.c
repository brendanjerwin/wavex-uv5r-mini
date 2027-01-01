/* WaveX Mini / wavexradio.com: DOCTOR's rules (docl.h). Our own code. */
#include "wavex/docl.h"
#include "wavex/rptfind.h"

const DocText DOC_TEXT[DC_COUNT] = {
	[DC_NOMEM]      = { "Memory chip silent", "No channels, settings or sending. Switch off and on; if it stays, it is a fault inside.", 0, 2 },
	[DC_NOCAL]      = { "No calibration", "Its factory values are gone: it won't send. Restore your backup with the WaveX page.", 0, 2 },
	[DC_BATT_EMPTY] = { "Battery empty", "It won't send any more and goes off soon. Charge it now.", 0, 2 },
	[DC_NORANGE]    = { "Choose TX range", "Nothing is sent until you say where this radio may send.", "Choose it", 2 },
	[DC_LISTEN]     = { "Listen only", "TX range is on Listen only: PTT does nothing anywhere.", "Change it", 2 },
	[DC_NOTX]       = { "No sending here", 0, "TX bands", 2 },
	[DC_RXONLY]     = { "This one only listens", "The channel or preset has no transmit frequency. Pick another one to talk.", 0, 2 },
	[DC_VOL0]       = { "Volume is 0", "The menu's volume is at 0: you hear nothing, wherever the knob is.", "Set it to 10", 2 },
	[DC_SQ_HIGH]    = { "Squelch is high", "Weak stations stay silent. 3 suits most places.", "Set it to 3", 1 },
	[DC_LOCK]       = { "Keys are locked", "Hold * to unlock them.", "Unlock", 1 },
	[DC_SCAN]       = { "It is scanning", "It keeps moving to other channels, so you miss calls on this one.", "Stop it", 1 },
	[DC_REVERSE]    = { "Reverse is on", "Send and receive are swapped: you won't hear the repeater.", "Turn it off", 1 },
	[DC_TALKAROUND] = { "Talkaround is on", "You send straight to others, not to the repeater.", "Turn it off", 1 },
	[DC_RXTONE]     = { "Receive tone set", "You only hear stations that send this tone. All others are silent.", 0, 1 },
	[DC_BCL]        = { "Busy lock is on", "PTT does nothing while anyone is heard, even noise.", "Turn it off", 1 },
	[DC_BCL_CH]     = { "Channel busy lock", "On this channel PTT does nothing while anyone is heard.", "Channel menu", 1 },
	[DC_PTTB]       = { "PTT B is a key now", "It does what Settings > Keys says and never sends. Talk with PTT A.", "Open Keys", 1 },
	[DC_NOOFFSET]   = { "No offset", "This is a repeater's output. Without its offset the repeater never hears you.", 0, 1 },
	[DC_RPT_NOTONE] = { "No repeater tone", "Most repeaters open only with their tone. Ask for it, or use Rpt check in Tools.", "Set a tone", 1 },
	[DC_BATT_LOW]   = { "Battery low", "Charge it soon: sending needs the most.", 0, 1 },
	[DC_LOWPOWER]   = { "Low power", "Fine nearby. For far stations use High.", 0, 0 },
	[DC_SQ0]        = { "Squelch is 0", "The speaker is always open: noise all the time.", "Set it to 3", 1 },
	[DC_MONITOR]    = { "Monitor is on", "The speaker is held open: noise all the time.", "Turn it off", 1 },
	[DC_DUAL]       = { "Dual watch is on", "The radio also looks at the other side, so it can miss the first word.", "Turn it off", 0 },
	[DC_NOCALL]     = { "No call sign", "Text can't send on the ham bands without yours.", "Type it", 0 },
	[DC_RECEIPTS]   = { "Receipts are off", "People who text you never see Delivered. On, the radio answers texts by itself.", "Text settings", 0 },
	[DC_DRAIN]      = { "Light always on", "With dual watch on too, this empties the battery hours sooner.", "Off after 10 s", 0 },
	[DC_BT]         = { "Bluetooth is on", "It uses some battery, and the FM radio is off meanwhile.", "Phone link", 0 },
};

uint8_t DOC_Run(const DocIn *d, uint8_t *out)
{
	uint8_t n = 0;
	bool split = d->tx && d->tx != d->rx;
	bool sends = d->mem && d->calib && d->range_set && !d->listen && d->tx_ok && !d->rx_only;

	for (uint8_t i = 0; i < DC_COUNT; i++) {
		bool on = false;
		switch (i) {
		case DC_NOMEM:       on = !d->mem; break;
		case DC_NOCAL:       on = d->mem && !d->calib; break;
		case DC_BATT_EMPTY:  on = d->batt_empty; break;
		case DC_NORANGE:     on = d->mem && !d->range_set; break;
		case DC_LISTEN:      on = d->range_set && d->listen; break;
		case DC_RXONLY:      on = d->rx_only && !d->listen; break;
		case DC_NOTX:        on = d->mem && d->calib && d->range_set && !d->listen && !d->rx_only && !d->tx_ok; break;
		case DC_VOL0:        on = d->volume == 0; break;
		case DC_SQ_HIGH:     on = d->squelch >= 6u; break;
		case DC_LOCK:        on = d->lock; break;
		case DC_SCAN:        on = d->scan; break;
		case DC_REVERSE:     on = d->reverse; break;
		case DC_TALKAROUND:  on = d->talkaround; break;
		case DC_RXTONE:      on = d->rx_tone != 0; break;
		case DC_BCL:         on = d->bcl; break;
		case DC_BCL_CH:      on = d->bcl_ch && !d->bcl; break;
		case DC_PTTB:        on = d->pttb_fn; break;
		case DC_NOOFFSET:    on = sends && !split && RF_PlanOffset(d->rx) != 0
		                          && !(d->rx >= 46255000u && d->rx <= 46272500u); break;   /* GMRS 15-22 are simplex channels too */
		case DC_RPT_NOTONE:  on = sends && split && !d->tx_tone; break;
		case DC_BATT_LOW:    on = !d->batt_empty && d->batt <= 20u; break;
		case DC_LOWPOWER:    on = sends && d->low_power; break;
		case DC_SQ0:         on = d->squelch == 0; break;
		case DC_MONITOR:     on = d->monitor; break;
		case DC_DUAL:        on = d->dual && !d->scan; break;
		case DC_NOCALL:      on = !d->call; break;
		case DC_RECEIPTS:    on = !d->receipts; break;
		case DC_DRAIN:       on = d->light_always && d->dual; break;
		case DC_BT:          on = d->bt; break;
		default: break;
		}
		if (on)
			out[n++] = i;
	}
	return n;
}
