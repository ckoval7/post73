<h1>
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/brand/post73-wordmark-dark.svg">
    <img src="docs/brand/post73-wordmark-light.svg" alt="Post73" width="360">
  </picture>
</h1>

<!-- The tagline is also in desktop/CMakeLists.txt. -->
**The modern Winlink-compatible email client.**

With Post73, you can send and receive [Winlink](https://winlink.org) mail over HF
from one window on Windows or Linux. Open Post73, connect your radio and enter
your callsign. Post73 comes with the modem and the other software you need.
You don't need to install .NET.

![Post73: folders, messages and a reading pane, with the radio along the bottom](docs/post73.png)

> **This is early software.** Read [what has been tested](#what-has-been-tested) before
> you rely on it, and don't make it your only way to pass emergency traffic.

## What it does

- **Organize your mail** in folders, keep contacts and address groups, and send attachments and smaller copies of photos.
- **Find a gateway** you're likely to reach. If it doesn't answer, Post73 can try the next one.
- **Fill out Winlink forms** such as ICS-213, request bulletins, send position reports and keep an ICS-309 log.
- **Request a weather forecast** by radio and see the wind, rain and pressure forecast for your station on a map.
- **Open your own weather files.** Post73 reads GRIB 1 files from your computer, but not GRIB 2.
- **Check the gateway map** for accurate distances and bearings from your station, even when you're offline. You can keep it open in its own window and watch your calls live.
- **Send and receive mail over the internet** without a radio.
- **Answer calls** from other stations automatically if you turn this on.
- **See who's on the frequency**, check signal reports and follow the live log for Post73 and the modem.

![The gateway map during a real session: AF8I doesn't answer, so Post73 calls KB2PCN-8 and connects](docs/gateway-map.gif)

*The gateway map on the air on 20 meters. AF8I doesn't answer, so Post73 calls KB2PCN-8 and connects. We cut most of the waiting.*

![The map shows wind arrows, pressure lines and light rain around the station. A table lists the forecast for each time.](docs/weather-map.png)

*This forecast came in over HF as a 5 KB file. Choose a time in the table to see it on the map, or click the map for the forecast at another place.*

Post73 doesn't yet support tactical addresses, multiple callsigns, message receipts,
PACTOR, radio-only mail, scheduled connections or spell checking.

## Radios

| Radio | Connection |
|---|---|
| Radios run by [Thetis](https://github.com/ramdor/Thetis) | TCI carries both audio and radio control. You don't need virtual audio cables. |
| Icom (including the IC-7300 and IC-7300MK2), Kenwood, Yaesu | USB or serial, and a sound device |
| Most others | Through [flrig](http://www.w1hkj.com), and a sound device |

Post73 uses ARDOP by default. If you've installed [Mercury](https://github.com/Rhizomatica/mercury)
or [Data2G](https://github.com/arodland/Data2G), turn it on in File > Settings > Modems. You
can then switch modems from the button next to the radio's name. Both only reach
stations that use the same modem. No Winlink gateways use Data2G yet, so for now it's for
sending mail directly to another Data2G station. You can also select VARA HF, but we
haven't tested it and don't support it.

**Packet on VHF and UHF** works through [Dire Wolf](https://github.com/wb2osz/direwolf),
a free program that you install separately. Connect an FM radio to your computer with a
sound interface, such as a SignaLink or a Digirig, and turn on Packet in File > Settings >
Modems. Post73 starts Dire Wolf for you and lists the packet gateways near you. You tune the
radio yourself. Get Dire Wolf 1.8 or later if you can. Post73 can't connect through
digipeaters yet. We haven't been able to test packet on the air, so please tell us how it
goes if you try it. See [how to set up packet](desktop/README.md#packet).

You need an amateur radio license to transmit, and a Winlink account to get your mail.

## Get it

Download Post73 from the [releases page](../../releases).

- **Windows:** Run the `-setup.exe` file. Choose Just me to install
  without admin rights. You need admin rights to install or
  remove a copy for everyone on this PC.
- **Ubuntu 24.04, Debian 12 or later, and 64-bit Raspberry Pi OS:** install the `.deb`,
  `amd64` for a PC or `arm64` for a Raspberry Pi.
- **Other Linux:** use the `.AppImage`. Mark it as executable, then open it.

You can also [build it yourself](desktop/README.md#build).

The first time you open Post73, enter your callsign and grid square and choose
your radio. Post73 then checks whether it can connect to the radio. If you already
use [Pat](https://getpat.io), Post73 uses your mailbox and copies settings such as
your callsign and grid square.

**If you connect your radio by USB,** check the receive level before you make a call.
It was too high at first on our IC-7300MK2. You can turn it down on the radio or in
your computer's sound settings. On Linux, your account also has to be in the `dialout`
group to use the radio's USB port. Post73 tells you if it isn't.

**Before you transmit with Thetis,** set its MOX time-out (Setup > General > Options >
Options-2). Without a time-out, your radio may stay keyed if a program connected
to Thetis crashes. For setup details, see [docs/thetis.md](docs/thetis.md)
and [docs/cat.md](docs/cat.md).

## What has been tested

As of January 2027:

| | |
|---|---|
| Thetis on Windows, with a real radio | Audio, tuning and keying all worked. |
| Winlink gateways over the air, with ARDOP | We connected to a few gateways, and sent and received mail through two of them. Receiving failed once through another gateway. We've fixed the likely cause, but haven't been able to connect to that gateway again to check. |
| Kenwood CAT, on Windows | We tested Kenwood CAT with Thetis over com0com virtual ports. It worked, but we haven't tried it with a Kenwood radio. |
| Icom IC-7300MK2 over USB, on Linux | Post73 connects to a real radio and receives its audio. We haven't confirmed transmitting with it yet, or tried it on Windows. |
| Other Icom radios, Kenwood, Yaesu and flrig | Simulated radios only |
| Mercury | Simulated radios only, on Linux |
| Packet, with Dire Wolf | On Windows, Post73 connects to Dire Wolf. We haven't tried it on the air, and we don't have a way to. With simulated radios on Linux, we sent mail both ways between two stations at 1200 baud. |
| Data2G | It connects and keys the radio on Windows. We've only sent mail with simulated radios, on Linux, both ways between two stations. |
| Answering calls | Simulated radios only |
| VARA HF | Not tested |
| Weather map | Wind, pressure and rain worked with a forecast we received over the air. We've tried temperature, clouds and waves only with made-up files. |
| Linux downloads | They install and start on Debian, Ubuntu and Fedora. We haven't tried them on a real Raspberry Pi. |

Please report problems in [issues](../../issues) and attach `modem.log` from
the [data folder](desktop/README.md#files). Check the log before you share it
because it contains callsigns.

## Build it, or look inside

[desktop/README.md](desktop/README.md) explains how the app is built and how it works.
[MODEM.md](MODEM.md) is about the modem, `ardopb`, which also runs on its own.

## Credits

Post73 is mostly other people's work:

- [Pat](https://getpat.io), which handles the Winlink mail, by Martin Hebnes Pedersen LA5NTA and contributors
- [ardopb](https://github.com/rfb/ardopb), the modem, by Ryan Barber. It comes from
  [ardopcf](https://github.com/pflarue/ardop) by Peter LaRue AI7YN and contributors, and
  ardopc by John Wiseman G8BPQ
- ARDOP itself, created by Rick Muething KN6KB
- [Qt](https://www.qt.io) and [miniaudio](https://miniaud.io)
- [Natural Earth](https://www.naturalearthdata.com), the outlines on the gateway map

You can read all the licenses in Help > About. Neither Winlink nor any of these
projects makes or endorses Post73.

Post73's own code and the modem are under the [MIT License](LICENSE). Much of the code,
here and in ardopb, was written with AI (Claude).
