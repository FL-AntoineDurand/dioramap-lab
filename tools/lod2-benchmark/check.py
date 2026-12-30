#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Antoine Durand
"""Check a benchmark file: the CityJSON format, the shape of every building, and the footprints.

  check.py urban1.city.json --footprints lod2-benchmark/footprints/urban1.gpkg
  check.py synthetic.city.json --truth truth/synthetic.city.json

Prints one line per problem and exits with 1 if there is any. lod2_benchmark.py runs it on
every file it writes.
"""
import argparse
import json
import sys
from collections import Counter
from pathlib import Path

import jsonschema
import numpy as np
import shapely

SCHEMA = Path(__file__).resolve().parent / "schema/cityjson.min.schema.json"
CRS = "https://www.opengis.net/def/crs/EPSG/0/2154"
FLAT_M = 0.03           # distance of a corner from the plane of its face
OUTLINE_M = 0.05        # distance of the outline from the footprint
SCORER_M = 0.10         # roof height as PyScoring reads it, against the real one
PIXEL_M = 0.2           # as in PyScoring


def plane(ring):
    """(point, unit normal) of a 3D ring, the normal on the side it runs counter-clockwise."""
    q = ring - ring.mean(0)
    n = np.cross(q, np.roll(q, -1, 0)).sum(0)
    return ring.mean(0), n / max(np.linalg.norm(n), 1e-12)


def scorer_corners(ring):
    """The three corners PyScoring takes the plane of a roof from (getThreeGoodCorners)."""
    if len(ring) == 3:
        return ring
    a, c = np.roll(ring, 1, 0) - ring, np.roll(ring, -1, 0) - ring
    angle = np.degrees(np.arctan2(c[:, 1], c[:, 0]) - np.arctan2(a[:, 1], a[:, 0])) % 360
    good = ring[(angle <= 175) | (angle >= 185)]
    out = [good[k] for k in range(len(good)) if k == 0 or np.hypot(*(good[k] - good[k - 1])[:2]) > 0.01]
    return np.array(out[:3])


def outline(rings):
    return shapely.make_valid(shapely.Polygon(rings[0][:, :2], [r[:, :2] for r in rings[1:]]))


def read(doc):
    """{name: [(surface type, [rings as (n, 3) arrays])]}. A solid gives its outer shell."""
    at = np.array(doc["vertices"], float) * doc["transform"]["scale"] + doc["transform"]["translate"]
    out = {}
    for name, obj in doc["CityObjects"].items():
        out[name] = []
        for g in obj.get("geometry", []):
            faces, values = g["boundaries"], g["semantics"]["values"]
            if g["type"] == "Solid":
                faces, values = faces[0], values[0]
            out[name] += [(g["semantics"]["surfaces"][v]["type"], [at[r] for r in f]) for f, v in zip(faces, values)]
    return out


def check_format(doc):
    errors = jsonschema.validators.validator_for(json.loads(SCHEMA.read_text()))(json.loads(SCHEMA.read_text())).iter_errors(doc)
    out = [f"schema: {'/'.join(map(str, e.absolute_path))[:80]}: {e.message[:120]}" for e in errors]
    if out:
        return out              # the rest would trip over it
    if doc["version"] != "2.0":
        out.append(f"version is {doc['version']}, not 2.0")
    if doc.get("metadata", {}).get("referenceSystem") != CRS:
        out.append("coordinates are not declared as Lambert-93 (EPSG:2154)")
    if not doc["CityObjects"]:
        return out + ["no buildings"]
    count = len(doc["vertices"])
    used = set()
    for name, obj in doc["CityObjects"].items():
        geometry = obj.get("geometry", [])
        if obj["type"] != "Building" or len(geometry) != 1 or geometry[0].get("lod") != "2":
            out.append(f"{name}: must be one Building with one LoD 2 geometry")
            continue
        g = geometry[0]
        if g["type"] not in ("MultiSurface", "Solid") or "semantics" not in g:
            out.append(f"{name}: must be a MultiSurface or a Solid with semantics")
            continue
        faces, values = g["boundaries"], g["semantics"]["values"]
        if g["type"] == "Solid":
            if len(faces) != 1 or len(values) != 1:
                out.append(f"{name}: solid with inner shells")
                continue
            faces, values = faces[0], values[0]
        if len(faces) != len(values) or any(v is None or not 0 <= v < len(g["semantics"]["surfaces"]) for v in values):
            out.append(f"{name}: not exactly one semantic surface per face")
        index = [i for f in faces for r in f for i in r]
        if min(index, default=0) < 0 or max(index, default=0) >= count:
            out.append(f"{name}: corner number out of range")
        used.update(index)
    if out:
        return out
    if len(used) != count:
        out.append(f"{count - len(used)} corners are not used")
    if len({tuple(v) for v in doc["vertices"]}) != count:
        out.append("corners are listed twice")
    at = np.array(doc["vertices"]) * doc["transform"]["scale"] + doc["transform"]["translate"]
    if np.abs(np.r_[at.min(0), at.max(0)] - doc["metadata"].get("geographicalExtent", [np.inf] * 6)).max() > 0.002:
        out.append("geographicalExtent does not match the corners")
    return out


