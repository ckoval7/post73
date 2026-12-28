#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
# SPDX-License-Identifier: MIT
"""Tuning and keying over CAT and flrig, against simulated radios on
pseudo-terminals and a simulated flrig.

usage: run.py ARDOPB   (Linux: a serial port here is a pty)
"""
import os
import pty
import signal
import socket
import subprocess
import sys
import threading
import time
import tty
from xmlrpc.server import SimpleXMLRPCRequestHandler, SimpleXMLRPCServer

BASE = int(os.environ.get("BASE", 27410))
failed = 0


def check(ok, what):
    global failed
    failed += not ok
    print(f"{'ok  ' if ok else 'FAIL'}  {what}", flush=True)


class Radio:
    """Enough of a radio to be tuned, keyed and asked its frequency."""

    def __init__(self):
        self.freq, self.keyed, self.mode, self.log = 14105000, False, None, []
        self.master, slave = pty.openpty()
        tty.setraw(slave)
        self.path = os.ttyname(slave)
        threading.Thread(target=self.serve, daemon=True).start()

    def serve(self):
        buf = b""
        while True:
            buf += os.read(self.master, 256)
            while self.END in buf:
                frame, buf = buf.split(self.END, 1)
                self.log.append(frame)
                for reply in self.answer(frame):
                    os.write(self.master, reply)


class Icom(Radio):
    """An IC-7300MK2 with CI-V echo on. It ignores other addresses."""
    END = b"\xfd"
    ADDR = 0xB6

    def answer(self, f):
        yield f + b"\xfd"
        f = f.lstrip(b"\xfe")
        if f[0] != self.ADDR:
            return
        head = bytes([0xFE, 0xFE, f[1], self.ADDR])
        cmd, body = f[2], f[3:]
        if cmd == 0x03:
            # A dial broadcast first, as with CI-V transceive turned on.
            bcd = bytes.fromhex(f"{self.freq:010d}")[::-1]
            yield bytes([0xFE, 0xFE, 0x00, self.ADDR, 0x00]) + bcd + b"\xfd"
            yield head + b"\x03" + bcd + b"\xfd"
            return
        if cmd == 0x05:
            self.freq = int(body[::-1].hex())
        elif cmd == 0x1C:
            self.keyed = body[1] == 1
        elif cmd == 0x26:
            self.mode = tuple(body)
        else:
            yield head + b"\xfa\xfd"
            return
        yield head + b"\xfb\xfd"


class Kenwood(Radio):
    END = b";"
    DIGITS = 11
    KEY, UNKEY = b"TX", b"RX"

    def answer(self, f):
        if f == b"FA":
            yield b"FA%0*d;" % (self.DIGITS, self.freq)
        elif f.startswith(b"FA") and len(f) == 2 + self.DIGITS:
            self.freq = int(f[2:])
        elif f in (self.KEY, self.UNKEY):
            self.keyed = f == self.KEY
        else:
            yield b"?;"


class Yaesu(Kenwood):
    DIGITS = 9
    KEY, UNKEY = b"TX1", b"TX0"


class Flrig:
    """What flrig 2.0.04 does with the calls the modem makes."""

    class Handler(SimpleXMLRPCRequestHandler):
        rpc_paths = ("/RPC2",)
        protocol_version = "HTTP/1.1"   # flrig keeps the connection open

        def do_POST(self):
            super().do_POST()
            # As if flrig had been restarted: the next call must reconnect.
            self.close_connection = self.server.flrig.drop

    def __init__(self, port):
        self.freq, self.keyed, self.mode, self.log = 14105000, False, "USB", []
        self.online, self.drop, self.path = True, False, f"127.0.0.1:{port}"
        server = SimpleXMLRPCServer(("127.0.0.1", port), self.Handler, False)
        server.flrig = self
        server._dispatch = lambda method, params: self.call(method, *params)
        threading.Thread(target=server.serve_forever, daemon=True).start()

    def call(self, method, *args):
        self.log.append(method)
        if method == "main.get_version":
            return "2.0.04"
        if method == "rig.get_xcvr":
            return "IC-7300" if self.online else ""
        if method == "rig.get_vfo":
            return str(self.freq) if self.online else "14070000"
        if method == "rig.get_modes":
            return ["LSB", "USB", "CW", "USB-D", "LSB-D"]
        if method == "rig.get_mode":
            return self.mode
        if self.online:
            if method == "rig.set_verify_vfo":
                assert isinstance(args[0], float)
                self.freq = int(args[0])
            elif method == "rig.set_mode":
                self.mode = args[0]
            elif method == "rig.set_ptt_fast":
                self.keyed = args[0] == 1
            else:
                raise ValueError(method)
        return ""


