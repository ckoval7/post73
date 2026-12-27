# Using ardopb with a sound card and CAT

For a radio connected by USB or a sound card interface, `ardopb` uses the sound
card for audio and the radio's own CAT commands to key and tune it. It needs no
Hamlib.

It has been tested against simulated radios (`make test-cat`), on Linux only. It
has not yet been run with a real one.

## Icom IC-7300 and IC-7300MK2

    ardopb MYCALL --audio CAPTURE PLAYBACK --ptt civ:COM5:115200 --host 8515 --rigctl 4532

1. `ardopb --list-devices` shows the names to use for `--audio`. The radio is
   usually called "USB Audio CODEC".
2. Give the speed the radio's CI-V USB port is set to. Without one, 19200 is
   used.
3. The CI-V address is found by asking. If that fails, add it: `@94` for an
   IC-7300, `@b6` for an IC-7300MK2, as in `civ:COM5:115200@b6`.

When Pat tunes the radio through `--rigctl`, the modem also selects USB with data
mode (USB-D), because in plain USB the radio transmits its microphone.

## Kenwood and Yaesu

Use `--ptt kenwood:COM5:9600` or `--ptt yaesu:COM5:38400`. Set the radio to its
data mode by hand.

## Any other radio, through flrig

flrig controls many more radios than `ardopb` does. Set the radio up there first,
leave flrig running, and use:

    ardopb MYCALL --audio CAPTURE PLAYBACK --ptt flrig --host 8515 --rigctl 4532

- In flrig's transceiver setup, choose how it keys the radio (PTT via CAT, RTS or
  DTR). If none is chosen, flrig accepts the modem's command and the radio does
  not transmit. The modem cannot tell.
- flrig on another computer or port is `--ptt flrig:HOST:PORT`. The default is
  127.0.0.1:12345.
- When Pat tunes the radio, the modem also selects its USB data mode if flrig
  lists one under a name the modem knows, such as USB-D, DATA-U or PKT-U.
  Otherwise, set it by hand.
- If flrig is closed or loses the radio, the modem reports a keying fault instead
  of transmitting into nothing.

This has been tested with flrig 2.0.04 on Linux, itself driving a simulated
IC-7300.

## Tuning and keying for another modem

With `--rig-only`, ardopb opens no sound device and runs no modem. It only tunes
and keys the radio for another program, which connects to the `--rigctl` port as
it would to Hamlib's `rigctld`:

    ardopb MYCALL --rig-only --ptt civ:COM5:115200 --rigctl 4532

It works with every `--ptt` type above that can tune, and with `--tci`. It unkeys
the radio when that program disconnects, when ardopb stops, and after 60 seconds.

## Tuning

While the modem is transmitting it refuses to retune, and reports the last known
frequency.
