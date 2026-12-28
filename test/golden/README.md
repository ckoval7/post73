# Golden vectors

A frozen record of what ardopcf's modulator sends and what its demodulator makes of
recordings. Checking against it shows that a change to the modem still sends and
receives what other ARDOP stations expect.

```sh
make golden-shell      # decode the recordings through the whole receiver
make golden-resample   # the same, as sound cards at other rates deliver them
make golden-tx         # check that the transmit audio is the same, bit for bit
```

They need only `python3` and take a few seconds. You don't need a sound card.

| | |
|---|---|
| `manifest.json` | The cases: the frame, the hash of its transmit audio, and what it decodes to. |
| `audio/*.wav.gz` | Recordings of some of the cases, with noise added to a few, and of real contacts. |
| `test_golden_core.py` | Checks the receiver against the recordings. |
| `test_golden_tx.py` | Checks the transmit audio against the hashes. |
| `ardop_golden.py` | Reads and writes the recordings and the manifest, for the scripts. |
| `add_field_case.py` | Adds a recording of a real contact. |

The manifest came from ardopcf, and nothing here can make it again. The only thing
that writes to it is `add_field_case.py`, which adds to it.

## What is checked

**Receiving.** A frame type or payload that differs from the manifest is always a
failure. So is hearing nothing, except in recordings that are so noisy (below 15 dB)
that ardopcf couldn't be relied on to decode them either. Quality scores are shown if
they differ, but don't fail the check, because they are only an estimate.

With `golden-resample`, the 44.1 and 48 kHz runs also add a strong tone outside the
passband. A resampler that didn't filter it out would fold it into the middle of the
signal.

**Transmitting.** The audio of all 108 data cases must match exactly: every data mode,
even and odd, full, 80% full and 10% full. The control frames have hashes too, but
nothing checks them yet, because the modem has no way to make one by itself.

It has to match exactly because decoding alone doesn't show enough. When the modulator
was changed on purpose from `Sample * DriveLevel / 100` to `Sample / 100 * DriveLevel`,
every hash changed and every frame still decoded, but with more errors to correct.

## Recordings of real contacts

A case with `"kind": "field"` is a slice of a real `ardopb --record` or `--log`
recording. Nobody knows what the other station meant to send, so what is frozen is
what this modem decoded. Check the payload against that session's `capture.pcap` (with
`ardop-pcap-dump`) before you trust a new one.

```sh
make test/golden/core_decode_wav
CORE_DECODE_DEBUG=1 ./core_decode_wav session.wav    # shows where the frames are
./add_field_case.py --wav session.wav --start N --end N \
                    --id field/SLUG --source "one-line provenance"
```

Leave a few thousand samples on either side of the frame. The slice must hold exactly
one.

The field cases so far, all from real ARQ exchanges
([20](../../analysis/20-field-results.md)) with a DigiRig Mobile + Icom
IC-746PRO — genuine weak-signal, real-radio, cross-implementation audio,
which is exactly the gap the "no real channels" / "self-consistency, not
interoperability" notes below describe:

- `field/va7dep-rms-trimode-banner`, `field/va7dep-b2f-proposal` — the two
  B2F data frames from a complete VA7DEP exchange at ~-10 dB S/N,
  `4PSK.500.100`.
- `field/w7owo-4psk-200-100-banner` — a W7OWO exchange at ~+2 dB S/N, the
  first field coverage of the 200 Hz bandwidth.
- `field/w7owo-8psk-500-100-o`, `field/w7owo-8psk-500-100-e` — same W7OWO
  session, both parities of `8PSK.500.100` (the densest constellation with
  field coverage so far) at near-max 216-byte payloads, +3 dB and -2 dB S/N
  respectively -- the latter the weakest signal in that session's successful
  decodes.

## What this does not cover

- **Sessions.** Nothing here connects, ACKs, turns the link over or times out. That is
  in `test/core` and `make test-tci`.
- **Real channels**, apart from the five recordings of real contacts. The noise in the
  others is plain white noise, with no fading, multipath or frequency offset.
- **Other programs.** The rest was made by ardopcf, so it shows that this modem matches
  ardopcf.

## Findings from building it

Two things fell out of generating the corpus that are worth recording.

**The 8-carrier modes have far less margin than their FEC budget suggests.** On
a clean, noise-free, hardware-free signal:

| Frame type | Carriers | RS corrections used | Quality |
|---|---|---|---|
| `4FSK.200.50S.E` | 1 | 0 / 2 | 100 |
| `4PSK.200.100.E` | 1 | 0 / 16 | 85 |
| `16QAM.200.100.E` | 1 | 0 / 32 | 97 |
| `8PSK.2000.100.E` | 8 | 26 / 144 | 68 |
| `16QAM.2000.100.E` | 8 | 105–127 / 256 | 56 |

The widest, densest mode consumes roughly half its error-correction capacity
before any channel impairment exists at all, and the effect scales with carrier
count and constellation density — consistent with inter-carrier interference in
the modulator/demodulator pair. It is not a level or quantisation artifact: the
figures are unchanged across drive levels 10–100.

**The two demodulators disagree at usable signal levels.**
`16QAM.2000.100.E` at 20 dB SNR fails on the standard demodulator and succeeds
on the experimental SDFT one. Both outcomes are frozen in the corpus.

Neither is a defect this corpus was looking for; both are the kind of thing a
frozen baseline exists to make visible.