def wait(f, seconds):
    end = time.time() + seconds
    while time.time() < end:
        if f():
            return True
        time.sleep(0.05)
    return False


def session(ardopb, name, radio, port):
    p = subprocess.Popen(
        [ardopb, "N0AAA", "--audio-null-device", "--ptt", f"{name}:{radio.path}",
         "--host", str(port), "--rigctl", str(port + 5)],
        stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
    out = []
    threading.Thread(target=lambda: out.extend(p.stderr), daemon=True).start()
    rig = None

    def ask(cmd):
        rig.sendall(cmd.encode() + b"\n")
        return rig.makefile().readline().strip()

    try:
        for _ in range(100):
            try:
                rig = socket.create_connection(("127.0.0.1", port + 5), 5)
                break
            except OSError:
                time.sleep(0.05)
        if not rig:
            check(False, f"{name}: started: {''.join(out)}")
            return
        check(ask("\\get_freq") == "14105000", f"{name}: reads the frequency")
        check(ask("\\set_freq 7103500.000000") == "RPRT 0" and radio.freq == 7103500,
              f"{name}: tunes")
        if name == "civ":
            check(wait(lambda: radio.mode == (0, 1, 1, 1), 1), "civ: selects USB data mode")
            check(any("@b6" in x for x in out), "civ: finds the radio's address")
        if name == "flrig":
            check(radio.mode == "USB-D", "flrig: selects USB data mode")
            radio.drop = True
            ask("\\get_freq")
            check(ask("\\get_freq") == "7103500", "flrig: reconnects")
            radio.drop = False

        host = socket.create_connection(("127.0.0.1", port), 5)
        host.sendall(b"PROTOCOLMODE ARQ\rARQCALL N0BBB 3\r")
        check(wait(lambda: radio.keyed, 5), f"{name}: keys")
        n = len(radio.log)
        t = time.time()
        busy = ask("\\set_freq 14105000")
        check(busy != "RPRT 0" and radio.freq == 7103500 and time.time() - t < 0.15,
              f"{name}: will not retune while transmitting")
        check(ask("\\get_freq") == "7103500" and len(radio.log) == n,
              f"{name}: leaves the radio alone while transmitting")
        check(wait(lambda: not radio.keyed, 5), f"{name}: unkeys")
        if name == "flrig":
            radio.online = False
            check(ask("\\get_freq") != "14070000",
                  "flrig: does not believe its frequency with no radio")
            radio.online = True
        wait(lambda: radio.keyed, 5)
        p.send_signal(signal.SIGTERM)
        p.wait(10)
        check(wait(lambda: not radio.keyed, 1), f"{name}: stopping unkeys the radio")
    finally:
        p.kill()


def rig_only(ardopb, name, radio, port):
    """Tuning and keying for another modem, which has the radio's audio."""
    p = subprocess.Popen([ardopb, "N0AAA", "--rig-only", "--ptt",
                          f"{name}:{radio.path}", "--rigctl", str(port)],
                         stderr=subprocess.DEVNULL)
    try:
        for _ in range(100):
            try:
                rig = socket.create_connection(("127.0.0.1", port), 5)
                break
            except OSError:
                time.sleep(0.05)

        def ask(cmd):
            rig.sendall(cmd.encode() + b"\n")
            return rig.makefile().readline().strip()

        check(ask("\\set_freq 7101100") == "RPRT 0" and radio.freq == 7101100,
              f"{name}, rig only: tunes")
        check(ask("\\set_ptt 1") == "RPRT 0" and wait(lambda: radio.keyed, 1),
              f"{name}, rig only: keys")
        check(ask("\\set_ptt 0") == "RPRT 0" and wait(lambda: not radio.keyed, 1),
              f"{name}, rig only: unkeys")
        ask("\\set_ptt 1")
        p.send_signal(signal.SIGTERM)
        p.wait(10)
        check(wait(lambda: not radio.keyed, 1), f"{name}, rig only: stopping unkeys the radio")
    finally:
        p.kill()


for i, (name, radio) in enumerate((
        ("civ", Icom()), ("kenwood", Kenwood()), ("yaesu", Yaesu()),
        ("flrig", Flrig(BASE + 100)))):
    session(sys.argv[1], name, radio, BASE + 10 * i)
    rig_only(sys.argv[1], name, radio, BASE + 10 * i + 8)

flrig = Flrig(BASE + 101)
flrig.online = False
p = subprocess.run([sys.argv[1], "N0AAA", "--audio-null-device", "--ptt",
                    f"flrig:{flrig.path}"], capture_output=True, text=True, timeout=10)
check(p.returncode != 0 and "no radio" in p.stderr,
      "flrig: refuses to start when flrig has no radio")
print(f"{failed} failed")
sys.exit(bool(failed))
