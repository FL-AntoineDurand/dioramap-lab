#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Antoine Durand
"""Print the survey tables of steps/providers/ca-on.c.

Canada publishes its laser points survey by survey, in files named after their
place. Run this when new surveys are out, and replace the tables with what it
prints. It downloads the national list of files (110 MB) into the folder given, and
does not download it again when it is there.

    python3 -I tools/providers/ca-surveys.py /tmp/ca-surveys
"""
import collections
import os
import re
import struct
import sys
import urllib.request
import zipfile

ROOT = "https://canelevation-lidar-point-clouds.s3.ca-central-1.amazonaws.com/pointclouds_nuagespoints/"
INDEX = "Index_LiDARtiles_tuileslidar"
ONTARIO = (-95.2, 41.6, -74.2, 57.0)
OTTAWA = "VILLE_OTTAWA/"  # names after the local grid, MTM zone 9, points in UTM zone 18
OTTAWA_BOUNDS = (391000, 4977000, 482000, 5062000)
QUEBEC = ("NRCAN/Waskaganish", "NRCAN/Waswanipi")
MIN_TILES = 50  # smaller ones are strips of shore, a few files each

# Zone, first digits of the west and of the south side of the tile.
UTM = [
    re.compile(r"^1km(\d\d)(\d{4})(\d{5})(?=\d{4}L)"),
    re.compile(r"UTM[Zz]?(\d\d)N?_1[Kk][Mm]_E(\d+)_?N(\d+)"),
    re.compile(r"utmz(\d\d)_1km_e(\d+)_n(\d+)"),
]
LOCAL = re.compile(r"^()(\d{3})(\d{4})$")


def index_rows(folder):
    path = os.path.join(folder, INDEX + ".zip")
    if not os.path.exists(path):
        urllib.request.urlretrieve(ROOT + INDEX + ".zip", path + ".part")
        os.replace(path + ".part", path)
    with zipfile.ZipFile(path) as z, z.open(INDEX + ".dbf") as dbf, z.open(INDEX + ".shp") as shp:
        head = dbf.read(32)
        n, head_len, row_len = struct.unpack("<IHH", head[4:12])
        fields, at = {}, 1
        rest = dbf.read(head_len - 32)
        for o in range(0, len(rest) - 1, 32):
            fields[rest[o : o + 11].split(b"\0")[0].decode()] = slice(at, at + rest[o + 16])
            at += rest[o + 16]
        shp.read(100)
        for _ in range(n):
            row = dbf.read(row_len)
            shape = shp.read(struct.unpack(">I", shp.read(8)[4:])[0] * 2)
            if struct.unpack("<I", shape[:4])[0] == 0:
                continue
            text = [row[fields[f]].decode().strip() for f in ("Provider", "Project", "Tile_name")]
            yield text, struct.unpack("<4d", shape[4:36])


def pattern(names, spots):
    """What the names have in common, up to the end of the coordinates."""
    first, (x, y) = names[0], spots
    out = []
    for i, c in enumerate(first[: y[1]]):
        if i in (x[0], y[0]):
            axis, spot = ("x", x) if i == x[0] else ("y", y)
            out.append("{%s%d}" % (axis, spot[1] - spot[0]))
        if x[0] <= i < x[1] or y[0] <= i < y[1]:
            continue
        same = all(n[i] == c for n in names)
        if not same and not all(n[i].isdigit() for n in names):
            raise ValueError("no pattern in %s" % first)
        out.append(c if same else "#")
    return "".join(out)


def main(folder):
    os.makedirs(folder, exist_ok=True)
    surveys = collections.defaultdict(lambda: ([], []))
    for (provider, project, name), box in index_rows(folder):
        if box[0] < ONTARIO[0] or box[1] < ONTARIO[1] or box[2] > ONTARIO[2] or box[3] > ONTARIO[3]:
            continue
        rules = [LOCAL] if provider + "/" == OTTAWA else UTM
        m = next((m for m in (r.search(name) for r in rules) if m), None)
        if not m:
            continue  # tiles of Quebec's grid
        key = (int(m[1] or 18), provider + "/" + project, m.span(2), m.span(3), re.sub(r"\d", "0", name[: m.end(3)]))
        west = int(m[2]) * 10 ** (6 - len(m[2]))
        south = int(m[3]) * 10 ** (7 - len(m[3]))
        surveys[key][0].append(name)
        surveys[key][1].append((west, south))

    zones = collections.defaultdict(list)
    for (zone, survey, x, y, _), (names, corners) in surveys.items():
        if len(names) < MIN_TILES or survey.startswith(QUEBEC):
            continue
        year = max(re.findall(r"(?<!\d)20[012]\d", survey) or re.findall(r"20[012]\d", names[0]))
        w, s = (min(c[k] for c in corners) for k in (0, 1))
        e, n = (max(c[k] for c in corners) + 1000 for k in (0, 1))
        local = survey.startswith(OTTAWA)
        bounds = OTTAWA_BOUNDS if local else (w, s, e, n)
        zones[zone].append((-int(year), survey, bounds, pattern(names, (x, y)), "NAMED_IN(2951, " if local else "SURVEY("))
    for zone, rows in sorted(zones.items()):
        print("static const provider_tile_index_t k_zone_%d[] = {" % zone)
        for _, survey, b, name, macro in sorted(rows):
            print('    %s"%s", "%s", %d, %d, %d, %d),' % (macro, survey, name, *b))
        print("};")


if __name__ == "__main__":
    main(sys.argv[1])
