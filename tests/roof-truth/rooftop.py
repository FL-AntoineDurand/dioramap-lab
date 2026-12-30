#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Antoine Durand
"""Check v7-rooftop-objects on synthetic houses with chimneys, units and trees.

  rooftop.py --bin build/dioramap-processor --out /tmp/rooftop --random 24 --seed 1 --jobs 4

Every object is an exact box. It counts as found when a box of the pipeline overlaps it in
plan, and as `in model` when the closed shape already carries a roof at its top. Boxes that
match nothing are false. Trees hang over some roofs, half of them classed as unclassified like
in countries without a vegetation class. Dormers are roof, not objects.
"""
import argparse
import json
import math
import shutil
import struct
import subprocess
import sys
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np
import shapely
from PIL import Image, ImageDraw, ImageFont
from shapely import affinity
from shapely.geometry import Point, box

import render
from graph import inline_items, read_flats
from houses import House, flat, gable, random_houses, random_wings
from scan import scan, write_case
from surface import Flat, flats

PIPELINE = Path(__file__).resolve().parents[2] / "pipelines/smoke/v7.json"
ARTIFACTS = "rooftop-objects", "closed-roof-graph"
KINDS = "object", "roof part", "see-through", "in model"
COLOURS = {"object": (150, 60, 200), "roof part": (240, 170, 40), "see-through": (120, 200, 120), "in model": (230, 90, 170)}
MATCH = 0.2         # overlap in plan (shared / joint area) from which a box is the object
BLUR = 0.08, 0.10    # flight strips do not match exactly, and a pulse is 20 to 50 cm wide on the roof. Small objects suffer
UNCLASSIFIED, BUILDING, VEGETATION = 1, 6, 5


def rectangle(x, y, w, l, angle):
    return affinity.translate(affinity.rotate(box(-w / 2, -l / 2, w / 2, l / 2), angle, origin=(0, 0), use_radians=True), x, y)


def box_flats(plan, z0, z1):
    ring = np.array(plan.exterior.coords)[:-1]
    if not plan.exterior.is_ccw:
        ring = ring[::-1]
    lo, hi = (np.c_[ring, np.full(4, z)] for z in (z0, z1))
    return [Flat("object", hi)] + [Flat("object", [lo[i], lo[(i + 1) % 4], hi[(i + 1) % 4], hi[i]]) for i in range(4)]


class Thing:
    """A solid box on the roof."""

    def __init__(self, kind, plan, z0, z1, cls):
        self.kind, self.plan, self.top, self.cls = kind, plan, z1, cls
        self.faces = box_flats(plan, z0, z1)

    def hit(self, origin, ray, rng):
        return np.min([f.hit(origin, ray) for f in self.faces], axis=0)


class Tree:
    """An ellipsoid of leaves: rays stop at a random depth, or pass."""
    kind = "tree"

    def __init__(self, centre, radius, cls, depth=1.2):
        self.centre, self.radius, self.cls, self.depth = np.array(centre), np.array(radius), cls, depth
        self.top = centre[2] + radius[2]

    def hit(self, origin, ray, rng):
        o, r = (origin - self.centre) / self.radius, ray / self.radius
        a, b, c = r @ r, o @ r, (o * o).sum(1) - 1
        inner = b * b - a * c
        root = np.sqrt(np.maximum(inner, 0))
        t = (-b - root) / a + rng.exponential(self.depth, len(o))
        return np.where((inner > 0) & (t < (-b + root) / a), t, np.inf)


def with_trees(house, seed):
    """One to three trees that hang over the edge of the roof."""
    rng = np.random.default_rng(seed)
    for _ in range(int(rng.integers(1, 4))):
        edge = house.outline.exterior.interpolate(rng.random(), normalized=True)
        r = rng.uniform(1.2, 2.5)
        house.things.append(Tree((edge.x, edge.y, rng.uniform(5, 9)), (r, r, rng.uniform(1.2, 2.5)), VEGETATION))


