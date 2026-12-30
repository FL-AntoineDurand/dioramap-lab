#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Antoine Durand
"""Print the survey tables of steps/providers/nz-linz.c.

New Zealand publishes photographs and laser points survey by survey. Run this when
new ones are out, and replace the two tables with what it prints. It downloads the
descriptions of the surveys (about 200 MB) into the folder given, and does not
download again what is there.

    python3 -I tools/providers/nz-surveys.py /tmp/nz-surveys
"""
import concurrent.futures
import io
import json
import os
import re
import struct
import sys
import urllib.error
import urllib.request
import zipfile

PHOTOS = "https://nz-imagery.s3.ap-southeast-2.amazonaws.com/"
LASER = "https://opentopography.s3.sdsc.edu/pc-bulk"
FINE_M = 0.125  # photographs this fine are preferred to ones up to 4 years newer
ROWS = [a + b for a in "ABC" for b in "ABCDEFGHJKLMNPQRSTUVWXYZ"]


def get(folder, name, url, first=None):
    path = os.path.join(folder, name)
    if not os.path.exists(path):
        try:
            ask = urllib.request.Request(url, headers={"Range": "bytes=0-%d" % (first - 1)} if first else {})
            with urllib.request.urlopen(ask, timeout=120) as r:
                body = r.read()
        except urllib.error.HTTPError as e:
            if e.code != 404:
                raise
            body = b""
        with open(path + ".part", "wb") as f:
            f.write(body)
        os.replace(path + ".part", path)
    with open(path, "rb") as f:
        return f.read()


def sheet_bounds(name):
    """Bounds of "BA32_1000_3603", the same rule as topo50_sheet in nz-linz.c."""
    m = re.fullmatch(r"([ABC][A-Z])(\d\d)_(\d+)_(\d+)", name)
    if not m or m[1] not in ROWS:
        return None
    scale, digits = int(m[3]), m[4]
    row, col = int(digits[: len(digits) // 2]), int(digits[len(digits) // 2 :])
    w, h = 0.48 * scale, 0.72 * scale
    x = 1756000 + (int(m[2]) - 32) * 24000 + (col - 1) * w
    y = 5946000 - (ROWS.index(m[1]) - ROWS.index("BA")) * 36000 - (row - 1) * h
    return x, y - h, x + w, y


def bits_per_band(head):
    """Of a tiled GeoTIFF, little-endian, from its first bytes."""
    big = head[2] == 43
    at = struct.unpack_from("<Q", head, 8)[0] if big else struct.unpack_from("<I", head, 4)[0]
    n = struct.unpack_from("<Q" if big else "<H", head, at)[0]
    at, width = at + (8 if big else 2), 20 if big else 12
    for o in range(at, at + n * width, width):
        tag, _, count = struct.unpack_from("<HHQ" if big else "<HHI", head, o)
        if tag == 258:
            inline = 2 * count <= (8 if big else 4)
            where = o + width - (8 if big else 4)
            return struct.unpack_from("<H", head, where if inline else struct.unpack_from("<Q" if big else "<I", head, where)[0])[0]
    return 0


def around(boxes):
    a = list(zip(*boxes))
    return min(a[0]), min(a[1]), max(a[2]), max(a[3])


def numbers(b):
    return "{%d, %d, %d, %d}" % (b[0] // 1, b[1] // 1, -(-b[2] // 1), -(-b[3] // 1))


def photo_surveys(folder, pool):
    links = json.loads(get(folder, "catalog.json", PHOTOS + "catalog.json"))["links"]
    paths = [l["href"][2:] for l in links if l["rel"] == "child" and "/rgbnir/2193/" in l["href"]]
    bodies = pool.map(lambda p: get(folder, p.replace("/", "__"), PHOTOS + p), paths)
    found = []
    for path, body in zip(paths, bodies):
        d = json.loads(body)
        names = [l["href"][2:].removesuffix(".json") for l in d["links"] if l["rel"] == "item"]
        boxes = [b for b in map(sheet_bounds, names) if b]
        if not boxes:
            continue  # satellite pictures, one per whole sheet
        year = int(d["extent"]["temporal"]["interval"][0][1][:4])
        rank = (-(year + (4 if d["gsd"] <= FINE_M else 0)), d["gsd"], path)
        found.append((rank, path.removesuffix("collection.json"), int(names[0].split("_")[1]), boxes, names[0]))
    found.sort()
    # Some surveys have raw tones of 16 bits, without a word on how to show them.
    def is_plain(survey):
        url = PHOTOS + survey[1] + survey[4] + ".tiff"
        return bits_per_band(get(folder, survey[1].replace("/", "__") + "head", url, 65536)) == 8

    found = [survey for survey, plain in zip(found, pool.map(is_plain, found)) if plain]
    # Surveys that others cover entirely are of no use.
    seen, kept = set(), []
    for _, path, scale, boxes, _ in found:
        cells = {
            (x, y)
            for b in boxes
            for x in range(int(b[0] // 480), int((b[2] - 1) // 480) + 1)
            for y in range(int(b[1] // 720), int((b[3] - 1) // 720) + 1)
        }
        if cells - seen:
            kept.append((path, scale, around(boxes)))
        seen |= cells
    return kept


def laser_surveys(folder, pool):
    listing = get(folder, "laser.xml", LASER + "?list-type=2&prefix=NZ&delimiter=/&max-keys=4500")
    if b"<Prefix>" not in listing:
        sys.exit("no list of laser surveys")
    names = sorted(set(re.findall(r"<Prefix>(NZ[^/<]+)/</Prefix>", listing.decode())))
    index = "%s/%s/%s_TileIndex.zip"
    bodies = pool.map(lambda n: get(folder, n + ".zip", index % (LASER, n, n)), names)
    kept = []
    for name, body in zip(names, bodies):
        if not body:
            continue
        z = zipfile.ZipFile(io.BytesIO(body))
        part = lambda end: z.read(next(n for n in z.namelist() if n.endswith(end)))
        if b"Transverse_Mercator" not in part(".prj") or b"WGS_1984" in part(".prj"):
            continue  # in another coordinate system
        dbf = part(".dbf")
        n_rows, first, width = struct.unpack("<IHH", dbf[4:12])
        at, fields = 1, {}
        for o in range(32, first - 1, 32):
            key = dbf[o : o + 11].split(b"\0")[0].decode().lower().replace("_", "")
            fields[key] = slice(at, at + dbf[o + 16])
            at += dbf[o + 16]
        rows = (dbf[first + i * width : first + (i + 1) * width] for i in range(n_rows))
        box = around([[float(r[fields[k]]) for k in ("minx", "miny", "maxx", "maxy")] for r in rows])
        kept.append((name, box))
    return sorted(kept, key=lambda k: (-int(k[0][2:4]), k[0]))


def main():
    folder = sys.argv[1]
    os.makedirs(folder, exist_ok=True)
    with concurrent.futures.ThreadPoolExecutor(8) as pool:
        print("static const provider_tile_index_t k_laser[] = {")
        for name, box in laser_surveys(folder, pool):
            print('    LASER("%s", %s),' % (name, numbers(box)[1:-1]))
        print("};\n\nstatic const provider_survey_t k_photos[] = {")
        for path, scale, box in photo_surveys(folder, pool):
            print('    PHOTOS("%s", %d, %s),' % (path.split("/rgbnir")[0], scale, numbers(box)[1:-1]))
        print("};")


main()
