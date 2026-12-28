#! /usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
Check that the audio we transmit is what the frozen corpus says, bit for bit.

Every data case in the manifest is encoded and modulated by `shell_tx_wav`, at the
drive level (30) and leader (240 ms) it was recorded with, and the SHA-256 of the
WAV is compared. That covers every data modulation, at 1 to 8 carriers and 200 to
2000 Hz. A test that only decodes the audio again would let the signal get worse
without noticing.

Usage:
    ./test_golden_tx.py        check every data case
    ./test_golden_tx.py -v     list every case as it is judged
"""

import argparse
import hashlib
import os
import subprocess
import sys
import tempfile

import ardop_golden as g

BIN = g.tool("shell_tx_wav")


def modulate(frame_type, session_id, payload_hex, out_path):
    """Run shell_tx_wav for one case; raise on failure."""
    res = subprocess.run(
        [BIN, frame_type, session_id, payload_hex, out_path],
        capture_output=True, text=True)
    if res.returncode != 0:
        raise g.ArdopError(f"shell_tx_wav failed for {frame_type}:\n"
                           f"{res.stderr}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-v", "--verbose", action="store_true")
    args = ap.parse_args()

    if not os.path.exists(BIN):
        sys.exit(f"{BIN} not found; run `make golden-tx` (or `make "
                 f"test/golden/shell_tx_wav`) first")

    manifest = g.load_manifest()
    cases = [c for c in manifest["cases"] if c.get("kind") == "data"]

    passed = 0
    failures = []
    with tempfile.TemporaryDirectory(prefix="ardop-tx-") as tmp:
        out = os.path.join(tmp, "tx.wav")
        for case in cases:
            cid = case["id"]
            modulate(case["frame_type"], case["session_id"],
                     case["expected_payload"], out)
            with open(out, "rb") as f:
                data = f.read()
            sha = hashlib.sha256(data).hexdigest()
            nsamp = (len(data) - 44) // 2
            if sha != case["tx_sha256"]:
                detail = ""
                if nsamp != case["tx_samples"]:
                    detail = (f" (length {nsamp} samples, expected"
                              f" {case['tx_samples']})")
                failures.append(f"{cid}: tx audio differs{detail}")
                if args.verbose:
                    print(f"  BAD {cid}{detail}")
            else:
                passed += 1
                if args.verbose:
                    print(f"  OK  {cid}")

    print(f"\nshell TX vs {len(cases)} data case(s)\n")
    if failures:
        for f in failures:
            print(f"  FAIL {f}")
        print(f"\n{len(failures)} case(s) differ from the golden corpus.")
        sys.exit(1)
    print(f"{passed} checks passed.\n")
    print("Assembled shell transmits bit-identical golden audio.")


if __name__ == "__main__":
    main()
