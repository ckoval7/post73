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
To make the Windows version from Linux, see `tools/build-desktop-windows.sh`.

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
| `gateways.*`, `gatewaydialog.*` | Gateways, and how each one's last call went |
| `composewindow.*`, `addressbook.*`, `settingsdialog.*` | The other windows |
| `style.qss` | Colors and sizes |

Levels, spectrum and channel state come from the modem's telemetry port, using
the reader in `gui/`. The dial frequency comes from its `--rigctl` port. Pat is
the only program on the host port, which takes one client.
