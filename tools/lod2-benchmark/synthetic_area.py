#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Antoine Durand
"""Write a benchmark area made of synthetic houses, with its exact answer.

  synthetic_area.py --data /tmp/synthetic --random 24 --seed 5

Writes lidar/synthetic.laz, footprints/synthetic.gpkg and truth/synthetic.city.json, the
three things a benchmark area has, one of which IGN keeps to itself for the real areas.
"""
import argparse
import json
import sys
from pathlib import Path

import laspy
import numpy as np
import pyogrio.raw
import shapely
import shapely.affinity

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE.parents[1] / "tests/roof-truth")]
import solid
from houses import catalogue, random_houses
from lod2_benchmark import cityjson
from scan import scan
from surface import flats

ORIGIN = np.array([892000.0, 6247000.0, 0.0])
STEP_M = 60.0


def truth(house):
    """Roofs seen from above, cut to one closed building on the roof outline."""
    roofs = []
    for f in flats(house.faces):
        if f.kind == "roof" and abs(f.n[2]) > 0.05:
            a, b = -f.n[0] / f.n[2], -f.n[1] / f.n[2]
            shape = shapely.make_valid(shapely.Polygon(f.outer[:, :2], [np.asarray(h)[:, :2] for h in f.holes]))
            roofs += [solid.Roof(p, (float(a), float(b), float(f.o[2] - a * f.o[0] - b * f.o[1]))) for p in solid.polygons(shape)]
    plan = shapely.union_all([r.shape for r in roofs], grid_size=0.001)
    footprint = max(solid.polygons(plan), key=lambda p: p.area)
    faces, _ = solid.build(footprint, roofs, 0.0)
    return footprint, faces


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--data", type=Path, required=True)
    p.add_argument("--random", type=int, help="random houses instead of the 24 of the roof shape check")
    p.add_argument("--seed", type=int, default=1)
    args = p.parse_args()
    houses = list((random_houses(args.random, args.seed) if args.random else catalogue()).values())
    side = int(np.ceil(np.sqrt(len(houses))))
    clouds, names, shapes, answer = [], [], [], {}
    for i, h in enumerate(houses):
        move = ORIGIN + [STEP_M * (i % side), STEP_M * (i // side), 0]
        pos, cls, angle, strip = scan(h, args.seed)
        clouds.append(np.c_[pos + move, cls, angle, strip])
        footprint, faces = truth(h)
        names.append(h.name)
        shapes.append(shapely.affinity.translate(footprint, *move[:2]))
        answer[h.name] = {"source": "truth"}, [(f.kind, [[tuple(np.round(np.add(c, move), 3)) for c in r]
                                                        for r in (f.outer, *f.holes)]) for f in faces]
    for d in ("lidar", "footprints", "truth"):
        (args.data / d).mkdir(parents=True, exist_ok=True)
    c = np.concatenate(clouds)
    las = laspy.LasData(laspy.LasHeader(point_format=6, version="1.4"))
    las.header.scales, las.header.offsets = [0.001] * 3, ORIGIN
    las.x, las.y, las.z = c[:, 0], c[:, 1], c[:, 2]
    las.classification = c[:, 3].astype(np.uint8)
    las.scan_angle = np.round(c[:, 4] / 0.006).astype(np.int16)
    las.point_source_id = c[:, 5].astype(np.uint16)
    las.return_number = las.number_of_returns = np.ones(len(c), np.uint8)
    las.write(args.data / "lidar/synthetic.laz")
    pyogrio.raw.write(args.data / "footprints/synthetic.gpkg", shapely.to_wkb(np.array(shapes)),
                      [np.array(names, dtype=object)], ["BU_id"], geometry_type="Polygon", crs="EPSG:2154", driver="GPKG")
    (args.data / "truth/synthetic.city.json").write_text(json.dumps(cityjson(answer)))
    print(f"{len(houses)} houses, {len(c):,} points")


if __name__ == "__main__":
    main()
