# SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
# SPDX-License-Identifier: MIT
"""End-to-end test of `ardopb --tci` against two mock Thetis servers.

usage: run.py [path to ardopb]     (`make test-tci` runs it)
"""
import asyncio
import os
import random
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from thetis_mock import Radio, serve

ARDOPB = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "./ardopb")
BASE = int(os.environ.get("BASE", 27310))   # below the ephemeral range, so no client socket takes one


def check(ok, what):
    print(("ok    " if ok else "FAIL  ") + what, flush=True)
    if not ok:
        check.failed += 1


check.failed = 0


class Modem:
    """One ardopb and the host program attached to it."""

    async def start(self, call, tci, host, *extra):
        self.call, self.rx, self.connected, self.err = call, b"", False, b""
        self.lines = []
        self.proc = await asyncio.create_subprocess_exec(
            ARDOPB, call, "--tci", f"127.0.0.1:{tci}", "--host", str(host),
            *extra, stderr=asyncio.subprocess.PIPE)
        asyncio.create_task(self._stderr())
        for _ in range(100):
            try:
                self.cr, self.cw = await asyncio.open_connection("127.0.0.1", host)
                self.dr, self.dw = await asyncio.open_connection("127.0.0.1", host + 1)
                break
            except OSError:
                await asyncio.sleep(0.05)
        else:
            sys.exit(f"{call} did not start: {self.err.decode()}")
        asyncio.create_task(self._cmd())
        asyncio.create_task(self._data())
        for c in ("INITIALIZE", f"MYCALL {call}", "PROTOCOLMODE ARQ",
                  "ARQTIMEOUT 60", "ARQBW 500MAX"):
            self.cmd(c)
        return self

    async def _stderr(self):
        while x := await self.proc.stderr.read(4096):
            self.err += x

    async def _cmd(self):
        while True:
            try:
                l = (await self.cr.readuntil(b"\r")).decode("latin-1").strip()
            except (asyncio.IncompleteReadError, ConnectionError):
                return
            self.lines.append(l)
            if l.startswith("CONNECTED"):
                self.connected = True
            if l.startswith("DISCONNECTED"):
                self.connected = False

    async def _data(self):
        while True:
            try:
                n, = struct.unpack(">H", await self.dr.readexactly(2))
                f = await self.dr.readexactly(n)
            except (asyncio.IncompleteReadError, ConnectionError):
                return
            if f[:3] == b"ARQ":
                self.rx += f[3:]

    def cmd(self, s):
        self.cw.write(s.encode() + b"\r")

    def send(self, p):
        self.dw.write(struct.pack(">H", len(p)) + p)

    async def stop(self):
        if self.proc.returncode is None:
            self.proc.terminate()
        return await asyncio.wait_for(self.proc.wait(), 10)


async def until(f, t):
    end = time.monotonic() + t
    while time.monotonic() < end:
        if f():
            return True
        await asyncio.sleep(0.05)
    return False


async def rig(port, *lines):
    r, w = await asyncio.open_connection("127.0.0.1", port)
    out = []
    for l in lines:
        w.write(l.encode() + b"\n")
        out.append((await asyncio.wait_for(r.readline(), 2)).decode().strip())
    w.close()
    return out