# ── houses ───────────────────────────────────────────────────────────────────

def roof_height(faces, x, y):
    z = [f.o[2] - ((x - f.o[0]) * f.n[0] + (y - f.o[1]) * f.n[1]) / f.n[2] for f in faces
         if f.kind == "roof" and shapely.contains_xy(f.plan, x, y)]
    return max(z) if z else None


def with_things(house, rng):
    """Put one to five objects on the roof, and a tree over every third house."""
    pick = lambda lo, hi: float(rng.uniform(lo, hi))
    faces = flats(house.faces)
    for f in faces:
        if f.kind == "roof":
            f.plan = shapely.Polygon(f.outer[:, :2], [np.asarray(h)[:, :2] for h in f.holes])
    roofs = [f for f in faces if f.kind == "roof"]
    share = np.array([f.area for f in roofs]) / sum(f.area for f in roofs)
    taken = []
    wanted = int(rng.integers(1, 6))
    for _ in range(20 * wanted):
        if len(taken) == wanted:
            break
        f = roofs[rng.choice(len(roofs), p=share)]
        level = abs(f.n[2]) > 0.995
        if level and rng.random() < 0.7:
            kind, w, l, h = "unit", pick(0.8, 2.2), pick(0.8, 2.6), pick(0.7, 1.8)
        else:
            kind, w, l, h = "chimney", pick(0.45, 0.9), pick(0.5, 1.8), pick(0.7, 1.9)
        x0, y0, x1, y1 = f.plan.bounds
        x, y = pick(x0, x1), pick(y0, y1)
        side = max(np.diff(np.vstack([f.outer, f.outer[:1]]), axis=0)[:, :2], key=np.linalg.norm)
        plan = rectangle(x, y, l, w, math.atan2(side[1], side[0]) + (math.pi / 2 if rng.random() < 0.3 else 0))
        corners = [roof_height(roofs, *p) for p in list(plan.exterior.coords)[:4] + [(x, y)]]
        if None in corners or max(corners) - min(corners) > 1.5 or any(plan.distance(t.plan) < 0.8 for t in taken):
            continue
        if not house.outline.buffer(-0.5).contains(plan):
            continue
        # A box must not touch a higher part of the house.
        if any(q.kind == "wall" and shapely.LineString(q.outer[:, :2]).distance(plan) < 0.3 and q.outer[:, 2].max() > max(corners) + 0.1
               for q in faces):
            continue
        thing = Thing(kind, plan, min(corners) - 0.5, corners[4] + h, UNCLASSIFIED if rng.random() < 0.3 else BUILDING)
        thing.height = h
        taken.append(thing)
    house.things, house.blur = list(taken), BLUR
    if rng.random() < 0.35:
        edge = house.outline.exterior.interpolate(rng.random(), normalized=True)
        z = roof_height(roofs, *house.outline.representative_point().coords[0]) or 5.0
        r = pick(1.5, 3.0)
        house.things.append(Tree((edge.x, edge.y, z + pick(0.5, 3.0)), (r, r, pick(1.2, 2.5)),
                                 UNCLASSIFIED if rng.random() < 0.5 else VEGETATION))
    return house


def random_rooftops(count, seed):
    rng = np.random.default_rng(seed)
    pick = lambda lo, hi: float(rng.uniform(lo, hi))
    plain, wings = list(random_houses(count, seed).values()), list(random_wings(count, seed).values())
    out = []
    for k in range(count):
        if k % 4 == 0:
            house = House("", [flat(pick(10, 16), pick(12, 22), pick(4, 9), deg=pick(0, 90))])
        elif k % 4 == 1:
            w, deg, e = pick(8.5, 10), pick(0, 90), pick(3, 5)
            t = math.radians(deg)
            blocks = [gable(w, 13, e, e + 3.9, deg=deg)]
            for y in (-3.5, 3.0):
                at = (math.cos(t) * 2.4 - math.sin(t) * y, math.sin(t) * 2.4 + math.cos(t) * y)
                blocks.append(gable(2.0, 4.0, e + 2.1, e + 3.1, at=at, deg=deg + 90, overhang=0.15))
            house = House("", blocks)
        else:
            house = plain[k] if k % 4 == 2 else wings[k]
        house.name = f"rooftop-{seed}-{k:02d}"
        out.append(with_things(house, rng))
    return out


