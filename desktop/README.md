# Post73, the desktop app

Winlink mail over ARDOP in one window: folders, messages and a reading pane, with
the radio along the bottom. It runs on Windows and Linux.

Winlink mail is handled by [Pat](https://getpat.io), by Martin Hebnes Pedersen
LA5NTA and contributors. The installers include it, and the app starts it and
sets it up. There is nothing to install, configure or learn in Pat itself.

The app needs two programs beside its own executable:

- `ardopb`, the modem, from this repository ([MODEM.md](../MODEM.md))
- `pat`, from <https://github.com/la5nta/pat>. Built and tested with 1.1.0; the
  app uses its HTTP interface.

It picks free network ports each time and writes Pat's settings itself.

## Build

    make ardopb
    cmake -S desktop -B desktop/build -G Ninja -DCMAKE_BUILD_TYPE=Release
    cmake --build desktop/build
    cp "$(which pat)" desktop/build/
    ./desktop/build/post73

Needs Qt 6.4 or later (`qt6-base-dev` and `qt6-svg-dev` on Debian and Ubuntu). File >
Print is left out if Qt was built without its PrintSupport module.

## Installers

- Windows: `tools/build-desktop-windows.sh` cross-builds the app on Linux with the
  Qt from `tools/build-qt-windows.sh` and,
  with `nsis` installed, makes a setup program. It asks whether to install
  for one user, which needs no administrator, or for everyone on the PC. It is
  not signed, so Windows warns about it. Releases are signed: a `v*` tag builds,
  signs and publishes one (`docs/signing.md`).
- Linux: `tools/build-linux-packages.sh` makes both downloads in a Debian 12
  container, for the kind of processor it runs on. `tools/check-linux-package.sh`
  tries one on a clean system.
  - `tools/package-desktop-deb.sh` makes the package for Debian, Ubuntu and
    Raspberry Pi OS, for the release it is built on and later ones.
  - `tools/package-appimage.sh` makes the AppImage, which carries its own Qt.

All take their version from `desktop/CMakeLists.txt`, and both replace an installed
Better ARDOP, the app's name up to version 0.4.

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
Thetis, their sound goes through VAC, not TCI. These things differ from ARDOP:

- Mercury reaches only stations that run Mercury, in a release that connects to
  this one. Find a gateway lists those registered with the service code
  `MERCURY`.
- The app tunes the radio itself (`Station::tune()`), and not again until Mercury
  has sent its closing station ID. Pat would tune back too soon.
- Mercury decides how often to call, for about two minutes for each gateway.
- There is no waterfall or receive level.

## Choosing gateways

The first call goes to the gateway the person chose. If it does not answer, the
next ones are called by themselves, on the same band unless File > Settings >
Calling says otherwise. Defaults: on, same band, within 1000 miles, 3 calls to
each. `gatewaysToTry()` in `gateways.cpp` decides the order:

1. favorites
2. the first gateway's band, then the other ticked bands, most promising first
3. within a band, the best chance: `propagation.*` guesses whether the path works
   from band, distance and where the sun is, and `gateways.json` remembers who
   has answered before

Left out are gateways too far away and those off the air at this hour. The hours
are in Winlink's list, which Pat keeps on disk but does not pass on. Winlink does
not say which time zone they are in; the data only makes sense as UTC.

The guess needs no internet and knows nothing about today's conditions. It is a
way to sort a list, not a forecast.

A station typed in with Radio > Enter a station is called on its own.

## The map

Find a gateway shows the gateways in its list on a map, so the same filters apply.
`gatewaymap.*` draws it from outlines that are part of the program, so it needs no
internet. It is an azimuthal equidistant map: distances and directions from the
station are true. A dot is one gateway with all its frequencies that are in the list,
and choosing it picks the most promising one. Places are as exact as the grid squares:
four characters, such as FN31, can be 70 miles off.

`map/world.bin` is made by `tools/build-map-data.py` from
[Natural Earth](https://www.naturalearthdata.com)'s 1:50 million data, which is in the
public domain.

## Mail over the internet

Radio > Get mail over the internet connects Pat to Winlink's servers by telnet.
It needs no radio or modem. `cms` in `settings.json` sets another server. The
connection is not encrypted, as on the air; the account password is only used to
answer a challenge.

## Answering calls

Radio > Answer calls from other stations has Pat listen (`listen` in its settings)
on the frequency the radio is on, for calls to the station's own callsign. It makes
the radio transmit without anyone pressing Connect, so it is never saved: it is off
each time the app starts. The radio panel and the status bar say when it is on, who
is connected, and afterwards how the call went.

A caller gets the messages in the outbox that are addressed only to that caller.
A message with "Deliver only when connected directly" ticked goes no other way.

Pat reads its settings only when it starts again, so turning this on or off loses a
form that is still open in the browser. If the modem is restarted during a call, the
app has Pat start again too, because Pat does not notice.

## Forms

File > New form lists Winlink's standard forms (ICS-213, check-ins and so on).
They are not included. The first time, the app has Pat download them, and from then
on they work without the internet. As in Winlink Express, a form is filled in in
the web browser. Pat makes the message from it and holds the form's data, and
`formsdialog.*` waits for that and opens the message. So a form that is not yet in
the outbox is lost when Pat restarts, and can't be a draft.

Received forms have a Show the form button. Reply offers the form's own reply form,
if it has one.

## Weather, bulletins and position

Tools > Request weather and bulletins writes a message to Saildocs (GRIB files) or
to Winlink's `INQUIRY` address (the catalog). Only a few catalog names are built in.
Asking for `LIST` gets the rest, and any name can be added. Tools > Send position
report writes to `QTH`. The answers come as mail.

## Folders

Deleted and the person's own folders are directories beside Pat's four in its
mailbox. Pat reads and moves messages in them but does not list them, so
`mailfolders.*` does. Pat's own web page does not show them.

## Not there yet

Things Winlink Express does and this app does not: tactical addresses and several
callsigns, message receipts, packet and PACTOR, radio-only mail, connecting on a
schedule, and spelling.

## Files

Settings, drafts, the address book, gateway history and logs are in
`%LOCALAPPDATA%\post73` on Windows and `~/.local/share/post73` on
Linux. `modem.log` and `pat.log` there are the first places to look when
something goes wrong.

Mail is in Pat's own mailbox folder, so messages from a Pat you already use show
up here. The first run also copies its callsign, grid square and password. Its
settings file is never changed. Its schedule and listeners are not copied: the
app transmits only after someone presses Connect.

The app was called Better ARDOP up to version 0.4. On the first start, Post73 gives
that folder its new name, with everything in it.

`--data-dir FOLDER` keeps everything, mail included, in one folder of its own.

## How it stops

The modem is started with `--parent`. It unkeys the radio and exits when its
standard input closes, which happens both when the app exits and when it
crashes. The app waits up to six seconds for that before it ends the modem by
force.

## Credits and licenses

This app is mostly other people's work, above all Pat, by Martin Hebnes Pedersen
LA5NTA, and the ARDOP modems of Rick Muething KN6KB, John Wiseman G8BPQ, Peter
LaRue AI7YN and Ryan Barber. Help > About names them and shows every license.

`tools/collect-licenses.py` gathers the licenses when an installer is made,
including those of the modules inside Pat and the code inside Qt. It stops if it
meets a module of Pat without a license it knows about.

Qt is used under the LGPL version 3, as separate libraries that anyone may
replace with their own build.

## Where things are

| | |
|---|---|
| `station.*` | Starts, configures and stops the modem and Pat |
| `patclient.*`, `websocket.*` | Everything that knows Pat's interface |
| `mainwindow.*` | The window, and the course of a session |
| `radiopanel.*`, `waterfall.*` | The strip along the bottom |
| `devices.*` | The serial ports and sound devices to choose from |
| `gateways.*`, `gatewaydialog.*` | Gateways, favorites, who answered, and who to call next |
| `gatewaymap.*`, `projection.h` | The map in Find a gateway |
| `propagation.*` | Whether a path is likely to work now |
| `mailfolders.*` | Folders that Pat does not list |
| `formsdialog.*` | Winlink forms |
| `livelog.*`, `redact.h` | Tools > Live log: the modem, Pat and the app, without passwords |
| `heard.*`, `signalreport.*` | Other stations on the frequency, and how well each end hears the other |
| `requestdialog.*`, `logdialog.*`, `photodialog.*` | Requests and position, the ICS-309 log, smaller photos |
| `composewindow.*`, `addressbook.*`, `settingsdialog.*` | The other windows |
| `test/` | Checks without a window: `-DBUILD_TESTING=ON`, then `ctest` |
| `style.qss` | Colors and sizes |

Levels, spectrum and channel state come from the modem's telemetry port, using
the reader in `gui/`. The dial frequency comes from its `--rigctl` port. Pat is
the only program on the host port, which takes one client.
