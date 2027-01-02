# Post73, the desktop app

Post73 runs on Windows and Linux. You can send and receive Winlink mail over
ARDOP from one window, with your folders, messages and reading pane above
the radio controls.

[Pat](https://getpat.io), by Martin Hebnes Pedersen LA5NTA and contributors,
handles Winlink mail. Pat comes with Post73, which sets it up and starts it
for you. You don't have to install Pat separately or learn how to use it.

If you build Post73 yourself, put these two programs beside its executable.

- `ardopb`, the modem, from this repository ([MODEM.md](../MODEM.md))
- `pat`, from <https://github.com/la5nta/pat>. Post73 uses Pat's HTTP interface.
  We built and tested Post73 with Pat 1.1.0.

Each time you start Post73, it picks free network ports and writes Pat's settings.

## Build

    make ardopb
    cmake -S desktop -B desktop/build -G Ninja -DCMAKE_BUILD_TYPE=Release
    cmake --build desktop/build
    cp "$(which pat)" desktop/build/
    ./desktop/build/post73

You'll need Qt 6.4 or later (`qt6-base-dev` and `qt6-svg-dev` on Debian and Ubuntu).
File > Print is available only if your Qt build includes PrintSupport.

## Installers

- Windows: Run `tools/build-desktop-windows.sh` on Linux to cross-build Post73
  with Qt from `tools/build-qt-windows.sh`. If you've installed `nsis`, the script
  also builds the installer. Choose Just me to install without admin rights.
  You need admin rights to install or remove a copy for everyone on this PC.
  Windows warns you about the installer you build because it's unsigned.
  When you push a `v*` tag, the release workflow builds, signs and publishes
  the Windows installer (`docs/signing.md`).
- Linux: `tools/build-linux-packages.sh` makes both downloads in a Debian 12
  container, for the kind of processor it runs on. `tools/check-linux-package.sh`
  tries one on a clean system.
  - `tools/package-desktop-deb.sh` makes the package for Debian, Ubuntu and
    Raspberry Pi OS, for the release it is built on and later ones.
  - `tools/package-appimage.sh` makes the AppImage, which carries its own Qt.

All take their version from `desktop/CMakeLists.txt`.

Only the release workflow makes a build that calls itself a release, such as 0.6.0 or
0.6.0-rc.1. It passes the name of the tag to CMake as `VERSION_NAME`. Every other build
says it's a development build and names its commit, such as 0.6.0-dev+1a2b3c4. You can see
which one you have in the title of the main window, in Help > About and at the top of a
saved log. The title of a finished release is just Post73.

## Radios

`settingsdialog.*` lists Thetis over TCI, Icom, Kenwood and Yaesu over CAT,
and other radios through flrig. `Settings::radioArgs()` converts your choices
to modem options. See `docs/thetis.md` and `docs/cat.md` for details.
The first time you open Post73, you enter these settings step by step.
Post73 then checks whether it can connect to your radio.

## Other modems

Post73 uses ARDOP during initial setup. After setup, open File > Settings > Modems.
Check each modem you want to use, and click its name to set it up. Each one keeps its
own settings, even while it's turned off.

To switch, click the button next to the radio's name in the radio panel, or use
Radio > Modem. Only the modems you've turned on are listed. You can't switch during a
session. If you switch just after one, Post73 waits up to 12 seconds so that your
station ID can go out first.

- Install [Mercury](https://github.com/Rhizomatica/mercury) separately. Post73 can
  start it with the sound devices you chose in Settings. Mercury's own window
  opens so you can see what it's doing. If you only have the console version,
  Post73 runs that in the background. Post73 closes Mercury when it exits, and
  opens it again if you close it, so minimize the window if it's in the way.
  Choose the sound devices in Post73, because it passes them to Mercury every
  time. Other changes you make in Mercury's window are saved in `mercury.ini` in
  Post73's data folder. You can also connect to a copy of Mercury that's already running.
- Install [Data2G](https://github.com/arodland/Data2G) separately and start it
  yourself before you connect. In its Radio settings, select the radio's sound
  devices and set Radio and Keyed by to None.
- Start VARA HF yourself before you connect. We haven't tested VARA HF with
  Post73 and don't support it.

These modems all use the VARA interface (`varahf` in Pat). Turn off PTT in the modem
because Post73 tunes and keys the radio through `ardopb --rig-only`. If you use
Thetis, route the audio through VAC. TCI doesn't carry audio in this setup.

Here's how the other modems differ from ARDOP.

- With Mercury, you can only connect to stations running a compatible version
  of Mercury.
  Find a gateway lists gateways registered with the service code `MERCURY`.
- With Data2G, you can only connect to stations that also use Data2G. It can't
  talk to VARA stations. No Winlink gateways use Data2G yet, so Find a gateway
  is empty. Choose Radio > Enter a station to call another station directly, and
  check "Deliver only when connected directly to this station" on the message.
- With Mercury, Post73 handles tuning (`Station::tune()`). It waits for Mercury
  to send its closing station ID before retuning. Pat would retune too soon.
- Mercury controls how often it calls and spends about two minutes per gateway.

### The waterfall with other modems

Post73 can show its waterfall while another modem has the radio. It starts a second copy of
`ardopb` with `--monitor`, which listens to the same sound device as the modem. That copy
can't play sound or key the radio.

- With Mercury or Dire Wolf started by Post73, you don't have to set anything.
- If you start the modem yourself, Post73 can't tell which sound device it uses. Choose the
  same "Sound from the radio" in File > Settings. With Thetis, that's the VAC device.
- The receive level works too. If Post73 starts Dire Wolf, the level still comes from
  Dire Wolf and changes with each packet.
- The level may drop to "Too quiet" while you transmit, because the radio mutes its audio.
- On Linux, only one program at a time can use a sound card directly, and Dire Wolf does.
  Post73 shows a waterfall with Dire Wolf only if you choose the computer's default sound
  device, which goes through PulseAudio or PipeWire.
- The waterfall covers 300 to 2700 Hz, so it shows only part of a 9600 baud packet signal.
- To turn it off, clear "Show a waterfall with modems other than ARDOP" on the Modems tab.

## Packet

Packet uses [Dire Wolf](https://github.com/wb2osz/direwolf), which you install
separately. On Debian, Ubuntu and Raspberry Pi OS, it's in the `direwolf` package. On
Windows, download the zip file from Dire Wolf's releases page and unzip it in your user
folder, Downloads or Program Files. If Post73 doesn't find it, click Find next to
Program in Settings.

1. Connect an FM radio to your computer with a sound interface.
2. In File > Settings > Modems, check Packet, click its name and pick the radio's sound
   devices.
3. Choose what keys the radio. VOX is for an interface that does it by itself, such as a
   SignaLink. Otherwise, choose RTS or DTR and the serial port. On Linux, you can also
   choose CM108 for a USB sound device with its own keying pin, such as a Digirig Lite.
4. Choose the speed. Most gateways use 1200 baud, which works through the radio's
   microphone and speaker connections. 9600 baud needs a radio with a data port.
5. Save, and switch to Packet.
6. Click Find a gateway and choose one. Post73 tells you which frequency to tune to.
   Tune the radio, then connect.

Post73 writes `direwolf.conf` in its data folder each time it starts Dire Wolf, so changes
you make in that file are lost. If you'd rather run Dire Wolf with your own settings,
choose "Already running" in Settings, and Post73 will connect to its AGW port.

Here's what else to know about packet.

- Post73 doesn't tune the radio. It only calls one gateway after another when they're on
  the same frequency.
- Dire Wolf keys the radio and waits for a clear channel, so `ardopb` doesn't run.
- Post73 can't connect through digipeaters, so you need to hear the gateway directly.
- Get Dire Wolf 1.8 or later if you can. Debian and Ubuntu may give you 1.7, which stalls
  for a minute in a second session with the same station. Post73 gets around that by
  starting Dire Wolf again after each session. It can't do that if you chose
  "Already running".
- Dire Wolf accepts connections from other computers on your network, and it doesn't have
  a setting to turn that off. Windows may ask whether to let it through the firewall.
  Post73 doesn't need that, so you can choose Cancel.
- On Windows, the receive level and Dire Wolf's lines in the live log can show up late.

## The radio panel

Drag the bar at the top of the radio panel to make it larger. The waterfall,
the frequency and the call status grow with it. Post73 remembers the height.

During a call, the panel shows who Post73 is calling in place of the gateway
list. When it's trying several gateways, you'll also see which one it's on,
how many are left, who's next and who didn't answer.

## Choosing gateways

Post73 calls the gateway you choose first. If it doesn't answer, Post73
automatically tries other gateways. By default, it stays on the same band,
searches within 1000 miles and makes up to 3 calls per gateway. You can
change these settings in File > Settings > Calling.

Post73 also moves on when a gateway answers but the link is lost before the
session finishes. With ARDOP, it doesn't wait for a poor link to die. The modem
hangs up when fewer than 128 bytes got through in the last 2
minutes and most data frames failed (`POORTIMEOUT` in
`docs/Host_Interface_Commands.md`). Mail that didn't get through stays in the
outbox for the next gateway. If you called a gateway by typing in its callsign,
Post73 hangs up but doesn't call anyone else.

Before a call, Post73 listens across about 2000 Hz for other stations. Set your
radio's receive filter to 2400 Hz or wider, even for a 500 Hz gateway. On some radios
a filter narrower than about 1600 Hz makes every channel look busy.

While Post73 is calling gateways in turn, press Skip this gateway (Ctrl+K) to go
straight to the next one. It works while Post73 is calling, while it waits for a
clear channel, and after a gateway answers. Skipping doesn't count against the
gateway the next time Post73 picks who to call.

In `gateways.cpp`, `gatewaysToTry()` sorts the remaining gateways in this order.

1. Favorites come first.
2. Post73 tries the original band first, then the other bands you checked,
   starting with the most promising one.
3. Within each band, Post73 ranks gateways by how likely you are to reach them.
   It uses the band, distance and position of the sun (`propagation.*`), along
   with past results from `gateways.json`.

Post73 skips gateways beyond your distance limit and those scheduled to be off
the air at this hour. Pat saves Winlink's list on disk but doesn't include the
hours in its API. Winlink doesn't specify a time zone. Post73 treats the hours
as UTC because they fit the schedules in the list.

You don't need an internet connection to rank gateways. The ranking doesn't
account for current band conditions, so don't use it as a propagation forecast.

If you use Radio > Enter a station, Post73 calls only the station you enter.

## The map

In Find a gateway, the same filters apply to the map and the list.
You can use the map offline because `worldmap.*` draws the outlines included
with Post73. The azimuthal equidistant projection preserves distances and
bearings from your station. Each dot represents one gateway. Click it to
select the most promising frequency for that gateway from the filtered list.
Location accuracy depends on the grid square. With four characters (for
example, FN31), the location can be off by 70 miles.

View > Gateway map opens the map in its own window (`mapwindow.*`), and you can keep it
on top of other windows. It shows each call live: an orange line while Post73 is calling,
a green line while you're connected, and then a check mark or a cross for how it went.
The marks stay until the next time you connect. If a station that calls you isn't on the
gateway list, the window says so, because Post73 doesn't know where it is.

The window shows the gateways on your radio's band, and it changes bands when your radio
does. If you pick a band yourself, or "All bands", it stays on your pick until you choose
"Radio's band" again. If Post73 loses the radio, the map stays on the last band. Until
Post73 knows the frequency, or when it's outside the ham bands, "Radio's band" shows every
band.

`map/world.bin` is made by `tools/build-map-data.py` from
[Natural Earth](https://www.naturalearthdata.com)'s 1:50 million data, which is in the
public domain.

## Mail over the internet

Choose Radio > Get mail over the internet to connect to Winlink's servers
through Pat over telnet. You don't need a radio or modem. To use a different
server, change `cms` in `settings.json`. As on the air, the connection isn't
encrypted. Pat uses your account password only to answer a challenge.

## Checking for updates

When Post73 starts, it asks <https://post73.fieldday.tools/api/v1/update> for the newest
version. If there is one, you can open its download page, wait until later or ignore that
version. Post73 doesn't mention an ignored version again at startup, but it does tell you about
the next one. If the check fails, you won't see a message, only a line in Tools > Live log.
Help > Check for updates always tells you how the check went, and shows a version you ignored.

Post73 sends its own version number with the request and nothing about you or your station.
It doesn't download or install updates by itself.

If you have a release candidate or a development build of 0.6.0, Post73 tells you when the
finished 0.6.0 is out. It doesn't tell you about newer release candidates.

The server answers with JSON. `summary` is optional plain text, and Post73 ignores fields it
doesn't know. The server only names finished releases, so `version` has only numbers and dots, and `url` has to start with `https`.

    {"version": "0.6.0",
     "url": "https://github.com/ckoval7/post73/releases/tag/v0.6.0",
     "summary": "One or two sentences about what's new."}

To test with another server, change `update_url` in `settings.json`.

## Station ID

Post73 sends your station ID when a session ends, and every 9 to 10 minutes
during a long one. We've checked the ID at the end of a session on the air. The
one during a long session has only been tested with simulated radios.

## Answering calls

Choose Radio > Answer calls from other stations to listen for your callsign
on the current frequency (`listen` in Pat's settings). Your radio will transmit
when a station calls, even if you haven't pressed Connect. Post73 starts with
this option off every time. Check the radio panel and status bar to see when
you're listening, who's connected and how the call went.

A caller gets the messages in the outbox that are addressed only to that caller.
A message with "Deliver only when connected directly" ticked goes no other way.

Pat reads its settings at startup. Turning this option on or off restarts Pat,
so you'll lose any form still open in your browser. If the modem restarts
during a call, Post73 also restarts Pat because Pat can't detect the restart.

## Forms

File > New form lists Winlink's standard forms, including ICS-213 and check-ins.
Post73 doesn't include the forms. Pat downloads them the first time you use
them. After that, you can use them offline. As in Winlink Express, you fill
out the form in your browser. Pat keeps the form data and prepares the message.
Once it's ready, `formsdialog.*` opens the message. You can't save a form as
a draft. If Pat restarts before you put the message in the outbox, you'll lose
the form.

When you receive a form, click Show the form to view it. If it has its own
reply form, you can choose that when you click Reply.

## Weather, bulletins and position

Tools > Request weather and bulletins writes a message to Saildocs (GRIB files) or
to Winlink's `INQUIRY` address (the catalog). Only a few catalog names are built in.
Asking for `LIST` gets the rest, and any name can be added. The answers come as mail.

When a GRIB file arrives, "Show the weather map" in the message opens it in a window of
its own (`weatherwindow.*`). You'll see a map with the wind, pressure and whatever else you
asked for, and a table with the forecast for your station. Click the map to see the forecast
for another place. You can still save the file and open it in another program. The map uses the
outlines that come with Post73, so you don't need the internet.

Tools > Open a weather file opens a GRIB file from your computer in the same window.

`grib.*` reads the files Saildocs sends: GRIB 1, on a latitude and longitude grid,
with simple packing. It doesn't read GRIB 2. It shows wind, pressure, rain, temperature,
clouds and wave height, and leaves out anything else in the file.

Tools > Send position report writes to `QTH`. You can give your grid square, or
your latitude and longitude if you want to be more exact. Post73 shows you the
position before you send it. Reports hold degrees and minutes, with four decimals.

Tools > Delete a position report lists the reports in your mail. Winlink deletes a
report when it gets the same one again, with the same date and time and the comment
`DELETE`, so Post73 copies those from the message you sent. If you've emptied that
message out of Deleted, Post73 can't delete the report for you.

## Folders

Post73 stores Deleted and your custom folders alongside Pat's four folders
in the mailbox. Pat can read and move messages in these folders, but it
doesn't list them in its interface or on its web page. Post73 lists them
using `mailfolders.*`.

## Not there yet

If you're coming from Winlink Express, Post73 doesn't yet support tactical
addresses, multiple callsigns, message receipts, packet through digipeaters,
PACTOR, radio-only mail, scheduled connections or spell checking.

## Files

Settings, drafts, the address book, gateway history and logs are in
`%LOCALAPPDATA%\post73` on Windows and `~/.local/share/post73` on
Linux. `modem.log` and `pat.log` there are the first places to look when
something goes wrong.

Post73 uses Pat's mailbox, so you can see your existing mail. The first time
you run Post73, it copies your callsign, grid square and password from Pat
without changing Pat's settings file. Post73 doesn't copy your schedule or
listeners. Unless you turn on automatic answering, you have to press Connect
to transmit.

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
| `patclient.*`, `websocket.*` | Pat's HTTP and WebSocket interfaces |
| `mainwindow.*` | The main window: menus, toolbar and status bar, and how the parts below work together |
| `mailview.*`, `mailreader.*` | The folders, the list of messages and the reading pane |
| `mailactions.*` | What you can do with messages and folders: write, reply, move, save, print |
| `session.*` | Calling gateways and answering stations |
| `sessionwords.*`, `sessionreport.*` | What the app says during a session, and how it went |
| `resultstrip.*`, `stationstatus.*` | The line under the toolbar that says how a session went, and the status bar |
| `radiopanel.*`, `waterfall.*` | The strip along the bottom |
| `devices.*` | The serial ports and sound devices to choose from |
| `gateways.*`, `gatewaydialog.*` | Gateways, favorites, who answered, and who to call next |
| `gatewaymap.*`, `projection.h` | The map itself |
| `mapwindow.*` | The map in its own window, with live calls |
| `worldmap.*` | The coasts and borders under both maps, with zoom and drag |
| `grib.*` | Reads weather files |
| `weathermap.*`, `weatherwindow.*` | The weather map, and its window with the forecast |
| `propagation.*` | Whether a path is likely to work now |
| `mailfolders.*` | Folders Pat doesn't list |
| `mailforms.*`, `formsdialog.*` | Winlink forms, requests and position reports |
| `livelog.*`, `redact.h` | Tools > Live log: the modem, Pat and the app, without passwords |
| `heard.*`, `signalreport.*` | Other stations on the frequency, and how well each end hears the other |
| `positions.*` | Reading coordinates, and the position reports in the mail |
| `requestdialog.*`, `logdialog.*`, `photodialog.*` | Requests and position, the ICS-309 log, smaller photos |
| `patprompts.*`, `promptdialog.*`, `about.*` | Pat's questions, such as which messages to download, and Help > About |
| `updates.*` | Checking for a newer version |
| `composewindow.*`, `addressbook.*`, `settingsdialog.*` | The other windows |
| `test/` | Checks that run without a screen: `-DBUILD_TESTING=ON`, then `QT_QPA_PLATFORM=offscreen ctest` |
| `style.qss` | Colors and sizes |

Levels, spectrum and channel state come from the modem's telemetry port, using
the reader in `gui/`. The dial frequency comes from its `--rigctl` port. Pat is
the only program on the host port, which takes one client.
