#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Antoine Durand
"""Run the roof pipeline on the IGN/EuroSDR LoD2 benchmark and write its CityJSON files.

  lod2_benchmark.py --data lod2-benchmark --bin build/dioramap-processor --out /tmp/lod2 --jobs 4

--data holds lidar/<area>.laz and footprints/<area>.gpkg, downloaded when missing. --out gets <area>.city.json and
<area>.report.json. Pipeline results are kept in <out>/work, so a second run only does
what is missing; --redo starts over.
"""
import argparse
import json
import os
import shutil
import struct
import subprocess
import sys
import time
import urllib.request
from collections import Counter
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import laspy
import numpy as np
import pyogrio
import shapely
import shapely.affinity

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path[:0] = [str(HERE), str(ROOT / "tests/roof-truth")]
import check
import solid
from graph import CORNERS, HOLES, PATHS, PLANES, inline_items, read_flats, read_planes

AREAS = ("periurban1", "periurban2", "urban1", "urban2")
ARTIFACTS = ("closed-roof-graph", "roof-outlines-graph", "building-local-frames")
PIPELINE = ROOT / "pipelines/smoke/v7.json"
SOURCE = "https://lod2bench.maps.science"
MARGIN_M = 5.0              # ground kept around a footprint
EDGE_M = 0.3                # everything else kept around it: the footprint is the exact roof outline,
                            # and the houses next door would only cost time
BUILDING, GROUND = 6, 2
MOST_POINTS = 50_000        # LiDAR of a larger building is thinned out to this
TILED_POINTS = 140_000      # above this, thinning loses whole roofs: the building is run in tiles
RETRY_POINTS = 25_000       # for a second try after a failure
MIN_POINTS = 30             # building points needed inside a footprint
OFF_M = 0.3                 # a LiDAR point further than this from the roof is not explained by it
SPARSE_M2 = 1               # building points per m2 a building must have for roofs from the pipeline
SEEN_POINTS = 5             # a roof with fewer points on it is an extrapolation
SHED_M = 2.5                # roof height where the LiDAR says nothing
STEEPEST = 6.0              # a "roof" steeper than this (80 degrees) is a wall
ROOF_REACH_M = 3.0          # a roof may leave the range of LiDAR heights by this much


def download(data, area):
    """Fetch the files of an area that are not there yet."""
    for name in (f"lidar/{area}.laz", f"footprints/{area}.gpkg"):
        path = data / name
        if not path.exists():
            path.parent.mkdir(parents=True, exist_ok=True)
            print(f"downloading {name}", flush=True)
            part = path.with_suffix(".part")
            urllib.request.urlretrieve(f"{SOURCE}/{name}", part)
            part.rename(path)


def read_footprints(path):
    """[(name, polygon)], one per building of the file."""
    frame = pyogrio.read_dataframe(path, read_geometry=True, use_arrow=False)
    ids = [str(v) for v in (frame["BU_id"] if "BU_id" in frame else frame.index)]
    parts = [(n, p) for n, g in zip(ids, frame.geometry) for p in solid.polygons(shapely.make_valid(shapely.force_2d(g)))]
    # A building in several parts has several footprints with one name.
    count, seen, out = Counter(n for n, _ in parts), Counter(), []
    for name, p in parts:
        seen[name] += 1
        out.append((name if count[name] == 1 else f"{name}_{seen[name]}", p))
    if len({n for n, _ in out}) != len(out):
        raise SystemExit(f"{path}: footprint names are not unique")
    return out


