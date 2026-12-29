#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
# SPDX-License-Identifier: MIT
"""Gather the credits and licenses of everything the desktop app ships with.

  collect-licenses.py --pat PAT --pat-source DIR [--qt-source DIR ...] OUTFILE

PAT is the pat program that is being packaged: the Go modules inside it are read
from it, and their licenses from Go's module cache. DIR is Pat's source. Give
--qt-source for each Qt source tree when Qt itself is shipped (Windows).

It stops if a module has no license file that it does not already know about, so
that a new version of Pat cannot slip one in unseen.
"""

import argparse
import glob
import json
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# Shipped inside Pat with no license file of its own.
NO_LICENSE_FILE = {
    # v0.0.1-beta1, in Pat 1.1.0. The next version has this license.
    "github.com/harenber/Pat-PTB": """\
The version inside this Pat has no license file. Its author has since put it under
this license:

The MIT License (MIT)

Copyright (c) 2025-2026 Torsten Harenberg (DL1THM)

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.""",
}

OURS = """\
Post73 is built on the work of others. Thank you to all of them.

ARDOP, the protocol and the original modem ... Rick Muething KN6KB
ardopc, its version in C ..................... John Wiseman G8BPQ
ardopcf ...................................... Peter LaRue AI7YN and contributors
ardopb, the modem this one is based on ....... Ryan Barber and contributors
Pat, the Winlink client inside this app ...... Martin Hebnes Pedersen LA5NTA
                                               and contributors
Reed-Solomon coding in the modem ............. after Simon Rockliff, 1991
miniaudio, sound in the modem ................ David Reid
Natural Earth, the map's outlines ............ public domain, naturalearthdata.com
Qt, the windows and buttons .................. The Qt Company and contributors

Winlink is a service of the Amateur Radio Safety Foundation. Post73 is not
made or endorsed by it, or by any of the projects above.

The licenses follow.
"""


def read(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read().replace("\r\n", "\n").strip("\n")


def modules(pat):
    """(name, version) of each Go module in the program."""
    out = subprocess.run(["go", "version", "-m", pat], check=True, capture_output=True, text=True).stdout
    found = []
    for line in out.splitlines():
        f = line.split()
        if f and f[0] == "dep":
            found.append((f[1], f[2]))
        elif f and f[0] == "=>":            # Replaces the one above.
            found[-1] = (f[1], f[2])
    if not found:
        sys.exit(f"{pat}: no Go modules found in it")
    return found


def go_env(name):
    return subprocess.run(["go", "env", name], check=True, capture_output=True, text=True).stdout.strip()


def qt_parts(tree):
    """Other people's code inside Qt. Lists all that the libraries can contain,
    which is more than one build uses."""
    for path in sorted(glob.glob(f"{glob.escape(tree)}/src/**/qt_attribution.json", recursive=True)):
        if re.search(r"/(android|testlib)/", path):
            continue
        # Some of these files have line breaks inside strings.
        entries = json.loads(read(path), strict=False)
        for e in entries if isinstance(entries, list) else [entries]:
            files = e.get("LicenseFiles") or ([e["LicenseFile"]] if e.get("LicenseFile") else [])
            text = "\n\n".join(read(os.path.join(os.path.dirname(path), f)) for f in files
                               if os.path.exists(os.path.join(os.path.dirname(path), f)))
            c = e.get("Copyright", "")
            yield e["Name"], e.get("License", ""), "\n".join(c) if isinstance(c, list) else c, text


def module_text(cache, name, version):
    d = os.path.join(cache, re.sub("[A-Z]", lambda m: "!" + m.group().lower(), f"{name}@{version}"))
    if not os.path.isdir(d):
        sys.exit(f"{d}: not there. Build Pat on this computer first, or run go mod download.")
    files = [f for f in sorted(os.listdir(d)) if re.match(r"(licen[sc]e|copying|notice)", f, re.I)]
    if not files and name not in NO_LICENSE_FILE:
        sys.exit(f"{name} {version}: no license file. Find out its terms before shipping it.")
    text = "\n\n".join(read(os.path.join(d, f)) for f in files) or NO_LICENSE_FILE[name]
    if "Mozilla Public License" in text:
        text = f"Unchanged source: https://proxy.golang.org/{name}/@v/{version}.zip\n\n" + text
    return text


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--pat", required=True)
    p.add_argument("--pat-source", required=True)
    p.add_argument("--qt-source", action="append", default=[])
    p.add_argument("out")
    a = p.parse_args()

    parts = []
    add = lambda title, text: parts.append("=" * 78 + "\n" + title + "\n" + "=" * 78 + "\n\n" + text.strip("\n") + "\n")

    add("Post73 and its modem\nhttps://github.com/ckoval7/post73", read(f"{ROOT}/LICENSE"))
    ma = read(f"{ROOT}/third_party/miniaudio.h")
    add("miniaudio, in the modem\nhttps://miniaud.io", ma[ma.rindex("This software is available as a choice"):].replace("*/", ""))

    add("Pat\nhttps://getpat.io   https://github.com/la5nta/pat", read(f"{a.pat_source}/LICENSE"))
    web = f"{a.pat_source}/web/dist"
    add("In Pat: its web pages", read(f"{web}/static/LICENSES.md"))
    seen = {}
    for f in sorted(glob.glob(f"{web}/js/*.LICENSE.txt")):
        seen.setdefault(read(f), f)
    add("In Pat: scripts of its web pages", "\n\n".join(seen))
    add("In Pat: the Go language and its library\nhttps://go.dev", read(f"{go_env('GOROOT')}/LICENSE"))
    cache = go_env("GOMODCACHE")
    for name, version in modules(a.pat):
        add(f"In Pat: {name} {version}\nhttps://pkg.go.dev/{name}@{version}", module_text(cache, name, version))

    if a.qt_source:
        add("Qt 6\nhttps://www.qt.io",
            "Copyright (C) The Qt Company Ltd. and other contributors.\n\n"
            "Qt is used under the GNU Lesser General Public License, version 3. Its text and\n"
            "that of the GNU General Public License are beside this file. README.txt there\n"
            "says where the source is and how to use your own build of Qt.\n\n"
            "Qt contains work by others, listed next.")
        for tree in a.qt_source:
            for name, kind, owner, text in qt_parts(tree):
                add(f"In Qt: {name}\n{kind}", owner + "\n\n" + text)

    with open(a.out, "w", encoding="utf-8", newline="\n") as f:
        f.write(OURS + "\n" + "\n".join(parts))
    print(f"{a.out}: {len(parts)} parts")


main()
