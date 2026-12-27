# Using ardopb with Thetis

`ardopb --tci` takes receive audio, transmit audio, keying and frequency control
from Thetis over one TCI connection. It needs no virtual audio cable, no CAT
port and no Hamlib.

It was written against the TCI server in Thetis v2.10.3.13. Sound, keying and tuning
have been used with a real radio on Windows, and `make test-tci` tests it against a
simulation.

## In Thetis

1. **Setup > Serial/Network/Midi CAT > Network**: tick **TCI Server Running**.
   The default address, `127.0.0.1:50001`, is the one ardopb uses.
2. **Setup > General > Options > Options-2 > Time Out Timers**: tick **MOX** and
   set a limit, for example 60 seconds. ardopb unkeys the radio when it stops,
   but Thetis does not unkey by itself if a TCI program crashes.
3. On the main window, choose **DIGU** and a filter from 0 to 3000 Hz or wider.
   Turn off noise reduction, automatic notch, compression and the TX equaliser.
4. Start with low drive, into a dummy load.

## Start the modem

    ardopb MYCALL --tci --host 8515 --rigctl 4532

| Option | Meaning |
|---|---|
| `--tci [HOST:PORT]` | Where the TCI server is, if not `127.0.0.1:50001` |
| `--rigctl PORT` | Lets Pat set the frequency through the modem |
| `--tci-tail MS` | How long to stay keyed after the last sample (default 80) |
| `--drive PERCENT` | Transmit audio level, 1 to 100 (default 100) |
| `--log DIR` | Record each session, for working out what went wrong |

If the other station keeps asking for repeats although it hears you well, the
end of each transmission may be cut off: try `--tci-tail 150`. If you miss the
start of its replies, try a smaller value.

To tune and key Thetis for a different modem, use `ardopb MYCALL --rig-only --tci
--rigctl 4532`. That modem's sound goes through VAC, not TCI. See
[cat.md](cat.md#tuning-and-keying-for-another-modem).

## In Pat

Run `pat configure` and change these entries, leaving the others alone:

    "hamlib_rigs": {
      "thetis": {"address": "127.0.0.1:4532", "network": "tcp"}
    },
    "ardop": {
      "addr": "127.0.0.1:8515",
      "rig": "thetis",
      "ptt_ctrl": false
    }

`ptt_ctrl` stays false because the modem keys the radio itself.
