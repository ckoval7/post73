# Post73

<!-- The tagline is also in desktop/CMakeLists.txt. -->
**The modern Winlink-compatible email client.**

Send and receive [Winlink](https://winlink.org) mail over HF radio, from one window, on
Windows and Linux. Open the app, connect your radio, enter your callsign. The modem and
everything else it needs are included, and there is no .NET to install.

![Post73: folders, messages and a reading pane, with the radio along the bottom](docs/post73.png)

> **This is early software.** Read [what has been tested](#what-has-been-tested) before
> you rely on it, and don't make it your only way to pass emergency traffic.

## What it does

- **Mail** with folders, contacts, address groups, attachments and smaller copies of photos
- **Finds a gateway** that is likely to be in reach, and calls the next one if it does not answer
- **Winlink forms** such as ICS-213, weather (GRIB) and bulletin requests, position reports and an ICS-309 log
- **A map of the gateways,** with true distances and directions from your station, that needs no internet
- **Mail over the internet** when you have it, with no radio needed
- **Answers calls** from other stations, if you turn that on
- **Shows what is going on:** who is on the frequency, signal reports, and a live log of the modem and the app

Not there yet: tactical addresses, several callsigns, receipts, packet and PACTOR,
radio-only mail, scheduled connections, and spelling.

## Radios

| Radio | Connection |
|---|---|
| Radios run by [Thetis](https://github.com/ramdor/Thetis) | TCI: sound and control together, no virtual audio cables |
| Icom, Kenwood, Yaesu | USB or serial, and a sound device |
| Most others | Through [flrig](http://www.w1hkj.com), and a sound device |

The modem is ARDOP. An installed [Mercury](https://github.com/Rhizomatica/mercury) can be
used instead. VARA HF can be chosen too, but it is untested and not supported.

You need an amateur radio license to transmit, and a Winlink account to get your mail.

## Get it

Download Post73 from the [releases page](../../releases). So far these are all test releases.

- **Windows:** run the `-setup.exe`. You don't need admin rights to install it just for
  yourself.
- **Ubuntu 24.04, Debian 12 or later, and 64-bit Raspberry Pi OS:** install the `.deb`,
  `amd64` for a PC or `arm64` for a Raspberry Pi.
- **Other Linux:** use the `.AppImage`. Mark it as executable, then open it.

You can also [build it yourself](desktop/README.md#build).

On the first start it asks for your callsign, grid square and radio, and then shows whether
the radio answers. If you already use [Pat](https://getpat.io), its mailbox and settings
are picked up.

**Before you transmit with Thetis,** set its MOX time-out (Setup > General > Options >
Options-2). Thetis may otherwise stay keyed if a program that uses it crashes. More in
[docs/thetis.md](docs/thetis.md) and [docs/cat.md](docs/cat.md).

## What has been tested

As of December 2026:

| | |
|---|---|
| Thetis on Windows, with a real radio | Works: sound, tuning and keying |
| Winlink gateways over the air, with ARDOP | Works: we've connected to a few gateways, and both sent and received mail through one of them. Receiving failed once through another gateway. We've fixed the likely cause, but haven't been able to connect to that gateway again to check. |
| Kenwood CAT, on Windows | Works with Thetis's Kenwood CAT over com0com virtual ports. Not tried with a Kenwood radio. |
| Icom, Kenwood, Yaesu and flrig | Simulated radios only |
| Mercury | Simulated radios only, on Linux |
| Answering calls | Simulated radios only |
| VARA HF | Not tested |
| Linux downloads | They install and start on Debian, Ubuntu and Fedora. We haven't tried them on a real Raspberry Pi. |

Reports are welcome as [issues](../../issues). Please attach `modem.log`, from the app's
[data folder](desktop/README.md#files). It holds callsigns, so look through it first.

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

Help > About in the app shows every license. Post73 is not made or endorsed by any of these
projects, or by Winlink.

Post73's own code and the modem are under the [MIT License](LICENSE). Much of the code,
here and in ardopb, was written with AI (Claude).
