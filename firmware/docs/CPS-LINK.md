# The WaveX extension of the cable protocol (0.2.0)

Everything here is inside a normal programming session (the hello, `prog.c`), over the cable at 115200 baud or over
Bluetooth's serial link (the same bytes). A radio that doesn't know it ignores the bytes; ask `info` first.

    request   'X' op area off(u32 LE) len(u16 LE) [data: len bytes, op write only] crc(u16 LE)
    answer    read, info:   'X' op area off(u32 LE) len(u16 LE) data crc(u16 LE)
              write, commit: 06 done, 15 refused (nothing changed by a refused commit)

`crc` is CRC-16/XMODEM (poly 1021, start 0) of everything before it from the 'X' on. `len` is at most 512 (256 before 0.2.7). Nothing is
scrambled. An address outside the area, a wrong crc, an unknown area: 15.

| op | name | |
|---|---|---|
| 0 | info | area 0, off 0, len 0. Data: "WXM2", the version text (16 bytes, 0-padded), caps u32 (bit 0 this table, 1 picture slots, 2 Bluetooth, 3 voice, 4 the fast update, 5 the packed screen), flags u8 (bit 0 public build), 3 bytes 0, the build's number u32 (0.2.7: the word at 0x5F14 of its app; 0 before) |
| 1 | read | |
| 2 | write | in order from offset 0; what is written takes effect at `commit` |
| 3 | commit | off = how many bytes were written, len 0 |

| area | what | size | read | write |
|---|---|---|---|---|
| 1 | gX, the settings of 0.2.0 (`src/wavex/ext.h` WxX, 256 bytes, its CRC-32 right) | 256 | yes | yes |
| 2 | the zone table (MM9PDY's MMZ1, the sector at 0xC000) | 4096 | yes | yes |
| 3 | the power-on picture and wallpaper, 128 x 128 RGB565, high byte first | 32768 | yes | yes |
| 4-7 | PICTURES slot 1-4 (`src/wavex/pics.h`: a 64-byte head, then the picture as Robot 36 sends it) | 118784 | yes | yes |
| 8 | Text's settings: call sign 11, flags u8 (1 receipts, 2 background, 4 high, 8 GMRS send), 8 quick texts of 25 | 212 | yes | yes |
| 9 | APRS's settings record (`src/wavex/sig.h` SigSet as sigset.c packs it) | 256 | yes | yes |
| 10 | the screen now, 128 x 128 RGB565, high byte first | 32768 | yes | no |
| 11 | status: battery % u8, centivolts u16, minutes left u16 (FFFF unknown), the chip id u16, memory chip ok u8 | 8 | yes | no |
| 12 | a new WaveX (0.2.7, `src/wavex/fup.h`), see below | up to 466960 | no | yes |
| 13 | the screen, packed, only what changed (0.2.8), see below | | yes, len 0 | no |

The version is e.g. "0.2.0 test"; `caps` is 15 in 0.2.0, 31 in 0.2.7, 63 in 0.2.8. A commit's `off` is the area's whole size (areas 4-7: 115264). The block sent
last may be sent again (its answer got lost): the same bytes are answered 06. Anything else out of order is refused, and the write
starts again at offset 0; a stock `W` or a new write gives up one that was begun. A command with a `len` over the limit is refused and the
bytes up to the next 50 ms of quiet are dropped. The zone table goes through the radio's journal (a power cut leaves the old one or the
new one); it has to be a whole MMZ1 table, or 4096 bytes FF for none. The power-on picture's first two pixels are written at the commit:
while they read FF FF FF FF there is no picture (two white pixels there are kept as FF DF FF FF).

A session with only `info` and reads of areas 10, 11 and 13 leaves the radio's screen as it is: hello, read area 10, `E`, and again for the
next look. Any other command shows "PC link" (over Bluetooth "Phone link") until the session ends. Over Bluetooth ([PHONE-LINK.md](PHONE-LINK.md))
the same bytes, longer waits: 4 s an answer, 8 s a commit, and 15 s of quiet end the session instead of 3 s. `web/phone/ble.js` has the
cable links' calls.

Writes of areas 3-7 erase a 4 KB sector when they reach it, so a write must go through in order; a picture whose
commit never came is not shown. Never on an empty battery. The calibration can't be reached by any area. The three
areas with text or numbers (1, 8, 9) are checked and limited on the radio: the page can't set what the menus can't.

## The packed screen (area 13, from 0.2.8)

Read with len 0 and off = the number of the picture you have (0: none). The answer's own len says how long it is: the new picture's
number (u16), then each row that changed since that picture (all of them if the radio's last one isn't it): the row (0-127), then
until 128 pixels are there: a byte 0-127 and one pixel (high byte first): that pixel byte + 1 times; a byte 128-255 and byte - 127
pixels as they are. Like areas 10 and 11 it leaves the radio's screen, its light and what it receives alone (the FM radio stops).

## The fast update (area 12, from 0.2.7)

What is sent: the new version's system part (its app from 0x5F00 on, filled up with FF to a multiple of 32 bytes), then its updater
(4096 bytes, `fast` in the .wxmini package), then 16 bytes: "WXUP", the system part's length, its CRC-32, the updater's CRC-32 (u32
little-endian each). In blocks of 512, commit with off = everything's length (up to 15 s). It waits in free places of the external
flash; the commit checks both CRCs and that it is a system for this radio. Refused below 20 % battery. From the first block on the
session takes only `X` commands (`E` once the commit is accepted; 3 s of quiet end it too). When the session ends the radio restarts, puts it in and restarts again (about half a
minute, its own screen). A power cut on the way: it carries on at the next power-on; only in the moment when the first sector is
changed (some 0.1 s, twice) would it need the usual install over the cable's update mode.

