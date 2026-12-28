# SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
# SPDX-License-Identifier: MIT
"""A stand-in for Thetis's TCI server, and the ether between two of them.

Follows the server in Thetis v2.10.3.13 (TCIServer.cs and cmaster.cs): the
opening burst, the echo of each audio setting, receive audio in fixed packets,
and transmit audio requested with TX_CHRONO frames to keep a set amount queued. Like Thetis, it throws the queue away when told to unkey.

Two radios are joined: what one transmits, the other receives. Standard library
only.
"""
import array
import asyncio
import math
import base64
import hashlib
import random
import struct
import sys

RATE = 12000
TICK = 240                      # 20 ms
FLOAT32, RX_AUDIO, TX_AUDIO, TX_CHRONO = 3, 1, 2, 3
GUID = b"258EAFA5-E914-47DA-95CA-C5AB0DC85B11"


class Radio:
    def __init__(self, name, delay_ms=40, noise=0.001, seed=1):
        self.name, self.noise = name, noise
        self.rng = random.Random(seed)
        self.peer = None
        self.writer = None
        self.freq = 14105000
        self.power = True
        self.answer_chrono = True
        self.reset_client()
        # The transmit filters: audio leaves this long after it is consumed,
        # and whatever is still inside at unkey is never radiated.
        self.dsp = [0.0] * (RATE * delay_ms // 1000)
        # Counters the test asserts on.
        self.overs = 0
        self.cut_queue = 0      # loud samples still queued at unkey
        self.cut_dsp = 0        # loud samples still in the filters at unkey
        self.carrier, self.heard = False, 0
        self.gaps = 0           # queue ran dry between loud samples
        self.peak = 0.0
        self.ticks = self.key_tick = self.last_loud = 0

    def reset_client(self):
        self.audio_on = self.mox = False
        self.samples, self.channels, self.rate = 2048, 2, 48000
        self.buffering = 50
        self.queue, self.outstanding = [], 0
        self.rxbuf = []
        self.started = False
        self.dry = False

    # --- WebSocket ---------------------------------------------------------
    def frame(self, op, payload):
        n = len(payload)
        if n < 126:
            head = bytes([0x80 | op, n])
        elif n < 65536:
            head = bytes([0x80 | op, 126]) + struct.pack(">H", n)
        else:
            head = bytes([0x80 | op, 127]) + struct.pack(">Q", n)
        if self.writer:
            self.writer.write(head + payload)

    def text(self, s):
        self.frame(1, s.encode())

    def stream(self, kind, length, body=b""):
        self.frame(2, struct.pack("<8I", 0, self.rate, FLOAT32, 0, 0, length,
                                  kind, self.channels) + bytes(32) + body)

    async def client(self, reader, writer):
        req = await reader.readuntil(b"\r\n\r\n")
        key = [l.split(b":", 1)[1].strip() for l in req.split(b"\r\n")
               if l.lower().startswith(b"sec-websocket-key")][0]
        accept = base64.b64encode(hashlib.sha1(key + GUID).digest())
        writer.write(b"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
                     b"Connection: Upgrade\r\nSec-WebSocket-Accept: " + accept
                     + b"\r\n\r\n")
        self.reset_client()
        self.writer = writer
        for s in ("protocol:Thetis,2.0;", "device:MOCK;", "receive_only:false;",
                  "trx_count:2;", "modulation:0,DIGU;",
                  "trx:0,false;", "start;" if self.power else "stop;", "ready;"):
            self.text(s)
        self.frame(9, b"Thetis")
        try:
            while True:
                b0, b1 = await reader.readexactly(2)
                assert b1 & 0x80, "client frame is not masked"
                n = b1 & 0x7F
                if n == 126:
                    n, = struct.unpack(">h", await reader.readexactly(2))
                    assert n >= 0, "Thetis reads this length as signed"
                mask = await reader.readexactly(4)
                raw = await reader.readexactly(n)
                p = bytes(c ^ mask[i & 3] for i, c in enumerate(raw))
                op = b0 & 15
                if op == 8:
                    break
                if op == 1:
                    self.command(p.decode())
                elif op == 2:
                    self.binary(p)
        except (asyncio.IncompleteReadError, ConnectionError):
            pass
        self.writer = None
        writer.close()

    # --- TCI ---------------------------------------------------------------
    def command(self, s):
        name, _, rest = s.rstrip(";").partition(":")
        a = rest.split(",")
        if name == "audio_samplerate":
            self.rate = int(a[0])
        elif name == "audio_stream_channels":
            self.channels = int(a[0])
        elif name == "audio_stream_samples":
            self.samples = int(a[0])
        elif name == "tx_stream_audio_buffering":
            self.buffering = int(a[0])
        elif name == "audio_start":
            self.audio_on = True
        elif name == "audio_stop":
            self.audio_on = False
        elif name == "vfo":
            if len(a) == 3:
                self.freq = int(a[2])
            s = f"vfo:0,0,{self.freq};"
        elif name == "trx":
            on = a[1] == "true"
            assert a[2:] == ["tci"] or not self.audio_on, s
            self.tci_audio = a[2:] == ["tci"]
            if on and not self.mox:
                self.overs += 1
                self.key_tick = self.ticks
                self.started = self.dry = False
                self.dsp = [0.0] * len(self.dsp)
            if self.mox and not on:
                self.cut_queue += sum(abs(x) > 0.01 for x in self.queue)
                self.cut_dsp += sum(abs(x) > 0.01 for x in self.dsp)
            self.mox = on
            self.queue, self.outstanding = [], 0
        self.text(s)

    def binary(self, p):
        rx, rate, fmt, _, _, length, kind, ch = struct.unpack("<8I", p[:32])
        assert (rate, fmt, kind) == (RATE, FLOAT32, TX_AUDIO)
        v = array.array("f", p[64:])
        assert len(v) == length == self.samples * self.channels
        if self.mox:
            self.outstanding -= 1
            self.queue += v[::ch]
            self.peak = max(self.peak, max(map(abs, v)))

    def tick(self):
        """Advance 20 ms and return what is radiated."""
        out = [0.0] * TICK
        self.ticks += 1
        if self.mox:
            if self.answer_chrono:
                want = (self.buffering + 50) * RATE // 1000
                while len(self.queue) + self.outstanding * self.samples < want:
                    self.outstanding += 1
                    self.stream(TX_CHRONO, self.samples * self.channels)
            got, self.queue = self.queue[:TICK], self.queue[TICK:]
            if any(abs(x) > 0.01 for x in got):
                if self.started and self.dry:
                    self.gaps += 1
                    print(f"      gap: over {self.overs}, "
                          f"{(self.ticks - self.last_loud) * 20 - 20} ms, "
                          f"{(self.ticks - self.key_tick) * 20} ms after keying")
                self.last_loud = self.ticks
                self.started, self.dry = True, len(got) < TICK
            elif len(got) < TICK:
                self.dry = True
            line = self.dsp + got + [0.0] * (TICK - len(got))
            out, self.dsp = line[:TICK], line[TICK:]
        return out

    def hear(self, sig):
        if not (self.audio_on and self.power and self.writer):
            return
        if self.mox:
            sig = [0.0] * TICK
        if self.carrier:            # Somebody else, keying on and off.
            n = self.heard
            sig = [x + (0.1 * math.sin(2 * math.pi * 1500 * (n + i) / RATE)
                        if (n + i) % RATE < 0.6 * RATE else 0) for i, x in enumerate(sig)]
            self.heard += len(sig)
        g = self.rng.gauss
        self.rxbuf += [x + g(0, self.noise) for x in sig]
        while len(self.rxbuf) >= self.samples:
            pkt, self.rxbuf = self.rxbuf[:self.samples], self.rxbuf[self.samples:]
            if self.channels == 2:
                pkt = [x for x in pkt for _ in (0, 1)]
            self.stream(RX_AUDIO, len(pkt), array.array("f", pkt).tobytes())


async def ether(a, b):
    """Pace both radios in real time."""
    loop = asyncio.get_running_loop()
    t = loop.time()
    while True:
        # When this process is held up, let time slip. Catching up in a burst
        # would drain the queues faster than any radio does.
        t = max(t + TICK / RATE, loop.time())
        await asyncio.sleep(max(0, t - loop.time()))
        x, y = a.tick(), b.tick()
        a.hear(y)
        b.hear(x)


async def serve(a, b, port_a, port_b):
    await asyncio.start_server(a.client, "127.0.0.1", port_a)
    await asyncio.start_server(b.client, "127.0.0.1", port_b)
    asyncio.create_task(ether(a, b))


if __name__ == "__main__":
    async def main():
        ports = [int(x) for x in sys.argv[1:3]] or [50001, 50002]
        await serve(Radio("A"), Radio("B", seed=2), *ports)
        print("mock TCI servers on ports", *ports, flush=True)
        await asyncio.Event().wait()
    asyncio.run(main())