async def session():
    ra, rb = Radio("A"), Radio("B", seed=2)
    await serve(ra, rb, BASE, BASE + 1)
    a = await Modem().start("N0AAA", BASE, BASE + 10, "--rigctl", str(BASE + 19))
    b = await Modem().start("N0BBB", BASE + 1, BASE + 14)

    got = await rig(BASE + 19, "\\get_freq", "\\set_freq 7103500", "\\get_freq",
                    "t", "\\set_ptt 1")
    check(got == ["14105000", "RPRT 0", "7103500", "0", "RPRT -11"],
          f"rigctl answers {got}")
    check(await until(lambda: ra.freq == 7103500, 2), "the radio was retuned")

    b.cmd("LISTEN TRUE")
    n = 200
    p1, p2 = random.Random(1).randbytes(n), random.Random(2).randbytes(n)
    a.send(p1)
    await asyncio.sleep(0.3)
    a.cmd("ARQCALL N0BBB 5")
    check(await until(lambda: a.connected and b.connected, 40), "connected")
    await until(lambda: len(b.rx) >= n, 90)
    check(b.rx == p1, f"A to B: {len(b.rx)} of {n} bytes, exact")
    b.send(p2)
    await until(lambda: len(a.rx) >= n, 90)
    check(a.rx == p2, f"B to A: {len(a.rx)} of {n} bytes, exact")

    for r in (ra, rb):
        check(r.cut_queue == 0 and r.cut_dsp == 0,
              f"radio {r.name}: no transmission cut short in {r.overs} overs "
              f"({r.cut_queue} queued, {r.cut_dsp} in filters)")
        check(r.gaps == 0, f"radio {r.name}: no gaps in transmit audio ({r.gaps})")

    # Hosts tune back as soon as a session ends. The closing ID comes first.
    a.cmd("DISCONNECT")
    check(await until(lambda: not a.connected, 30), "disconnected")
    check(await until(lambda: ra.mox, 5), "the closing ID follows")
    got = await rig(BASE + 19, "\\set_freq 14105000")
    check(got == ["RPRT 0"] and ra.mox and ra.freq == 7103500, "tuning waits for the ID")
    check(await until(lambda: ra.freq == 14105000, 10) and not ra.mox,
          "the radio is unkeyed and tuned after the ID")

    # Leaving in the middle of a transmission must not leave the radio keyed.
    a.cmd("SENDID")
    if await until(lambda: ra.mox, 20):
        check(await a.stop() == 0 and not ra.mox, "stopping unkeys the radio")
    else:
        check(False, "expected another transmission")
    await b.stop()


async def unanswered():
    """A call nobody answers ends by itself, and the host is told."""
    ra, rb = Radio("A"), Radio("B")
    await serve(ra, rb, BASE + 6, BASE + 7)
    a = await Modem().start("N0AAA", BASE + 6, BASE + 28)
    a.cmd("ARQCALL N0BBB 3")
    check(await until(lambda: "NEWSTATE DISC" in a.lines, 30),
          "an unanswered call ends")
    await asyncio.sleep(4)
    check(ra.overs == 3 and "STATUS CONNECT TO N0BBB FAILED!" in a.lines
          and not ra.mox, f"after {ra.overs} calls of 3, and says so")
    check(ra.peak > 0.7, f"at full level (peak {ra.peak:.2f})")
    await a.stop()


async def busy_channel():
    """The host is told, because Pat waits for a clear channel only if it is."""
    ra, rb = Radio("A"), Radio("B")
    await serve(ra, rb, BASE + 8, BASE + 9)
    a = await Modem().start("N0AAA", BASE + 8, BASE + 32)
    await asyncio.sleep(2)
    ra.carrier = True
    check(await until(lambda: "BUSY TRUE" in a.lines, 8), "a busy channel is reported")
    ra.carrier = False
    check(await until(lambda: a.lines and "BUSY FALSE" in a.lines, 15), "and that it is clear again")
    await a.stop()


async def silent_radio():
    """A radio that keys but never asks for audio has to be unkeyed."""
    ra, rb = Radio("A"), Radio("B")
    ra.answer_chrono = False
    await serve(ra, rb, BASE + 2, BASE + 3)
    a = await Modem().start("N0AAA", BASE + 2, BASE + 20)
    a.cmd("SENDID")
    check(await until(lambda: ra.mox, 5), "keyed")
    check(await until(lambda: a.proc.returncode is not None, 12), "gave up")
    check(not ra.mox, "and unkeyed")
    await a.stop()


