# The phone link (0.2.0)

What a phone or PC and the radio say to each other over Bluetooth, and how it gets there. The radio's side is
`src/wavex/phone.c` (Bluetooth on and off, the bytes, the screen) and `src/wavex/phlink.c` (the frames below); the page's side
is `web/phone/` (`ble.js` the bytes, `proto.js` the frames). Tests: `tests/link_cross.mjs`, `tests/phone_page.cjs`, `tests/phone_emu.py`.

## The link

Bluetooth Low Energy, the Nordic UART Service `6E400001-B5A3-F393-E0A9-E50E24DCCA9E`: the phone writes to `...0002`, the radio
notifies on `...0003` (switched on by the phone). Packets of 20 bytes at most; what they carry is one stream of bytes each way.

Only paired phones: until the link is encrypted with a paired phone's key the service answers "insufficient
authentication", and a stranger is sent away after 20 s. Pairing is only possible for two minutes after **Phone > Pair a
phone** (or the first time Bluetooth is switched on), with the six digits the radio shows. Outside those minutes the radio
advertises no name and a changing address that only paired phones can read. Nothing about a phone is kept on the radio; to
forget one, remove the radio in the phone's Bluetooth settings. The pairing is Bluetooth's older kind (LE legacy pairing): do it
where nobody records the air.

Off by default. **At power-on** (gX.bt_on) starts it with the radio. It stops while the FM radio is on and comes back by itself.
While a phone is connected the radio listens for texts in the background, as with Settings > Text > Background.

## Two languages on it

1. **Programming**: the 16 bytes `PROGRAMCOLORPROU`, outside a frame, start the same session as on the cable
   (`prog.c`, [CPS-LINK.md](CPS-LINK.md)), answered on this link: every stock command and every WaveX one. It ends with `E`, after
   15 s without a byte (the cable: 3 s), or when the link goes. While it runs nothing transmits, as with the cable. Send one
   command and wait for its answer: up to 4 s over Bluetooth, longer (8 s) for a commit. The radio takes 1024 bytes ahead.
2. **Frames**, between sessions:

        A5  type  seq  len  payload (len bytes)  crc (2, low byte first)

   crc: CRC-16/XMODEM (poly 1021, start 0) of type, seq, len and payload. A frame with a wrong crc gets no answer; bytes that stop
   for a second in the middle of a frame drop it. The longest payload to the radio is 96 bytes. All numbers little-endian.

The phone asks, and gets one answer: the type with 80 added, the same seq, and as payload a result byte (0 done, 1 refused, 2 not
known in this version, 3 not understood), then either the answer's fields or, refused, the radio's own words why, to be shown
as they are. Ask one thing at a time. (12 and 13 answer after a second or two when APRS has to be opened first: wait 8 s.)

| type | request | payload | answer after the 0 |
|---|---|---|---|
| 1 | hello | protocol 1, flags (1: tell me by yourself) | protocol, flags (1 public build), version*, call sign* |
| 2 | status | | the status, below |
| 3 | the texts again | | (then they come as events) |
| 4 | send a text | up to 50 characters, printable ASCII | |
| 5 | stop the text going out | | |
| 6 | the quick texts | | eight*  |
| 7 | set a quick text | number 0-7, up to 24 characters | |
| 8 | set the call sign | 0-10 characters (none: taken out) | |
| 9 | my position | latitude i32, longitude i32 (1/100000 degree), flags (1 set, 0 taken out; 2 for APRS's beacons too) | |
| 10 | the time | UTC: year u16, month, day, hour, minute, second; local offset i8 in half hours | |
| 11 | tune the shown side | what (0 up, 1 down, 2 frequency, 3 other side, 4 channel number from 1, 5 channel / VFO), value u32 (10 Hz) | |
| 12 | send an APRS beacon | | |
| 13 | send an APRS message | to, a 0, the text (1-47) | |
| 14 | the texts were read | | |
| 15 | don't tell me by yourself any more | | |

\* a string: its length in a byte, then its characters.

By itself (after a hello with flag 1; seq 0): **C2** the status, when it changed (at most every 0.4 s) and every 5 s. **C3** a text: all
those kept after the hello, then each new one and each change of one. **CD** an APRS message, the same, while the radio's APRS is open.

Status: battery % u8 (FF unknown), centivolts u16, minutes left u16 (FFFF unknown), flags u16, level dBm i8 (-127 nothing heard),
channel u16 (from 1; 0 VFO), receive u32, transmit u32 (10 Hz; 0 receive only), unread u8, the longest text now u8, Text's state u8 (0 idle, 1
listening, 2 receiving, 3 sending, 4 its Morse ID), the try u8, channel name*, why no text can go out here now* (empty: it can).
Flags: 1 receiving, 2 transmitting, 4 scanning, 8 channel (else VFO), 16 side B, 64 the clock is set, 128 a position is set, 256 APRS has a
position, 512 simple mode, 1024 APRS is open, 2048 a text can go out.

Text (C3): id u32, age in seconds u32, mine u8, state u8, tries u8, at most u8, the sender's number u8, level here dBm i8, level there dBm i8
(from the receipt, 0 not known), the characters. The id stays the same: a second C3 with it is that text's new state. States: 0 heard, 1
sending, 2 delivered, 3 failed, 4 stopped, 5 sent (one try, no answer asked), 6 no reply heard, 7 not confirmed
(both shown as "Sent, no receipt": the other radio may well have it), 8 channel busy.

APRS message (CD): id u32, age u32, mine u8, state u8 (0 heard, 1 sent, 2 acked, 3 rejected, 4 ack sent), who*, the characters.

## What it can't do

There is no PTT and no voice, and nothing keys the radio but the user's tap on Send: a text, an APRS message and a beacon go through the
same functions as from the radio's own screens, with the same rules (the call sign, the bands, the TX range, GMRS send, the busy
lock, the start-up wait, the cable, the battery, the time-outs), and their refusals come back in the radio's words. Simple mode refuses sending and
tuning from the phone. Setting the position doesn't send it anywhere; a beacon does, to everybody, so APRS gets it only with flag 2.