## Pictures (areas 4-7)

Little-endian. The same table is in `src/wavex/pics.h`.

| offset | size | what |
|---|---|---|
| 0 | 4 | "WXPC" |
| 4 | 1 | version, 1 |
| 5 | 1 | format, 1: Robot 36 |
| 6 | 2 | 0 |
| 8 | 2 | width, 320 |
| 10 | 2 | height, 240 |
| 12 | 4 | length of the picture, 115200 |
| 16 | 4 | CRC-32 (as in ZIP) of the 115200 bytes |
| 20 | 24 | name, printable ASCII, padded with 0 |
| 44 | 16 | 0 |
| 60 | 4 | FF FF FF FF as sent; the radio writes "DONE" here at the commit, last |
| 64 | 76800 | Y, 240 rows of 320, top row first |
| 76864 | 38400 | colour, 240 rows of 160; row n goes out with line n: even n is R-Y, odd n is B-Y, each the mean of 2 x 2 pixels of the lines n and n+1 (n even) |

Send 115264 bytes (offset 0 to the end of the colour) and commit with off = 115264: the radio checks the head and the CRC,
then the picture is in the list. The bytes are the values on the air (0 is 1500 Hz, 255 is 2300 Hz). From R, G, B 0-255:

    Y   =  16 + ( 65.738 R + 129.057 G +  25.064 B) / 256
    R-Y = 128 + (112.439 R -  94.154 G -  18.285 B) / 256
    B-Y = 128 + (-37.945 R -  74.494 G + 112.439 B) / 256

To delete a picture: write its first 64 bytes as FF (which erases the first sector) and don't commit.

## The settings of 0.2.0 (area 1)

The same as `src/wavex/ext.h` WxX (web/cps/tests/xcheck_x.cjs compares the two). Little-endian; text is ASCII, padded with 0;
a byte not listed is kept as the radio has it. Read it, change the fields, put the CRC right, write all 256 bytes: the radio
then holds every field to its limits. Byte 90 and bytes 236-239 are what the radio learned by itself (its weather receiver, its battery).

| offset | size | field | what |
|---|---|---|---|
| 0 | 3 | magic, ver | "WX", 1 |
| 4 | 9 | key_fn | what the keys do, `KF_*` (0 as built): side key pressed, held; flashlight; *; #, each pressed and held; PTT B |
| 16 | 1 | simple_on | 1: simple mode |
| 17 | 1 | simple_flags | bit 0 no transmitting, 1 says the channel; 1.0.5: MENU opens 2 the games, 3 the FM radio, 4 the squelch; 1.0.6: 5 on at every switch-on |
| 18 | 4 | simple_pin | its code, digits 0-9; FF none |
| 22 | 32 | simple_ch | 16 channel numbers from 0, u16; FFFF none |
| 56 | 1 | tag_on | 1: sends my name after a transmission |
| 57 | 1 | tag_show_off | 1: names heard aren't shown |
| 58 | 10 | tag_name | the name |
| 68 | 1 | relay_on | not read: the relay is off at every power-on |
| 72 | 4 | pos_lat | my position, i32, 1/100000 degree |
| 76 | 4 | pos_lon | |
| 80 | 1 | pos_set | 1: there is one |
| 81 | 1 | wx_alert | weather warnings: 0 off, 1 on the weather channel, 2 in the background |
| 82 | 1 | wx_ch | the weather channel, 0-6 |
| 83 | 1 | smart_scan | 1: busy channels more often |
| 84 | 1 | talk | the voice: 0 off, 1 when asked, 2 at every change |
| 85 | 1 | talk_vol | 0 as the radio, 1-15 |
| 86 | 1 | talk_what | bit 0 keys and menus too |
| 87 | 1 | bt_on | 1: Bluetooth from power-on |
| 88 | 1 | bt_flags | the radio's own |
| 89 | 1 | id_quiet | minutes of quiet before a chat's closing Morse ID, 0: 2 |
| 90 | 1 | wx_same | the radio's own: which modem setting hears the warnings' data |
| 91 | 1 | light_dim | 0.2.6: when the light's time is up: 0 goes off, 1 dims and stays on |
| 92 | 1 | light_long | 0.2.6: with stock's backlight setting at 4 (20 s): 1 = 30 s, 2 = 1 min, 3 = 2 min; 0: 20 s |
| 93 | 1 | key_beep | 1.0.4: 1: a short tone at each key |
| 96 | 2 | th_accent | the theme, RGB565 u16, 0 as built |
| 98 | 2 | th_bg | |
| 100 | 2 | th_card | |
| 102 | 2 | th_text | |
| 104 | 2 | th_dim | |
| 106 | 1 | home_style | 0 as built, 1 tall digits, 2 the name big, 3 minimal |
| 107 | 1 | home_items | leaves out: bit 0 meter, 1 tone, 2 step, 3 the other side; bit 4: the battery as a number |
| 108 | 1 | wallpaper | 1 the power-on picture, 2 its colours behind home too |
| 109 | 1 | boot_ms10 | how long it stays, 0.1 s, at most 50; 0 as built |
| 110 | 14 | boot_text | a line on it |
| 124 | 8 | apps_off | bit n: app n (`look.h` AP_*) isn't on the grid |
| 132 | 32 | apps_order | app numbers in order, FF ends; all 0 as built |
| 164 | 72 | sos | the emergency card, 3 lines of 24 |
| 252 | 4 | crc | CRC-32 (as in ZIP) of 0-251 |
