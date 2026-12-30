#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Antoine Durand
"""Print the map of terrain files of steps/providers/ca-nb.c.

New Brunswick publishes its terrain model in files of 10 km by 10 km, each in the
folder of the survey it was made from. One letter per file, north row first.

    python3 -I tools/providers/ca-nb-terrain.py
"""
import collections
import json
import re
import urllib.request

INDEX = (
    "https://geonb.snb.ca/arcgis/rest/services/GeoNB_SNB_NBDEMgrid/MapServer/0"
    "/query?where=1%3D1&outFields=FILE_URL&returnGeometry=false&f=json"
)
NAME = re.compile(r"^(https://.*/)elevation/(.*_)(\d{7})_(\d{7})\.tif$")


def main():
    with urllib.request.urlopen(INDEX, timeout=60) as r:
        urls = [f["attributes"]["FILE_URL"] or "" for f in json.load(r)["features"]]
    files = {}
    for m in filter(None, map(NAME.match, sorted(urls))):
        files[int(m[3]) // 10000, int(m[4]) // 10000] = m[2]  # the newest folder wins
    folders = [f for f, _ in collections.Counter(files.values()).most_common()]
    xs, ys = ([k[i] for k in files] for i in (0, 1))
    print("// west", min(xs) * 10000, "north", (max(ys) + 1) * 10000)
    for f in folders:
        print('    "%s",' % f)
    for y in range(max(ys), min(ys) - 1, -1):
        row = (files.get((x, y)) for x in range(min(xs), max(xs) + 1))
        print('    "%s",' % "".join(chr(ord("a") + folders.index(f)) if f else "." for f in row))


if __name__ == "__main__":
    main()
