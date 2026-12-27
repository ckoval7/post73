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

## Tuning

While the modem is transmitting it refuses to retune, and reports the last known
frequency.