def check_building(faces):
    out = []
    kinds = Counter(k for k, _ in faces)
    for k in ("RoofSurface", "WallSurface", "GroundSurface"):
        if not kinds.pop(k, 0):
            out.append(f"no {k}")
    if kinds:
        out.append(f"unexpected surfaces: {', '.join(kinds)}")
    edges, volume = Counter(), 0.0
    for kind, rings in faces:
        for ring in rings:
            keys = [tuple(c) for c in np.round(ring * 1000).astype(np.int64).tolist()]
            if len(set(keys)) < 3 or len(set(keys)) != len(keys):
                out.append(f"{kind} with a corner used twice or fewer than 3 corners")
            edges.update(zip(keys, keys[1:] + keys[:1]))
        if kind != "WallSurface" and not shapely.is_valid(shapely.Polygon(rings[0][:, :2])):
            out.append(f"{kind} with an outline that crosses itself")
        p, n = plane(rings[0])
        off = max(np.abs((r - p) @ n).max() for r in rings)
        if off > FLAT_M:
            out.append(f"{kind} is not flat, {off:.2f} m off")
        if kind == "RoofSurface" and n[2] < 0.05:
            out.append("roof does not face up")
        if kind == "GroundSurface" and n[2] > -0.999:
            out.append("floor is not level or does not face down")
        # On a short wall the 1 mm grid alone can turn the normal, so measure the tilt in metres.
        if kind == "WallSurface" and abs(n[2]) * np.ptp(rings[0][:, 2]) > 0.02:
            out.append("wall is not vertical")
        if kind == "RoofSurface" and outline(rings[:1]).area > PIXEL_M ** 2 and n[2] >= 0.05:
            c = scorer_corners(rings[0])
            m = np.cross(c[1] - c[0], c[2] - c[0]) if len(c) == 3 else np.zeros(3)
            if abs(m[2]) < 1e-9:
                out.append("PyScoring would stop: the first corners of a roof are in line")
            else:
                z = c[0][2] - (rings[0][:, :2] - c[0][:2]) @ m[:2] / m[2]
                if np.abs(z - rings[0][:, 2]).max() > SCORER_M:
                    out.append(f"PyScoring would misread a roof by {np.abs(z - rings[0][:, 2]).max():.2f} m")
    centre = faces[0][1][0][0]
    for _, rings in faces:
        for r in rings:
            q = r - centre
            volume += np.cross(q[1:-1] - q[0], q[2:] - q[0]).sum(0) @ q[0] / 6
    loose = sum(max(0, n - edges[b, a]) for (a, b), n in edges.items())
    if loose:
        out.append(f"not closed, {loose} loose edges")
    elif volume <= 0:
        out.append("inside out")
    return out


def check_footprints(buildings, footprints):
    out = [f"{n}: footprint without a building" for n in footprints if n not in buildings]
    out += [f"{n}: building without a footprint" for n in buildings if n not in footprints]
    for name in footprints.keys() & buildings.keys():
        want = footprints[name]
        for kind in ("RoofSurface", "GroundSurface"):
            shapes = [outline(r) for k, r in buildings[name] if k == kind]
            got = shapely.union_all(shapes)
            wrong = got.symmetric_difference(want).buffer(-OUTLINE_M).area
            twice = sum(s.area for s in shapes) - got.area
            if wrong > 0.01 or twice > max(0.05, 0.002 * want.area):
                out.append(f"{name}: {kind} does not fill the footprint once ({wrong:.2f} m2 wrong, {twice:.2f} m2 twice)")
    return out


def heights(faces, x, y):
    z = np.full(len(x), np.nan)
    for kind, rings in faces:
        if kind == "RoofSurface":
            p, n = plane(rings[0])
            i = shapely.contains_xy(outline(rings), x, y)
            z[i] = p[2] - (np.c_[x[i], y[i]] - p[:2]) @ n[:2] / n[2]
    return z


def compare(buildings, truth):
    """{name: (height RMSE in m, roofs, true roofs)}"""
    out = {}
    for name in truth.keys() & buildings.keys():
        x0, y0, x1, y1 = shapely.union_all([outline(r) for k, r in truth[name] if k == "RoofSurface"]).bounds
        x, y = (g.ravel() for g in np.meshgrid(np.arange(x0 + PIXEL_M / 2, x1, PIXEL_M), np.arange(y0 + PIXEL_M / 2, y1, PIXEL_M)))
        d = heights(buildings[name], x, y) - heights(truth[name], x, y)
        count = [sum(k == "RoofSurface" for k, _ in b[name]) for b in (buildings, truth)]
        out[name] = float(np.sqrt(np.nanmean(d ** 2))), *count
    return out


def check(doc, footprints=None):
    """All problems of a file, as text. `footprints`: {name: polygon}."""
    out = check_format(doc)
    if out:
        return out
    buildings = read(doc)
    for name, faces in buildings.items():
        out += [f"{name}: {p}" for p in check_building(faces)]
    return out + (check_footprints(buildings, footprints) if footprints is not None else [])


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("file", type=Path)
    p.add_argument("--footprints", type=Path)
    p.add_argument("--truth", type=Path, help="the exact answer, for a synthetic area")
    p.add_argument("--max-rmse", type=float, default=0.3, help="highest mean height RMSE against --truth, in metres")
    args = p.parse_args()
    footprints = None
    if args.footprints:
        from lod2_benchmark import read_footprints
        footprints = dict(read_footprints(args.footprints))
    doc = json.loads(args.file.read_text())
    problems = check(doc, footprints)
    if args.truth and not problems:
        got = compare(read(doc), truth := read(json.loads(args.truth.read_text())))
        problems += [f"{n}: missing" for n in truth if n not in got]
        for n, (rmse, roofs, want) in sorted(got.items()):
            print(f"{n:24s} height RMSE {rmse:.2f} m, {roofs} roofs of {want}")
        mean = np.mean([r[0] for r in got.values()])
        print(f"mean height RMSE {mean:.3f} m")
        if not mean <= args.max_rmse:
            problems.append(f"mean height RMSE {mean:.2f} m is above {args.max_rmse} m")
    print("\n".join(problems + [f"{args.file.name}: {len(doc.get('CityObjects', {}))} buildings, {len(problems)} problems"]))
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