# ── score ────────────────────────────────────────────────────────────────────

def read_boxes(path):
    """Boxes of all buildings. Layout: steps/v7/v7-rooftop-objects.c."""
    out = []
    for item in inline_items(Path(path).read_bytes()):
        if len(item) < 8:
            continue
        schema, n = struct.unpack_from("<II", item)
        assert schema == 1
        for i in range(n):
            _, kind, plane, points, x, y, z0, z1, a, b, angle, height = struct.unpack_from("<4I8d", item, 8 + 80 * i)
            out.append({"kind": KINDS[kind], "plane": plane, "points": points, "plan": rectangle(x, y, a, b, angle),
                        "size": (a, b), "z0": z0, "z1": z1, "height": height})
    return out


def overlap(a, b):
    return a.intersection(b).area / a.union(b).area


def score(house, boxes, model):
    solid = [t for t in house.things if isinstance(t, Thing)]
    free, found, lost = [b for b in boxes if b["kind"] in ("object", "in model")], [], []
    for t in solid:
        best = max(free, key=lambda b: overlap(b["plan"], t.plan), default=None)
        if best and overlap(best["plan"], t.plan) >= MATCH:
            free.remove(best)
            size = sorted(best["size"])
            true = sorted((math.dist(*list(t.plan.exterior.coords)[:2]), math.dist(*list(t.plan.exterior.coords)[1:3])))
            found.append({"kind": t.kind, "overlap": overlap(best["plan"], t.plan), "top": best["z1"] - t.top,
                          "size": [s - r for s, r in zip(size, true)]})
            continue
        x0, y0, x1, y1 = t.plan.bounds
        g = np.array([(x, y, t.top) for x in np.linspace(x0, x1, 8) for y in np.linspace(y0, y1, 8) if t.plan.contains(Point(x, y))])
        near = np.min([f.distance(g) for f in model if f.kind == "roof"], axis=0) < 0.35
        other = [b["kind"] for b in boxes if b["kind"] in ("roof part", "see-through") and overlap(b["plan"], t.plan) > MATCH]
        lost.append({"kind": t.kind, "why": "in model" if near.mean() > 0.4 else other[0] if other else "missed"})
    # A box on an object that already has one is a duplicate, and as wrong as any other.
    false = [{"points": b["points"], "size": [round(s, 1) for s in b["size"]], "height": round(b["height"], 1)} for b in free]
    return {"objects": len(solid), "found": found, "lost": lost, "false": false}


# ── pictures ─────────────────────────────────────────────────────────────────

def paint(faces, boxes, cam):
    """Model plus boxes, in their own colours."""
    render.COLOURS.update(COLOURS)
    extra = [Flat(b["kind"], f.outer) for b in boxes for f in box_flats(b["plan"], b["z0"], b["z1"])]
    return render.paint(list(faces) + extra, cam)


def picture(house, points, boxes, model, title):
    truth = flats(house.faces) + [Flat("object", f.outer) for t in house.things if isinstance(t, Thing) for f in t.faces]
    render.COLOURS.update(COLOURS)
    cam = render.camera(np.vstack([f.outer for f in truth]))
    pos, cls = points
    keep = cls != 2
    q = np.clip((pos[keep, 2:] - pos[keep, 2].min()) / np.ptp(pos[keep, 2]), 0, 1)
    heat = (np.array([60, 80, 200]) * (1 - q) + np.array([240, 120, 30]) * q).astype("u1")
    out = Image.new("RGB", (3 * render.W, render.H + render.TITLE), "white")
    for i, im in enumerate((render.draw(pos[keep], heat, cam), render.paint(truth, cam), paint(model, boxes, cam))):
        out.paste(im, (i * render.W, render.TITLE))
    ImageDraw.Draw(out).text((10, 7), title, font=ImageFont.load_default(18), fill=(120, 0, 0))
    return out


