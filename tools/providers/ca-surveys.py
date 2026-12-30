#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Antoine Durand
"""Print the survey tables of steps/providers/ca-on.c and ca-qc.c.

Canada publishes its laser points survey by survey, in files named after their
place. Run this when new surveys are out, and replace the tables with what it
prints. It downloads the national list of files (110 MB) into the folder given, and
does not download it again when it is there. For
Quebec it also reads the header of one file of each survey.

    python3 -I tools/providers/ca-surveys.py /tmp/ca-surveys
"""
import collections
import math
import os
import re
import struct
import sys
import urllib.request
import zipfile
from xml.etree import ElementTree

ROOT = "https://canelevation-lidar-point-clouds.s3.ca-central-1.amazonaws.com/pointclouds_nuagespoints/"
INDEX = "Index_LiDARtiles_tuileslidar"
PHOTOS = (
    "https://servicesmatriciels.mern.gouv.qc.ca/erdas-iws/ogc/wms/Imagerie"
    "?service=WMS&request=GetCapabilities&version=1.3.0"
)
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
# Names after the grid of Quebec, MTM zones 3 to 10: 24_2635365f07_dc.
MTM = re.compile(r"^(\d\d|20\d{6})_(\d{3})(\d{4})[fF](\d\d)_(?:dc|DC)$")
# The same, but only the last two digits of the kilometres: 17_5086_dc.
SHORT = "QC/Quebec_Levis_2017"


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


def utm(lon, lat, zone):
    """East and north in metres, to a few metres: enough for the bounds of a survey."""
    e2, k, a = 0.00669438, 0.9996, 6378137.0
    p, d = math.radians(lat), math.radians(lon - (6 * zone - 183))
    n = a / math.sqrt(1 - e2 * math.sin(p) ** 2)
    t, c, q = math.tan(p) ** 2, e2 / (1 - e2) * math.cos(p) ** 2, d * math.cos(p)
    m = a * (
        (1 - e2 / 4 - 3 * e2**2 / 64) * p
        - (3 * e2 / 8 + 3 * e2**2 / 32) * math.sin(2 * p)
        + 15 * e2**2 / 256 * math.sin(4 * p)
    )
    east = k * n * (q + (1 - t + c) * q**3 / 6 + (5 - 18 * t + t * t) * q**5 / 120)
    north = k * (m + n * math.tan(p) * (q * q / 2 + (5 - t + 9 * c) * q**4 / 24))
    return 500000 + east, north


def zone_of_points(survey, name):
    """The UTM zone the points of a file are in. None: another grid."""
    ask = urllib.request.Request("%s%s/%s.copc.laz" % (ROOT, survey, name), headers={"Range": "bytes=0-9999"})
    m = re.search(rb"UTM zone (\d\d)N", get(ask))
    return m and int(m[1])


def get(ask):
    for last in (False, False, True):
        try:
            with urllib.request.urlopen(ask, timeout=60) as r:
                return r.read()
        except OSError:
            if last:
                raise


def photographs():
    """The colour layers of Quebec's map service: surveys of regions first, then strips of
    shores and mines, then patches made for the inventory of forests. The newest first."""
    ns = "{http://www.opengis.net/wms}"
    rows = []
    for layer in ElementTree.fromstring(get(PHOTOS)).iter(ns + "Layer"):
        name, box = layer.findtext(ns + "Name") or "", layer.find(ns + "EX_GeographicBoundingBox")
        m = re.match(r"Orthomosaique_(\d{4})_.*_(\d\d)cm_RVB$", name)
        if m and box is not None and "_CMQ_" not in name:  # Quebec City: broken on the server
            w, e, s, n = (float(v.text) for v in box)
            rows.append((("Partenariat" not in name) + ("Ecofor" in name), -int(m[1]), int(m[2]), name, w, s, e, n))
    print("static const provider_survey_t k_photos[] = {")
    for _, _, _, name, *b in sorted(rows):
        print('    PHOTOS("%s", %.2f, %.2f, %.2f, %.2f),' % (name, *b))
    print("};")


def quebec(folder):
    surveys = collections.defaultdict(lambda: ([], []))
    for (provider, project, name), box in index_rows(folder):
        survey, m = provider + "/" + project, MTM.match(name)
        if m:
            start = "%s_{x3}{y4}%s." % (m[1] if len(m[1]) == 2 else m[1][:4] + "####", name[m.end(3) :])
            key = (survey, start, 2942 + int(m[4]))
        elif survey == SHORT:
            key = (survey, "17_{X2}{Y2}_dc.", 2949)
        else:
            continue
        if "_TB_" in survey:
            continue  # beds of rivers, most points without a class
        surveys[key][0].append(name)
        surveys[key][1].append(box)
    zones = collections.defaultdict(list)
    for (survey, start, epsg), (names, boxes) in surveys.items():
        zone = zone_of_points(survey, names[0]) if len(names) >= MIN_TILES else None
        if not zone:
            continue
        w, s, e, n = (f(b[k] for b in boxes) for k, f in enumerate((min, min, max, max)))
        spots = [utm(x, y, zone) for x in (w, e) for y in (s, n)]
        b = [f(p[k] for p in spots) for f, k in ((min, 0), (min, 1), (max, 0), (max, 1))]
        b = [int(v // 1000 + up) * 1000 for v, up in zip(b, (-1, -1, 2, 2))]
        year = int("20" + start[:2] if start[2] == "_" else start[:4])
        zones[zone].append((-year, survey, start, epsg, b))
    for zone, rows in sorted(zones.items()):
        print("static const provider_tile_index_t k_quebec_%d[] = {" % zone)
        for _, survey, start, epsg, b in sorted(rows):
            print('    NAMED_IN(%d, "%s", "%s", %d, %d, %d, %d),' % (epsg, survey, start, *b))
        print("};")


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
    quebec(sys.argv[1])
    photographs()
