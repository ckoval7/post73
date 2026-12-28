# SPDX-License-Identifier: MIT
"""Reading and writing the frozen recordings and their manifest.

Shared by test_golden_core.py, test_golden_tx.py and add_field_case.py. What the
corpus holds is in README.md.
"""

import gzip
import hashlib
import json
import os
import struct

GOLDEN_DIR = os.path.dirname(os.path.abspath(__file__))
AUDIO_DIR = os.path.join(GOLDEN_DIR, "audio")
MANIFEST_PATH = os.path.join(GOLDEN_DIR, "manifest.json")

# The checks look for the harness before running it, and that needs the real
# file name.
EXE = ".exe" if os.name == "nt" else ""

FORMAT_VERSION = 1


def tool(name):
    """Path of a harness built by the Makefile."""
    return os.path.join(GOLDEN_DIR, name + EXE)


class ArdopError(RuntimeError):
    pass


def wav_read(data):
    """Return (samples, sample_rate) from 16-bit mono PCM WAV bytes."""
    if data[0:4] != b"RIFF" or data[8:12] != b"WAVE":
        raise ValueError("not a RIFF/WAVE file")
    pos = 12
    rate = None
    channels = None
    bits = None
    while pos + 8 <= len(data):
        chunk_id = data[pos:pos + 4]
        size = struct.unpack("<I", data[pos + 4:pos + 8])[0]
        body = data[pos + 8:pos + 8 + size]
        if chunk_id == b"fmt ":
            channels = struct.unpack("<H", body[2:4])[0]
            rate = struct.unpack("<I", body[4:8])[0]
            bits = struct.unpack("<H", body[14:16])[0]
        elif chunk_id == b"data":
            if channels != 1 or bits != 16:
                raise ValueError(
                    f"expected 16-bit mono, got {bits}-bit {channels}-channel")
            count = len(body) // 2
            return list(struct.unpack(f"<{count}h", body[:count * 2])), rate
        # Chunks are word-aligned.
        pos += 8 + size + (size & 1)
    raise ValueError("no data chunk")


def wav_write(samples, rate=12000):
    """Build 16-bit mono PCM WAV bytes from a sample list."""
    body = struct.pack(f"<{len(samples)}h", *samples)
    fmt = struct.pack("<HHIIHH", 1, 1, rate, rate * 2, 2, 16)
    return (b"RIFF" + struct.pack("<I", 4 + 8 + len(fmt) + 8 + len(body))
            + b"WAVE"
            + b"fmt " + struct.pack("<I", len(fmt)) + fmt
            + b"data" + struct.pack("<I", len(body)) + body)


def audio_name(case_id):
    """Filename for a case's frozen audio, relative to `audio/`."""
    return case_id.replace("/", "_") + ".wav.gz"


def audio_write(rel_name, wav_bytes):
    os.makedirs(AUDIO_DIR, exist_ok=True)
    path = os.path.join(AUDIO_DIR, rel_name)
    # mtime=0 keeps the gzip container byte-stable across regenerations, so
    # an unchanged vector produces no git diff.
    with gzip.GzipFile(path, "wb", compresslevel=9, mtime=0) as f:
        f.write(wav_bytes)


def audio_read(rel_name):
    with gzip.open(os.path.join(AUDIO_DIR, rel_name), "rb") as f:
        return f.read()


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def load_manifest():
    with open(MANIFEST_PATH, "r", encoding="utf-8") as f:
        manifest = json.load(f)
    if manifest.get("format_version") != FORMAT_VERSION:
        raise ArdopError(
            f"manifest format_version {manifest.get('format_version')},"
            f" this tool expects {FORMAT_VERSION}")
    return manifest


def save_manifest(manifest):
    with open(MANIFEST_PATH, "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=1, sort_keys=True)
        f.write("\n")