# ── run ──────────────────────────────────────────────────────────────────────

def run(job):
    house, args = job
    out = Path(args.out) / house.name
    scanned = out / f"{house.name}.bin"
    before = scanned.read_bytes() if scanned.exists() else None
    spec = write_case(house, out, args.scan_seed)
    if scanned.read_bytes() != before:      # the cache only knows the file by its name
        shutil.rmtree(out / "cache", ignore_errors=True)
    pipeline = json.loads(PIPELINE.read_text())
    pipeline["steps"][0]["params"]["spec"] = str(spec.resolve())
    (out / "pipeline.json").write_text(json.dumps(pipeline))
    with open(out / "log", "w") as log:
        rc = subprocess.run([str(Path(args.bin).resolve()), "batch", "--pipeline", str(out / "pipeline.json"), "--input-json", "{}",
                             "--produce", ",".join(ARTIFACTS), "--output-dir", str(out / "out"),
                             "--cache-dir", str(out / "cache")], stdout=log, stderr=log).returncode
    if rc:
        return house.name, None, None
    boxes, model = read_boxes(out / "out/rooftop-objects.bin"), read_flats(out / "out/closed-roof-graph.bin")
    s = score(house, boxes, model)
    lost = ", ".join(f"{x['kind']} {x['why']}" for x in s["lost"])
    title = f"{house.name}: {len(s['found'])} of {s['objects']} found, {len(s['false'])} false" + (f" ({lost})" if lost else "")
    return house.name, s, picture(house, scan(house, args.scan_seed)[:2], boxes, model, title)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--bin", required=True)
    p.add_argument("--out", required=True)
    p.add_argument("--random", type=int, default=24, metavar="N", help="number of houses")
    p.add_argument("--seed", type=int, default=1)
    p.add_argument("--scan-seed", type=int, default=1)
    p.add_argument("--jobs", type=int, default=2)
    args = p.parse_args()
    Path(args.out).mkdir(parents=True, exist_ok=True)
    with ProcessPoolExecutor(args.jobs) as pool:
        done = list(pool.map(run, [(h, args) for h in random_rooftops(args.random, args.seed)]))
    failed = [n for n, s, _ in done if s is None]
    good = [(n, s) for n, s, _ in done if s]
    for n, s in good:
        notes = [f"{x['kind']} {x['why']}" for x in s["lost"]] + [f"false box {b}" for b in s["false"]]
        print(f"{n:22s} {len(s['found'])}/{s['objects']}  " + "; ".join(notes))
    found, lost = [x for _, s in good for x in s["found"]], [x for _, s in good for x in s["lost"]]
    for kind in ("chimney", "unit"):
        f, g = [x for x in found if x["kind"] == kind], [x for x in lost if x["kind"] == kind]
        why = {w: sum(x["why"] == w for x in g) for w in sorted({x["why"] for x in g})}
        print(f"{kind}: {len(f)} of {len(f) + len(g)} found; not found: {why or 'none'}")
    if found:
        size = np.array([x["size"] for x in found])
        print(f"overlap in plan {np.mean([x['overlap'] for x in found]):.2f}; width {np.median(size[:, 0]):+.2f} m, "
              f"length {np.median(size[:, 1]):+.2f} m, top {np.median([x['top'] for x in found]):+.2f} m (medians), "
              f"worst top {max((x['top'] for x in found), key=abs):+.2f} m")
    print(f"false boxes: {sum(len(s['false']) for _, s in good)} on {len(good)} houses" + (f"; FAILED: {failed}" if failed else ""))
    Path(args.out, "scores.json").write_text(json.dumps(dict(good), indent=1))
    render.sheet([r for *_, r in done if r], Path(args.out, "models.png"))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
