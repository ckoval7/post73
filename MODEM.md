# ardopb, the modem in Post73

> This page comes from [ardopb](https://github.com/rfb/ardopb) by Ryan Barber, the
> modem that [Post73](README.md) is built on, with changes for what differs here. Ryan's own
> introduction is in [that repository](https://github.com/rfb/ardopb#readme).

A rebuilt implementation of **ARDOP** — the Amateur Radio Digital Open Protocol,
which carries digital data as audio over an HF radio channel. `ardopb` is a hard
fork of [`ardopcf`](https://github.com/pflarue/ardop), re-architected around a
pure, testable core with the device I/O pushed to the edges.

It is **wire-compatible** with the existing ARDOP ecosystem: it interoperates
over the air with `ARDOP_Win`/`ardopc`/`ardopcf` per the 2017 specification, and
it speaks the same TCP host protocol, so host programs (Pat, WoAD, …) work
unchanged.

```
make                 # builds ardopb
./ardopb N0CALL --audio --host 8515
```

This page is about the modem. For the app you open to read and send mail, see the
[README](README.md).

## Why this fork exists

`ardopcf` is a working, actively maintained modem, but it descends from a
VB→C translation (`ARDOP_Win` → G8BPQ's `ardopc` → `ardopcf`) and the lineage
shows: the program is organised as one flat namespace of ~350 mutable globals
rather than as modules with interfaces. Two concrete consequences motivated the
rebuild:

- **Hardware-dependent behaviour.** Protocol timing was derived from a wall
  clock while the audio device is the real clock, so sound-card quirks could
  make the program refuse to start or degrade on air (the `FixTiming`/`-A`,
  `SlowCPU` machinery).
- **Untestability.** The only unit-tested code was the handful of leaf modules
  that owned no global state. Nothing touching protocol, DSP, or I/O was
  separable enough to test.

The rebuild treats those as architectural problems and fixes them by
construction. It began as a written analysis of the inherited code
([`analysis/`](analysis/)) — separating the *normative* protocol (what must be
preserved bit-for-bit to stay interoperable) from *implementation accident* —
and proceeded module by module, each new piece proven equivalent to the original
before the original was retired.

## Architecture

A **sans-I/O** design: the modem and protocol are a pure library that opens no
device, reads no clock of its own, binds no socket, and never blocks. All state
lives in caller-owned structs. Dependencies point one way.

```
  Post73, or any host program                       TCP host-protocol clients
    |  (host protocol over TCP)
  shell/    runtime . driver loop . host iface
    |        . miniaudio / TCI / null backends
  core/     codec -> modem -> link                  pure: no I/O, no clock,
             (frames/RS/CRC) (mod/demod) (ARQ/FEC)   no allocation, no globals
```

- **One clock: the sample counter.** Time enters the core as an elapsed audio
  sample count. This removes the wall-clock/sample-count conflation — the entire
  `FixTiming`/drift class of bugs is gone rather than detected.
- **No blocking transmit.** TX is "produce N samples on demand", so transmission
  completion is *observed* (the modulator drains) rather than *predicted* (a
  nominal duration), which also removes the TX-inside-TX reentrancy the old tree
  had.
- **Mechanically enforced.** `make check-pure` proves the core has no mutable
  globals and no allocation; `make check-standalone` proves it links with only
  `libm`; everything builds at `-Wall -Wextra -Werror -Wconversion` and more.

See [`analysis/06-target-architecture.md`](analysis/06-target-architecture.md)
and [`core/README.md`](core/README.md) for the full rationale and the rules the
core is held to.

## The tree

| Path | What |
|---|---|
| [`core/`](core/) | The pure modem + protocol library: `codec` (frame table, Reed–Solomon, CRC, callsign/grid coding), `modem` (modulator, demodulator, sync, busy detector, FFT), `link` (the ARQ/FEC state machine). No I/O, no globals. |
| [`shell/`](shell/) | The impure program around the core: the sans-I/O `runtime`, the single-clocked driver `loop`, the TCP host interface, the portable socket/system layer (`net`, `sys`), and the platform layer — miniaudio, keying, device enumeration. See [`shell/README.md`](shell/README.md). |
| [`desktop/`](desktop/) | Post73 itself, which runs the modem and Pat. See [`desktop/README.md`](desktop/README.md). |
| [`gui/`](gui/) | The part of ardopb's own window that Post73 uses: the reader for the modem's telemetry. |
| [`test/`](test/) | In-process tests (`test/core`) and the frozen golden-vector corpus (`test/golden`). |
| [`tools/`](tools/) | `loopback.sh` — a virtual-audio-cable harness for running two stations against each other with no radio, `ardop_pcap_dump.c` — prints a session saved with `--capture` (`make pcap-dump`), and the scripts that build Post73's downloads. |
| [`third_party/`](third_party/) | Vendored dependencies, pinned by version and checksum. Currently miniaudio. |
| [`analysis/`](analysis/) | The written architecture review and rebuild design — *how we got here*. |
| [`docs/refs/`](docs/refs/) | The ARDOP specification and host-interface reference PDFs. |

## Building and running

Requirements (Debian/Ubuntu):

```
sudo apt install build-essential                     # ardopb
sudo apt install libcmocka-dev                        # to run the tests
```

`make` builds `ardopb`. The modem is a long-running process that
owns the sound card and exposes the TCP host interface:

```
ardopb MYCALL [--listen] [--host PORT] [--telemetry [PORT]]
       [--null [SECONDS] | --audio [CAPTURE PLAYBACK]]
       [--audio-backend NAME] [--ptt SPEC] [--list-devices]
```

### Which build am I running?

`ardopb` prints its build identifier and exits:

```
$ ardopb --version
ardopb 56a7de4-dirty (2026-08-04)
```

**The build.** `git describe --tags --always --dirty --match 'v*'` at build
time. Without a release tag the value is the
abbreviated commit, which is enough to find the source. When a `v*` tag exists the value becomes `v0.4-12-g4e85005`:
twelve commits after `v0.4`. A `-dirty` suffix means the source had local
changes, so the build cannot be reproduced from any commit. A build with no git
repository, such as one from a release tarball, reports `unknown` and relies on
the date.

`--match 'v*'` is deliberate. The tags `1.0.4.1.3` and `2.0.3.2.1` are inherited
`ardopcf` releases, so they don't describe a build of this software.

The host command `VERSION` reports the same value, as
`VERSION ardopb_56a7de4-dirty`. There is one identity, not two: the string a
host program records is the string that finds the source.

It used to say `ardopcf_1.0.4.1.3-b` — another program's name and another
program's release number. That was kept to protect host programs that might
match on the name. The protection was never tested and is not needed: Pat and
Winlink already meet `ARDOP_Win`, `ardopc` and `ardopcf`, which report different
names and different numbers, so a client that accepted only one string would
already fail against most of the ecosystem.

### Keying

| Spec | Method |
|---|---|
| `none`, `vox` | Nothing. Always available. |
| `rts:DEV`, `dtr:DEV` | Assert a serial control line. |
| `civ:DEV[@ADDR]` | Icom CI-V, **and every Xiegu**, which emulates it. |
| `kenwood:DEV`, `yaesu:DEV` | The radio's own CAT command. |
| `cm108[:PATH\|auto][+N]` | C-Media GPIO over raw HID (DigiRig Lite and similar). |
| `flrig[:HOST:PORT]` | To a running flrig, for any radio it supports. Also tunes. |
| `rigctld:HOST:PORT` | To a running rigctld. |

The right method is a property of the radio, and picking the wrong one fails
silently: a Xiegu or an Icom keys by CAT command and ignores RTS entirely, while
a DigiRig Mobile keys by RTS and a DigiRig Lite by CM108 GPIO. All three look
identically connected and only one of them transmits.

**Only some of the keying methods have met real hardware.**
[`analysis/20`](analysis/20-field-results.md) has the results so far.

CM108 on Linux needs a udev rule; the diagnostic prints it, and it is also in
[`shell/README.md`](shell/README.md).

### Sound cards

`--audio` is the sound card, on every platform: one backend (miniaudio) over
WASAPI, CoreAudio, AAudio, ALSA, PulseAudio and JACK. `--list-devices` prints
what is available with the id to select it by.

There is deliberately no second Linux audio path. A dedicated ALSA backend
existed and was removed: two implementations meant two versions of the
transmit-tail drain and a class of bug that reproduces on one and not the
other, and only one of them was covered by the tests. It also cost more than
it saved — miniaudio opens ALSA, PulseAudio and JACK with `dlopen`, so
`ardopb` no longer links `libasound` at all and no longer needs
`libasound2-dev` to build. Where the choice matters, `--audio-backend alsa`
pins it and bypasses the sound server.

`--ptt` takes `none` (VOX), `rts:DEVICE`, `dtr:DEVICE`, or
`rigctld:HOST:PORT` — the last keying through a running `rigctld` over TCP
rather than by linking hamlib.

**Any sound-card rate works**, 44100 Hz included, and the input and output may run at
different ones. The modem runs at 12000 Hz and converts at a ratio fixed when the device
opens, so its timing follows the sound card exactly. See
[`shell/resample.h`](shell/resample.h).

Under WSL (WSLg) the Windows audio devices appear through WSLg's PulseAudio
server and need no extra configuration — `--audio` finds them, and
`--list-devices` names them.

### Prebuilt binaries

Post73's installers include the modem. For the modem on its own, build it yourself or
see [ardopb's releases](https://github.com/rfb/ardopb/releases). Those don't have the
changes made here: the Thetis connection, tuning over CAT and flrig, and the fixes to
sessions.

We removed ardopb's own programs from this repository, because Post73 doesn't use them.
That's `ardop-station`, `ardop-spine`, `ardop-cat` and `ardop-chat`. You can still get
them from [ardopb](https://github.com/rfb/ardopb).

### Windows

`ardopb.exe` is a statically linked single file. Start with `ardopb.exe --list-devices`, then

```
ardopb.exe MYCALL --audio --ptt rts:COM3 --host 8515 --telemetry
```

COM ports above COM9 work as written — the `\\.\` prefix is applied for you.

To build it yourself, use an [MSYS2](https://www.msys2.org/) **MINGW64** shell
(the package list is in [`.github/workflows/test.yml`](.github/workflows/test.yml))
and run `make`. Binaries get a `.exe` suffix. `check-pure`, `check-headers` and
`check-standalone` read ELF with `objdump`/`nm` and are Linux-hosted; they
refuse to run there rather than passing vacuously, because they prove properties
of source both platforms share and are run once on the Linux CI job.

## Testing without a radio

`tools/loopback.sh` creates a pair of virtual audio cables (PulseAudio/PipeWire
null sinks) so two `ardopb` instances can talk over real audio on one machine:

```
tools/loopback.sh check     # confirm the virtual cable carries audio
tools/loopback.sh demo      # run a full ARQ connect + data exchange
```

## Verification and guarantees

Every core module was proven equivalent to the inherited implementation before
that implementation was removed. The reference code is gone now, so the ongoing
regression net is:

- **`make test-core`** — in-process protocol/integration tests (two stations
  through the real modem, the runtime, the host command surface).
- **`make golden-shell` / `golden-resample` / `golden-tx`** — the frozen golden
  corpus: real recorded ARDOP audio is decoded through the whole receiver, also as
  sound cards at other rates would deliver it, and checked against a manifest, and
  the modulator's transmit audio is verified **bit-for-bit** (SHA-256) against the corpus for every data mode.
- **`make check-pure` / `check-headers` / `check-standalone`** — the mechanical
  guarantees on the core.
- **`make test-ring-tsan`** — the audio ring's lock-free ordering, under
  ThreadSanitizer. Linux-hosted for the same reason `check-pure` is: the ring is
  portable C11 with no platform code, so proving the ordering once proves it for
  the Windows build too.

The `test` workflow, started by hand, runs the whole sweep on Linux and, apart from the ELF- and sanitizer-based
checks, on Windows as well. `golden-tx` passing on both is the strongest single
statement in the pipeline: the modulator emits byte-identical on-air audio
compiled by a different toolchain on a different operating system.

See [`test/golden/README.md`](test/golden/README.md) for what the corpus asserts
and how strongly.

## Weak signals

The receiver has two parts. The original one, ported from ardopcf, always goes
first, and what it hears is used as it is. When it misses something, a second one
tries:

- **Finding the frame** (`core/modem/acquire.c`). In a session, or while calling, it
  looks at the leader, the sync symbol and the frame type all together, where the
  original has to find each of them separately. It only looks for our own session's
  frames, and only for the kind that can come next: answers while we're sending, data
  while we're receiving.
- **Reading the data** (`core/modem/softdecode.c`). It keeps track of how sure it is of
  each symbol, follows the fading along the frame, and uses that to point the
  Reed-Solomon decoder at the doubtful bytes. When a frame is repeated, it adds up what
  every copy says.

Nothing that goes over the air has changed, so the station at the other end doesn't
need to run Post73 for this to help. It only helps with what we hear, though. The other
station still hears us as well as it did before.

A receiver that tries harder can also hear things that aren't there, and in a session
that costs data. So a frame type counts only if it's well ahead of every other type it
could be, and if no other session's id fits clearly better. Decoded data has to be close
to what was heard as well as pass its CRC. `test/core/test_weak.c` checks all of this.
The gains have been measured on simulated paths only.

To see which receiver found and read each frame, start the modem with `--trace`, or turn
on "Write a debug log for troubleshooting" in Post73's settings.

## Status

Interoperable ARQ and FEC sessions, the full host command + data interface, and
the modulator/demodulator for every 2017-spec data mode are working and covered.
Memory ARQ combining is in, and sessions with Winlink gateways have worked on the
air. [Post73's README](README.md#what-has-been-tested) says what has been tested.

The tests are not run on every push here. macOS and Android are reachable through the
same miniaudio backend but are not built or tested.

## Provenance and license

Forked from [`pflarue/ardop`](https://github.com/pflarue/ardop) (`ardopcf`),
itself descended from John Wiseman's `ardopc` and Rick Muething's `ARDOP_Win`.
MIT licensed — see [`LICENSE`](LICENSE); copyright © 2014–2024 Rick Muething,
John Wiseman and Peter LaRue; 2026 Ryan Barber and contributors.

> **On AI assistance.** This rebuild was carried out with substantial AI
> assistance. That is a deliberate divergence from upstream `ardopcf`, whose
> maintainer asks that AI-assisted contributions receive line-by-line human
> review before submission and does not use such tools directly. This fork is an
> independent line of development and is **not** intended as a stream of pull
> requests back to `pflarue/ardop`; the normative protocol behaviour is
> preserved (and checked against the golden corpus) precisely so that the two can
> still talk to each other on the air.
