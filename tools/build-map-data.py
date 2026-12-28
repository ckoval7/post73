#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
# SPDX-License-Identifier: MIT
"""Pack the outlines for the gateway map into desktop/map/world.bin.

  build-map-data.py DIR

DIR holds four files from Natural Earth (https://www.naturalearthdata.com, public
domain), as https://github.com/nvkelso/natural-earth-vector has them in geojson/.
Only needed to take a newer version of the map; the result is in the repository.

The file has one part for each layer below, in that order: a 32-bit count of
lines, then for each line a byte that is 1 if it starts a new shape (0 for a hole
in the last one), a 16-bit count of points, and the points as 16-bit longitude and
latitude in units of 1/180 degree, about 600 m. All numbers are big-endian. After
the first point each is the difference from the one before, modulo 65536, which
compresses to half the size.
"""

import json
import os
import struct
import sys

LAYERS = [
    "ne_50m_land",
    "ne_50m_lakes",
    "ne_50m_admin_0_boundary_lines_land",
    "ne_50m_admin_1_states_provinces_lines",
]
UNITS = 180


def lines(geometry):
    """(starts a shape, points) of each line."""
    kind, c = geometry["type"], geometry["coordinates"]
    if kind == "LineString":
        yield 1, c
    elif kind == "MultiLineString":
        for line in c:
            yield 1, line
    elif kind in ("Polygon", "MultiPolygon"):
        for polygon in [c] if kind == "Polygon" else c:
            for i, ring in enumerate(polygon):
                yield int(i == 0), ring
    else:
        sys.exit(f"cannot use a {kind}")


def differences(points):
    before = (0, 0)
    out = b""
    for q in points:
        out += struct.pack(">HH", *((a - b) & 0xFFFF for a, b in zip(q, before)))
        before = q
    return out


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    out = bytearray()
    for name in LAYERS:
        with open(os.path.join(sys.argv[1], name + ".geojson"), encoding="utf-8") as f:
            features = json.load(f)["features"]
        packed = []
        for feature in features:
            for first, points in lines(feature["geometry"]):
                p = []
                for lon, lat, *_ in points:
                    q = (round(lon * UNITS), round(lat * UNITS))
                    if not p or q != p[-1]:
                        p.append(q)
                # Always kept, however small: a hole belongs to the shape before it.
                packed.append(struct.pack(">BH", first, len(p)) + differences(p))
        out += struct.pack(">I", len(packed)) + b"".join(packed)
        print(f"{name}: {len(packed)} lines")
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../desktop/map/world.bin")
    with open(path, "wb") as f:
        f.write(out)
    print(f"{os.path.normpath(path)}: {len(out)} bytes")


main()
