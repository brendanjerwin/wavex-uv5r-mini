<div align="center">

<img src="assets/wavex-logo.png" width="140" alt="WaveX logo">

# WaveX Mini — custom firmware for the Baofeng UV-5R Mini

**A new operating system for a tiny handheld radio.** 24 phone-style apps, texting between radios, a spectrum scope, zones and a channel editor, APRS, satellites, FM radio with station names, themes, its own CPS, and a phone page over Bluetooth.

Install it from your browser. No software to install. You can always go back to Baofeng's firmware.

![Version](https://img.shields.io/badge/firmware-1.0.7-2EB7FF)
![MCU](https://img.shields.io/badge/MCU-JieLi%20pi32v2-blue)
![Radio](https://img.shields.io/badge/only%20for-NRFB%20V0.05%20HW%20V1.7-red)
![License](https://img.shields.io/badge/license-MIT%20%2B%20Commons%20Clause-green)
![Views](https://komarev.com/ghpvc/?username=uv32-wavex-wavex-uv5r-mini&label=views&color=8a2be2)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20chat-5865F2?logo=discord&logoColor=white)](https://wavexradio.com/discord)
[![Ko-fi](https://img.shields.io/badge/Ko--fi-buy%20us%20a%20coffee-FF5E5B?logo=ko-fi&logoColor=white)](https://ko-fi.com/wavexradio)

**[🌐 wavexradio.com/uv5rmini](https://wavexradio.com/uv5rmini)** · **[⚡ Install it now](https://wavexradio.com/uv5rmini/install)** · **[🛠 Build your radio](https://wavexradio.com/uv5rmini/build)** · **[🧰 WaveX CPS](https://wavexradio.com/uv5rmini/cps/)** · **[📱 Phone page](https://wavexradio.com/uv5rmini/phone/)** · **[📘 Guide](https://wavexradio.com/uv5rmini/guide)** · **[📺 YouTube](https://www.youtube.com/@WaveX-Radio)**

**[▶ Watch the video tour](https://www.youtube.com/watch?v=vJh_Mp0KTg0)** · **[🎮 Try it in your browser](https://wavexradio.com/uv5rmini/try)** · **[📖 Features](https://wavexradio.com/uv5rmini/features)** · **[💬 Discord](https://wavexradio.com/discord)** · **[☕ Support](https://ko-fi.com/wavexradio)**

<img src="screenshots/banner.png" alt="WaveX Mini screens: home, apps, Text, Scope, FM radio, Zones">

</div>

> [!CAUTION]
> ## Only for 5RMINI NRFB, firmware V0.05, hardware V1.7
> **Check yours first.** MENU > Radio Info must say **V0.05** and **V1.7**. Then radio off, hold **8** and switch on: it must say **5RMINI NRFB**.
>
> Does yours say anything else, like V0.04 or V0.27? **Don't install WaveX on it.** It looks the same outside but needs different firmware, and the wrong one can leave it unable to start. Other versions may come later.

---

## Highlights

| | |
|---|---|
| 💬 **Text** | Messages from radio to radio with receipts and a signal report, by keypad, CPS or phone. Works with WaveX on the [UV-32](https://github.com/uv32-wavex/wavex-uv32) and the [DM-32](https://github.com/uv32-wavex/wavex-dm32). |
| 📍 **Position and relay** | Share where you are in a text and see distance and direction. Leave a radio on a hill and it passes messages on. |
| 🔎 **Scanner, Scope, Finder** | Channels or a whole band, a spectrum with waterfall, a time machine that records it, and a finder that reads repeaters' tones and saves them as channels. |
| 🗂 **Zones and a channel editor** | Up to 24 zones, and every channel edited on the radio: name, offset, tones. [CHIRP](https://chirpmyradio.com) still works. |
| 🤝 **Can't talk? and Doctor** | Hold two radios side by side: it reads the other one, shows what is different and fixes it. Doctor checks your own settings in plain words. |
| 🛰 **For hams** | APRS (experimental), satellites with Doppler, pictures by SSTV (Robot 36), a repeater check. |
| 🦊 **On the hunt** | Fox with a rising tone, Direction (turn around once and see where it comes from), and RFI hunt for the noisy charger at home. |
| 🌦 **Weather** | Finds the strongest NOAA station and can watch for severe weather warnings. |
| 📻 **FM radio** | Seek, presets, stereo, station names and song titles. It pauses when somebody calls. |
| 👨‍👩‍👧 **Simple mode and SOS card** | Only the channels you pick, in big letters, for kids and guests. Games and FM if you allow them. |
| 📱 **Your phone** | Texts, channels, clock and APRS on a web page over Bluetooth. No app to install. |
| 🎨 **Your look** | Twelve themes or your own colours, four home screens, your own picture, and a radio that can talk. |

<div align="center">
<img src="screenshots/grid1.png" width="180"> <img src="screenshots/match.png" width="180"> <img src="screenshots/satellites.png" width="180"> <img src="screenshots/simple.png" width="180">
<br>
<img src="screenshots/finder.png" width="180"> <img src="screenshots/direction.png" width="180"> <img src="screenshots/games.png" width="180"> <img src="screenshots/phone.png" width="180">
</div>

## Install it

You need the radio above, the usual two-pin Baofeng programming cable, **Chrome or Edge on a computer**, and Baofeng's own V0.05 firmware file. That file is Baofeng's, so it isn't here; the installer tells you where people find it and checks that you have the right one.

1. Open **[wavexradio.com/uv5rmini/install](https://wavexradio.com/uv5rmini/install)** and follow the steps.
2. **Back up first** and keep the file: your radio's calibration exists nowhere else.
3. The first install takes about 10 minutes. After that, updates take about 2, with no keys to hold.

The same installer puts Baofeng's firmware back any time. To use it without internet, download it from the [releases page](../../releases).

## WaveX CPS

Channels, zones, settings, keys, the Studio for the look, pictures and a live screen, by cable or Bluetooth, in one page: **[wavexradio.com/uv5rmini/cps](https://wavexradio.com/uv5rmini/cps/)**.

<div align="center">
<img src="screenshots/cps-channels.jpg" width="48%"> <img src="screenshots/studio-apps.jpg" width="48%">
</div>

## Still experimental

APRS receive hears real stations but can miss some. Weather warnings in words, the text relay, satellites and Direction have had little time on real signals. Tell us how they do.

## Legal and safety

- The first start asks where the radio may transmit: **Ham + GMRS**, **Listen only** or **Full** (Baofeng's own range, where your licence decides). Nothing is sent until you choose.
- You need an **amateur licence** for the ham bands and a **GMRS licence** for GMRS (US). Check your own country's rules.
- Anything that sends by itself is off until you turn it on.
- The installer and the CPS never write your radio's calibration, and the update mode stays in WaveX, so a stopped install can be run again.
- **You use this at your own risk.** No warranty. Not affiliated with or endorsed by Baofeng. Baofeng is a trademark of its owner.

## Help and ideas

Questions and ideas go to [Discord](https://wavexradio.com/discord), bugs to [Issues](../../issues). Say your WaveX version (MENU > About) and how to make it happen. Please don't post your backup file.

Want to change something? [BUILDING.md](BUILDING.md) has the layout, the build and the tests. The cable and Bluetooth protocols are in [firmware/docs](firmware/docs).

## Thanks

WaveX Mini is built on **[Open UV-5R Mini](https://github.com/MegaTheLEGEND/Open-UV5R-Mini)** by MegaTheLEGEND and its contributors: its core with the update mode, drivers and stores are used here, unchanged or adapted. The update loader comes from **MM9PDY's** to-stock patches, used unmodified with his notice. Protocol facts come from the public notes of Open UV-5R Mini, Codeplug Studio and UV-5R_MINI_RADIO_MOD. And thanks to everyone who tested it.

## License

MIT with the Commons Clause and a credit condition, as Open UV-5R Mini: free to use, change and share, **never for sale**. The WaveX CPS is GPL-3.0. Details and the other parts: [LICENSE.md](LICENSE.md).

<div align="center">

⭐ **If WaveX is useful to you, a star helps other UV-5R Mini owners find it.**

[💬 Join the Discord](https://wavexradio.com/discord) · [☕ Buy us a coffee](https://ko-fi.com/wavexradio)

</div>