async def power_off():
    """Starting before the radio is switched on is not an error."""
    ra, rb = Radio("A"), Radio("B")
    ra.power = False
    await serve(ra, rb, BASE + 4, BASE + 5)
    a = await Modem().start("N0AAA", BASE + 4, BASE + 24)
    await asyncio.sleep(3.6)
    check(a.proc.returncode is None and b"no receive audio" in a.err,
          "waits for the radio to be switched on")
    ra.power = True
    await asyncio.sleep(1)
    ra.power = False
    check(await until(lambda: a.proc.returncode is not None, 6),
          "stops when receive audio is lost")
    await a.stop()


async def host_leaves():
    """Without its host, a station must not go on answering calls."""
    ra, rb = Radio("A"), Radio("B")
    await serve(ra, rb, BASE + 50, BASE + 51)
    a = await Modem().start("N0AAA", BASE + 50, BASE + 52)

    async def again():
        a.cw.close()
        a.dw.close()
        await asyncio.sleep(0.5)
        a.lines = []
        a.cr, a.cw = await asyncio.open_connection("127.0.0.1", BASE + 52)
        a.dr, a.dw = await asyncio.open_connection("127.0.0.1", BASE + 53)
        asyncio.create_task(a._cmd())
        a.cmd("LISTEN")
        await until(lambda: a.lines, 3)

    a.cmd("DISCONNECT")
    check(await until(lambda: "DISCONNECTED" in a.lines, 3),
          "hanging up with no link is confirmed, so Pat does not wait")
    a.cmd("LISTEN TRUE")
    await asyncio.sleep(0.3)
    await again()
    check("LISTEN FALSE" in a.lines, f"listening ends when its host leaves {a.lines}")
    await a.stop()


async def rig_only():
    """Tuning and keying for another modem, which has the radio's audio."""
    ra, rb = Radio("A"), Radio("B")
    await serve(ra, rb, BASE + 40, BASE + 41)
    p = await asyncio.create_subprocess_exec(
        ARDOPB, "N0AAA", "--rig-only", "--tci", f"127.0.0.1:{BASE + 40}",
        "--rigctl", str(BASE + 43), "--parent", stdin=asyncio.subprocess.PIPE,
        stderr=asyncio.subprocess.DEVNULL)
    for _ in range(100):
        try:
            r, w = await asyncio.open_connection("127.0.0.1", BASE + 43)
            break
        except OSError:
            await asyncio.sleep(0.05)

    async def ask(line):
        w.write(line.encode() + b"\n")
        return (await asyncio.wait_for(r.readline(), 2)).decode().strip()

    check(await ask("\\set_freq 7101100") == "RPRT 0"
          and await until(lambda: ra.freq == 7101100, 2), "rig only: tunes")
    t = time.monotonic()
    check(await ask("\\set_ptt 1") == "RPRT 0"
          and await until(lambda: ra.mox, 1), "rig only: keys")
    check(not ra.tci_audio and not ra.audio_on,
          f"rig only: leaves the audio alone ({(time.monotonic() - t) * 1000:.0f} ms)")
    check(await ask("\\set_freq 7103500") == "RPRT -6" and ra.freq == 7101100,
          "rig only: will not retune while transmitting")
    check(await ask("\\set_ptt 0") == "RPRT 0"
          and await until(lambda: not ra.mox, 1), "rig only: unkeys")
    await ask("\\set_ptt 1")
    await until(lambda: ra.mox, 1)
    await rig(BASE + 43, "t")
    check(ra.mox, "rig only: another client leaving changes nothing")
    w.close()
    check(await until(lambda: not ra.mox, 1),
          "rig only: unkeys when the client that keyed goes away")
    r, w = await asyncio.open_connection("127.0.0.1", BASE + 43)
    await ask("\\set_ptt 1")
    await until(lambda: ra.mox, 1)
    p.stdin.close()
    check(await asyncio.wait_for(p.wait(), 5) == 0
          and await until(lambda: not ra.mox, 1),
          "rig only: stopping unkeys the radio")


async def main():
    await asyncio.gather(session(), unanswered(), busy_channel(), silent_radio(), power_off(),
                         rig_only(), host_leaves())
    print(f"{check.failed} failed")
    return 1 if check.failed else 0


sys.exit(asyncio.run(main()))