def cells_index(xy, size=10.0):
    """Points sorted by map square, to cut a window out of a large cloud quickly."""
    lo = xy.min(0)
    ij = ((xy - lo) // size).astype(np.int64)
    wide = ij[:, 0].max() + 1
    key = ij[:, 1] * wide + ij[:, 0]
    order = np.argsort(key, kind="stable")
    return lo, size, wide, order, key[order]


def window(index, xy, box):
    lo, size, wide, order, key = index
    i0, j0 = np.maximum((np.array(box[:2]) - lo) // size, 0).astype(int)
    i1, j1 = ((np.array(box[2:]) - lo) // size).astype(int)
    i1 = min(i1, wide - 1)
    if i1 < i0 or j1 < j0:
        return np.empty(0, int)
    got = [order[np.searchsorted(key, j * wide + i0):np.searchsorted(key, j * wide + i1, "right")] for j in range(j0, j1 + 1)]
    k = np.concatenate(got)
    p = xy[k]
    return np.sort(k[(p[:, 0] >= box[0]) & (p[:, 1] >= box[1]) & (p[:, 0] <= box[2]) & (p[:, 1] <= box[3])])


def write_case(folder, footprint, pts, name="case", most=MOST_POINTS):
    """One building as a pipeline test case (see v7-load-real-test-case.c)."""
    n = len(pts["xyz"])
    if n > most:
        keep = np.sort(np.random.default_rng(1).choice(n, most, replace=False))
        pts = {k: v[keep] for k, v in pts.items()}
    folder.mkdir(parents=True, exist_ok=True)
    cx, cy = (round(v, 2) for v in footprint.centroid.coords[0])
    n = len(pts["xyz"])
    local = np.c_[pts["xyz"][:, 0] - cx, pts["xyz"][:, 2], cy - pts["xyz"][:, 1]].astype("<f4")
    (folder / f"{name}.bin").write_bytes(
        b"TCBD" + struct.pack("<HIHI", 2, n, 0b1111, 0) + local.tobytes() + pts["cls"].astype("u1").tobytes()
        + pts["angle"].astype("<f4").tobytes() + pts["strip"].astype("<u2").tobytes()
        + pts["ret"].astype("u1").tobytes() + pts["nret"].astype("u1").tobytes())
    ring = list(footprint.exterior.coords)[:-1]
    (folder / f"{name}.json").write_text(json.dumps({
        "type": "real", "id": folder.name, "dataFile": f"{name}.bin",
        "footprint": [{"x": x - cx, "z": cy - y} for x, y in ring],
        "metadata": {"l93_center": {"x": cx, "y": cy}}}))


def tiles(footprint, points):
    """The footprint, cut into tiles when it has far more points than the pipeline gets at once."""
    if points <= TILED_POINTS:
        return [footprint]
    a, b, c, _ = np.array(footprint.minimum_rotated_rectangle.exterior.coords)[:4]
    side = np.sqrt(footprint.area * 2 * MOST_POINTS / points)
    n, m = (int(np.ceil(np.hypot(*v) / side)) for v in (b - a, c - b))
    u, v = (b - a) / n, (c - b) / m
    grid = [shapely.Polygon([a + i * u + j * v, a + (i + 1) * u + j * v, a + (i + 1) * u + (j + 1) * v, a + i * u + (j + 1) * v])
            for i in range(n) for j in range(m)]
    return [p for g in grid for p in solid.polygons(g.intersection(footprint)) if p.area > 5]


def run_pipeline(folder, binary, timeout, case):
    """None, or why it failed."""
    pipeline = json.loads(PIPELINE.read_text())
    pipeline["steps"] = [s for s in pipeline["steps"] if not s["step"].startswith(("v7-score", "v7-rooftop"))]
    pipeline["steps"][0]["params"]["spec"] = str(folder / f"{case}.json")
    (folder / "pipeline.json").write_text(json.dumps(pipeline))
    try:
        with open(folder / "log", "w") as log:
            rc = subprocess.run([binary, "batch", "--pipeline", str(folder / "pipeline.json"), "--input-json", "{}",
                                 "--produce", ",".join(ARTIFACTS), "--output-dir", str(folder / "out"),
                                 "--cache-dir", str(folder / "cache")], stdout=log, stderr=log, timeout=timeout).returncode
        return f"exit code {rc}" if rc else None
    except subprocess.TimeoutExpired:
        return f"stopped after {timeout:g} s"
    finally:
        shutil.rmtree(folder / "cache", ignore_errors=True)


def outlines_only(data):
    """A roof graph with its planes and outlines only: the rest is several 100 MB for a large hall."""
    blobs = []
    for blob in inline_items(data):
        count = struct.unpack_from("<I", blob, 12)[0]
        kept = [e for i in range(count) if (e := struct.unpack_from("<IIQQ", blob, 32 + 24 * i))[0] in (PLANES, CORNERS, PATHS, HOLES)]
        table, body = b"", b""
        for kind, flags, off, size in kept:
            table += struct.pack("<IIQQ", kind, flags, 32 + 24 * len(kept) + len(body), size)
            body += blob[off:off + size].ljust((size + 7) & ~7, b"\0")
        blob = blob[:12] + struct.pack("<I", len(kept)) + blob[16:32] + table + body
        blobs.append(struct.pack("<II", len(blob), 0) + blob)
    return struct.pack("<II", len(blobs), 0) + b"".join(blobs)


def reconstruct(job):
    """Run the pipeline on one building; leaves <folder>/<artifact>.bin or <folder>/failed."""
    folder, binary, timeout, keep = job
    t = time.time()
    why = run_pipeline(folder, binary, timeout, "case")
    if why:
        why = run_pipeline(folder, binary, timeout, "small") and why
        (folder / "retried").write_text(why or "")
    if why:
        (folder / "failed").write_text(why)
    else:
        for name in reversed(ARTIFACTS):        # the first one marks the building as done
            data = (folder / "out" / f"{name}.bin").read_bytes()
            (folder / f"{name}.bin").write_bytes(outlines_only(data) if name.endswith("-graph") else data)
    if not keep:
        for name in ("case.bin", "small.bin"):
            (folder / name).unlink()
    shutil.rmtree(folder / "out", ignore_errors=True)
    (folder / "seconds").write_text(f"{time.time() - t:.2f}")


def model_roofs(folder, xyz, origin):
    """Roofs in plan around `origin`, and the planes of all roofs the pipeline found.

    The closed shape comes first. The outlines it was made from cover roofs it left out.
    """
    lo, hi = np.percentile(xyz[:, 2], [1, 99.5]) + [-ROOF_REACH_M, ROOF_REACH_M]
    ox, oy = origin
    roofs, covered = [], shapely.Polygon()
    for name in ARTIFACTS[:2]:
        found = []
        for f in read_flats(folder / f"{name}.bin"):
            if f.kind != "roof" or f.area <= 0:
                continue
            n, z = f.n, f.outer[:, 2]
            if abs(n[2]) < 1 / np.hypot(1, STEEPEST) or z.max() > hi or z.min() < lo:
                continue
            a, b = -n[0] / n[2], -n[1] / n[2]
            move = [ox, oy]
            shape = shapely.make_valid(shapely.Polygon(f.outer[:, :2] - move, [np.asarray(h)[:, :2] - move for h in f.holes]))
            plane = (float(a), float(b), float(f.o[2] - a * (f.o[0] - ox) - b * (f.o[1] - oy)))
            found += [solid.Roof(q, plane) for q in solid.polygons(shape.difference(covered)) if q.area > 0.5]
        roofs += found
        covered = shapely.union_all([r.shape for r in roofs]).buffer(0.1)
    planes = []
    for flags, kind, n, d in read_planes(folder / f"{ARTIFACTS[1]}.bin"):
        if kind == "roof" and not flags & 1 and abs(n[2]) >= 1 / np.hypot(1, STEEPEST):
            here = float(-(d + n[0] * ox + n[1] * oy) / n[2])       # n . p + d = 0 in map coordinates
            if lo < here < hi + 100:        # height at the origin, which may lie well outside a steep roof
                planes.append((float(-n[0] / n[2]), float(-n[1] / n[2]), here))
    return roofs, planes


def seen(roofs, pts):
    """The roofs whose plane has LiDAR points on it, on this or another part of the same roof."""
    on = Counter()
    for r in roofs:
        x0, y0, x1, y1 = r.shape.bounds
        q = pts[(pts[:, 0] > x0) & (pts[:, 0] < x1) & (pts[:, 1] > y0) & (pts[:, 1] < y1)]
        q = q[np.abs(solid.height(r.plane, q[:, :2]) - q[:, 2]) < OFF_M]
        on[r.plane] += int(shapely.contains_xy(r.shape, q[:, 0], q[:, 1]).sum())
    return [r for r in roofs if on[r.plane] >= SEEN_POINTS]


def guess_height(xyz, cls, floor):
    """Roof height of a footprint without building points: mostly sheds classed as vegetation."""
    if not len(xyz):
        return floor + SHED_M
    ground = cls == GROUND
    if ground.mean() > 0.7:             # a deck or slab at street level
        return float(np.median(xyz[ground, 2]))
    base = np.median(xyz[ground, 2]) if ground.any() else floor
    for kinds in ((1, 65), (3, 4, 5)):  # unclassified first, then vegetation
        z = xyz[np.isin(cls, kinds), 2]
        z = z[z > base + 1.5]
        if len(z) >= 15 and np.median(z) < base + 4.5:
            return float(np.median(z))
    return float(base + SHED_M)


def finish(job):
    """Faces of one building, in its own frame, with how they were made."""
    folder, parts, footprint, xyz, cls, floor, details = job
    cx, cy = (round(v, 2) for v in footprint.centroid.coords[0])
    here = shapely.affinity.translate(footprint, -cx, -cy)
    pts = xyz - [cx, cy, 0]
    inside = shapely.contains_xy(here, pts[:, 0], pts[:, 1])
    every, kinds = pts[inside], cls[inside]
    pts = every[kinds == BUILDING]
    info = {"points": len(pts), "area_m2": round(footprint.area, 1), "source": "pipeline"}
    roofs, planes = [], []
    extra = []
    for sub, tile in parts:
        if (sub / "closed-roof-graph.bin").exists() and len(pts):
            found, flat = model_roofs(sub, pts, (cx, cy))
            roofs += [r for r in found if r.shape.intersects(here)]
            tile = shapely.affinity.translate(tile, -cx, -cy)
            extra += [(tile, p) for p in flat]
        if (sub / "failed").exists():
            info["pipeline_failed"] = (sub / "failed").read_text()
    roofs = seen(roofs, every[(kinds == BUILDING) | (kinds == 1)])      # some canopies are left unclassified
    if len(parts) > 1:
        info["tiles"] = len(parts)
        roofs, planes = solid.one_plane(roofs, extra, pts)
    else:
        planes = [p for _, p in extra]
    if not roofs and not planes:
        info["source"] = "lidar"        # plain roofs fitted to its LiDAR
    if len(pts) < SPARSE_M2 * footprint.area:       # outlines drawn from so few points are fiction
        info["source"], roofs, planes = "lidar", [], [(0.0, 0.0, float(np.median(pts[:, 2])))] if len(pts) else []
    guess = len(pts) < 5
    if guess:
        info["source"] = "guess"
        roofs, planes, pts = [], [(0.0, 0.0, guess_height(every, kinds, floor))], pts[:0]
    faces = []
    try:
        faces, filled = solid.build(here, roofs, floor, pts[::len(pts) // 200_000 + 1], planes, details)
    except Exception as e:              # a bad outline must not cost the whole area
        info["error"] = f"{type(e).__name__}: {e}"
    if not faces:
        plain = solid.plain_roof(pts) if len(pts) else (0.0, 0.0, guess_height(every, kinds, floor))
        info["source"] = "lidar" if len(pts) else "guess"
        faces, filled = solid.build(here, [], floor, pts, [plain])
    if not faces:
        info["source"] = "none"
        return info, []
    error, off = misfit(faces, pts)
    if info["source"] == "pipeline" and error > OFF_M:      # one plain roof may be much closer to the points
        plain, whole = solid.build(here, [], floor, pts, [solid.plain_roof(pts)])
        e, o = misfit(plain, pts) if plain else (error, off)
        if e < error / 2 or o < off - 0.1:
            info["source"], faces, filled = "lidar", plain, whole
    info["gap_m2"] = round(filled, 1)
    info["open_m"] = round(float(solid.open_edges(faces)), 3)
    info["roof_faces"] = sum(f.kind == "roof" for f in faces)
    info["height_error_m"], info["points_off"] = misfit(faces, pts)
    return info, [(f.kind, [[(round(x + cx, 3), round(y + cy, 3), z) for x, y, z in r] for r in (f.outer, *f.holes)])
                  for f in faces]


def misfit(faces, pts):
    """Median height difference between the LiDAR building points and the roof over them,
    and the share of points more than OFF_M away from it."""
    miss = []
    for f in faces:
        if f.kind == "roof":
            o = np.array(f.outer)
            inside = shapely.contains_xy(shapely.make_valid(shapely.Polygon(o[:, :2], [np.array(h)[:, :2] for h in f.holes])),
                                         pts[:, 0], pts[:, 1])
            m = o.mean(0)
            coef = np.linalg.lstsq(np.c_[o[:, :2] - m[:2], np.ones(len(o))], o[:, 2], rcond=None)[0]
            miss.append(np.abs(np.c_[pts[inside, :2] - m[:2], np.ones(inside.sum())] @ coef - pts[inside, 2]))
    miss = np.concatenate(miss) if miss else np.empty(0)
    return (round(float(np.median(miss)), 3), round(float((miss > OFF_M).mean()), 3)) if len(miss) else (None, None)


def cityjson(buildings, geometry="MultiSurface"):
    """`buildings`: {name: (info, faces)} with faces in map coordinates."""
    corners, index = [], {}
    low = np.min([c for _, fs in buildings.values() for _, rings in fs for r in rings for c in r], 0)
    low = np.floor(low)

    def corner(c):
        k = tuple(int(round(v * 1000)) for v in np.subtract(c, low))
        if k not in index:
            index[k] = len(corners)
            corners.append(k)
        return index[k]

    kinds = {"roof": "RoofSurface", "wall": "WallSurface", "ground": "GroundSurface"}
    objects = {}
    for name, (info, faces) in buildings.items():
        if not faces:
            continue
        shell = [[[corner(c) for c in ring] for ring in rings] for _, rings in faces]
        surfaces, values = [], []
        for kind, _ in faces:           # one entry per roof, one for all walls, one for the floor
            if kind == "roof" or {"type": kinds[kind]} not in surfaces:
                surfaces.append({"type": kinds[kind]})
                values.append(len(surfaces) - 1)
            else:
                values.append(surfaces.index({"type": kinds[kind]}))
        z = [c[2] for _, rings in faces for r in rings for c in r]
        objects[name] = {
            "type": "Building",
            "attributes": {"measuredHeight": round(max(z) - min(z), 2), "source": info["source"]},
            "geometry": [{"type": geometry, "lod": "2",
                          "boundaries": [shell] if geometry == "Solid" else shell,
                          "semantics": {"surfaces": surfaces, "values": [values] if geometry == "Solid" else values}}]}
    span = np.array(corners)
    extent = [*(span.min(0) / 1000 + low), *(span.max(0) / 1000 + low)]
    return {"type": "CityJSON", "version": "2.0",
            "transform": {"scale": [0.001] * 3, "translate": [float(v) for v in low]},
            "metadata": {"referenceSystem": check.CRS, "geographicalExtent": [round(float(v), 3) for v in extent]},
            "CityObjects": objects, "vertices": [list(c) for c in corners]}


def run_area(area, args):
    t0 = time.time()
    footprints = read_footprints(args.data / "footprints" / f"{area}.gpkg")
    if args.limit:
        footprints = footprints[::max(1, len(footprints) // args.limit)][:args.limit]
    las = laspy.read(args.data / "lidar" / f"{area}.laz")
    xyz = np.c_[np.asarray(las.x), np.asarray(las.y), np.asarray(las.z)]
    cls = np.asarray(las.classification)
    angle = np.asarray(las.scan_angle) * 0.006 if hasattr(las, "scan_angle") else np.asarray(las.scan_angle_rank)
    strip, ret, nret = (np.asarray(las[k]) for k in ("point_source_id", "return_number", "number_of_returns"))
    index = cells_index(xy := xyz[:, :2])
    print(f"{area}: {len(footprints)} footprints, {len(xyz):,} points, read in {time.time() - t0:.0f} s", flush=True)

    work = args.out / "work" / area
    if args.redo:
        shutil.rmtree(work, ignore_errors=True)
    todo, jobs = [], []
    for name, fp in footprints:
        folder = work / name.replace("/", "_")
        x0, y0, x1, y1 = fp.bounds
        k = window(index, xy, (x0 - MARGIN_M, y0 - MARGIN_M, x1 + MARGIN_M, y1 + MARGIN_M))
        ground = xyz[k[cls[k] == GROUND], 2]
        if len(ground) < 5:                     # dense blocks: the nearest street
            wide = window(index, xy, (x0 - 60, y0 - 60, x1 + 60, y1 + 60))
            ground = xyz[wide[cls[wide] == GROUND], 2]
        inside = k[cls[k] == BUILDING]
        inside = inside[shapely.contains_xy(fp, xyz[inside, 0], xyz[inside, 1])]
        low = xyz[inside, 2].min() - 3 if len(inside) else 0.0
        floor = round(float(np.percentile(ground, 5) if len(ground) >= 5 else low), 3)
        near = shapely.contains_xy(fp.buffer(EDGE_M), xyz[k, 0], xyz[k, 1])
        k = k[near | (cls[k] == GROUND)]
        parts = tiles(fp, len(inside))
        parts = [(folder / f"tile_{i}" if len(parts) > 1 else folder, p) for i, p in enumerate(parts)]
        jobs.append((folder, parts, fp, xyz[k], cls[k], floor, args.details))
        for sub, tile in parts:
            if (sub / "closed-roof-graph.bin").exists() or (sub / "failed").exists():
                continue
            if shapely.contains_xy(tile, xyz[inside, 0], xyz[inside, 1]).sum() < MIN_POINTS:
                continue
            j = k
            if len(parts) > 1:
                j = k[shapely.contains_xy(tile.buffer(EDGE_M), xyz[k, 0], xyz[k, 1])
                      | (cls[k] == GROUND) & shapely.contains_xy(tile.envelope.buffer(MARGIN_M), xyz[k, 0], xyz[k, 1])]
            pts = {"xyz": xyz[j], "cls": cls[j], "angle": angle[j], "strip": strip[j], "ret": ret[j], "nret": nret[j]}
            write_case(sub, tile, pts)
            write_case(sub, tile, pts, "small", RETRY_POINTS)
            todo.append((sub, str(args.bin.resolve()), args.timeout, args.keep))
    del las, xyz, xy, index
    todo.sort(key=lambda j: -(j[0] / "case.bin").stat().st_size)
    with ProcessPoolExecutor(args.jobs) as pool:
        for i, _ in enumerate(pool.map(reconstruct, todo), 1):
            if i % 50 == 0 or i == len(todo):
                print(f"  {i}/{len(todo)} buildings, {time.time() - t0:.0f} s", flush=True)
        results = list(pool.map(finish, jobs, chunksize=4))
    buildings = {name: r for (name, _), r in zip(footprints, results)}
    text = json.dumps(cityjson(buildings, args.geometry), separators=(",", ":"))
    (args.out / f"{area}.city.json").write_text(text)
    (args.out / f"{area}.report.json").write_text(json.dumps({n: i for n, (i, _) in buildings.items()}, indent=1))
    summary(area, [i for i, _ in buildings.values()])
    problems = check.check(json.loads(text), dict(footprints))
    print("\n".join(problems[:20] + [f"{area}: {len(problems)} problems in the file"]))
    return len(problems)


def summary(area, infos):
    done = [i for i in infos if i["source"] != "none"]
    n = {s: sum(i["source"] == s for i in infos) for s in ("pipeline", "lidar", "guess", "none")}
    errors = [i["height_error_m"] for i in done if i["height_error_m"] is not None]
    print(f"{area}: {len(infos)} footprints: {n['pipeline']} from the pipeline, {n['lidar']} with a plain roof fitted to the LiDAR, {n['guess']} at a guessed height, "
          f"{n['none']} left out; {sum(i['open_m'] > 0 for i in done)} not closed; "
          f"{sum('pipeline_failed' in i for i in infos)} pipeline failures; "
          f"{sum(i['gap_m2'] for i in done) / max(1e-9, sum(i['area_m2'] for i in done)):.1%} of the area had no roof; "
          f"median height error {np.median(errors) if errors else float('nan'):.2f} m")


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--data", type=Path, required=True)
    p.add_argument("--bin", type=Path, required=True)
    p.add_argument("--out", type=Path, required=True)
    p.add_argument("--area", action="append", help="default: the four areas")
    p.add_argument("--jobs", type=int, default=os.cpu_count())
    p.add_argument("--timeout", type=float, default=150, help="seconds per try")
    p.add_argument("--limit", type=int, help="only this many buildings, spread over the area")
    p.add_argument("--geometry", choices=("MultiSurface", "Solid"), default="MultiSurface")
    p.add_argument("--details", action="store_true", help="keep chimneys and dormers, which the benchmark's LoD2 leaves out")
    p.add_argument("--keep", action="store_true", help="keep the pipeline's input, to look into a building")
    p.add_argument("--redo", action="store_true", help="start over, needed after a change to the pipeline")
    args = p.parse_args()
    args.out = args.out.resolve()
    args.out.mkdir(parents=True, exist_ok=True)
    problems = 0
    for area in args.area or AREAS:
        if area in AREAS:
            download(args.data, area)
        problems += run_area(area, args)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
