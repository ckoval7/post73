# Better ARDOP, the desktop app

Winlink mail over ARDOP in one window: folders, messages and a reading pane, with
the radio along the bottom. It runs on Windows and Linux.

The app runs two programs out of sight, and needs both beside its own executable:

- `ardopb`, the modem, from this repository
- `pat`, the Winlink client, from <https://github.com/la5nta/pat>. Built and
  tested with 1.1.0; it uses Pat's HTTP interface.

It picks free network ports each time and writes Pat's settings itself, so
nothing has to be set up in either.

## Build

    make ardopb
    cmake -S desktop -B desktop/build -G Ninja -DCMAKE_BUILD_TYPE=Release
    cmake --build desktop/build
    cp "$(which pat)" desktop/build/
    ./desktop/build/better-ardop

Needs Qt 6.4 or later (`qt6-base-dev` and `qt6-svg-dev` on Debian and Ubuntu).

## Installers

- Windows: `tools/build-desktop-windows.sh` cross-builds the app on Linux and,
  with `nsis` installed, makes a setup program. It installs for the current user
  without an administrator. It is not signed, so Windows warns about it.
- Debian and Ubuntu: `tools/package-desktop-deb.sh` makes a package for the
  release it is built on and later ones.

Both take their version from `desktop/CMakeLists.txt`.

## Radios

`settingsdialog.*` offers Thetis over TCI, Icom, Kenwood and Yaesu over CAT, and
anything else through flrig. `Settings::radioArgs()` turns the choice into the
modem's options; `docs/thetis.md` and `docs/cat.md` explain those. The first run
asks for the same settings one step at a time and then shows whether the radio
answers.

## Other modems

File > Settings > Modem offers Mercury and VARA HF in place of ARDOP. ARDOP is the
default, and the first-run setup does not mention the others.

- [Mercury](https://github.com/Rhizomatica/mercury) is not included. If it is
  installed, the app starts its console version out of sight, with the sound
  devices chosen in Settings and a settings file of its own
  (`mercury.ini` in the app's folder, rewritten each time). Or the app can use a
  Mercury that is already running.
- VARA HF has to be running already. Nobody has tested it with this app, and it is
  not supported.

Both have VARA's interface, which Pat calls `varahf`. The app still tunes and
keys the radio, through `ardopb --rig-only`, so their own PTT must be off. With
Thetis, their sound goes through VAC, not TCI. Three things differ from ARDOP:

- Mercury reaches only stations that run Mercury, in a release that connects to
  this one. Find a gateway lists those registered with the service code
  `MERCURY`.
- The app tunes the radio itself (`Station::tune()`) and leaves it on the
  gateway's frequency. Pat would tune it back before Mercury sends its closing
  station ID.
- There is no waterfall or receive level.

## Files

Settings, drafts, the address book, gateway history and logs are in
`%LOCALAPPDATA%\better-ardop` on Windows and `~/.local/share/better-ardop` on
Linux. `modem.log` and `pat.log` there are the first places to look when
something goes wrong.

Mail is in Pat's own mailbox folder, so messages from a Pat you already use show
up here. The first run also copies its callsign, grid square and password. Its
settings file is never changed. Its schedule and listeners are not copied: the
app transmits only after someone presses Connect.

`--data-dir FOLDER` keeps everything, mail included, in one folder of its own.

## How it stops

The modem is started with `--parent`. It unkeys the radio and exits when its
standard input closes, which happens both when the app exits and when it
crashes. The app waits up to six seconds for that before it ends the modem by
force.

## Where things are

| | |
|---|---|
| `station.*` | Starts, configures and stops the modem and Pat |
| `patclient.*`, `websocket.*` | Everything that knows Pat's interface |
| `mainwindow.*` | The window, and the course of a session |
| `radiopanel.*`, `waterfall.*` | The strip along the bottom |
| `devices.*` | The serial ports and sound devices to choose from |
| `gateways.*`, `gatewaydialog.*` | Gateways, and how each one's last call went |
| `composewindow.*`, `addressbook.*`, `settingsdialog.*` | The other windows |
| `style.qss` | Colors and sizes |

Levels, spectrum and channel state come from the modem's telemetry port, using
the reader in `gui/`. The dial frequency comes from its `--rigctl` port. Pat is
the only program on the host port, which takes one client.
