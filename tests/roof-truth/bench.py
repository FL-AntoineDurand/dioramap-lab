#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Antoine Durand
"""Score the roof pipeline on synthetic houses whose exact shape is known.

  bench.py --bin build/dioramap-processor --out /tmp/roof            run and compare to baseline.json
  bench.py --bin ... --out ... --only gable,hip                      a few houses
  bench.py --bin ... --out ... --random 24 --seed 7                  random houses instead of the catalogue
  bench.py --bin ... --out ... --save-baseline                       accept the current scores
  bench.py --self-test                                               check the scorer itself, no pipeline
"""
import argparse
import json
import subprocess
import sys
import time
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np

import render
import watertight
from graph import read_buildings
from houses import House, catalogue, flat, gable, random_bare, random_clutter, random_cross, random_houses
from houses import random_patchy, random_rows, random_wings
from rooftop import with_trees
from scan import scan, write_case
from score import score
from straight import jags
from surface import Flat, flats

HERE = Path(__file__).resolve().parent
PIPELINE = HERE.parents[1] / "pipelines/smoke/v7.json"
BASELINE = HERE / "baseline.json"
ARTIFACT = "closed-roof-graph"
DROP = 1.0      # points a house may lose before the run counts as a regression
CROSS_DROP = 0.5    # metres of surfaces cutting through each other it may gain
JAGS_DROP = 2       # short roof sides it may gain


def run_house(job):
    """[(name, scores, picture)]: one entry, or one per house of a row."""
    house, args = job
    name, out = house.name, Path(args.out) / house.name
    spec = write_case(house, out, args.seed)
    pipeline = json.loads(Path(args.pipeline).read_text())
    pipeline["steps"][0]["params"]["spec"] = str(spec.resolve())
    (out / "pipeline.json").write_text(json.dumps(pipeline))
    t = time.time()
    with open(out / "log", "w") as log:
        rc = subprocess.run([str(Path(args.bin).resolve()), "batch", "--pipeline", str(out / "pipeline.json"),
                             "--input-json", "{}", "--produce", ARTIFACT, "--output-dir", str(out / "out"),
                             "--cache-dir", str(out / "cache")], stdout=log, stderr=log).returncode
    seconds = time.time() - t
    if rc:
        return [(name, {"error": f"pipeline exit code {rc}, see {out / 'log'}"}, None)]
    units = getattr(house, "units", [house])
    models = list(read_buildings(out / "out" / f"{ARTIFACT}.bin"))
    if len(models) != len(units):
        return [(name, {"error": f"{len(models)} buildings in the model instead of {len(units)}"}, None)]
    done = []
    for unit, model in zip(units, models):
        s = score(flats(unit.faces), model)
        s["seconds"] = seconds
        s["closed"] = watertight.check(unit, model)
        s["jags"] = jags(flats(unit.faces), model, unit.rounds)
        title = f"{unit.name}:  roof {s['roof']['score']:.0f},  walls {s['wall']['score']:.0f}"
        done.append((unit.name, s, render.row(unit, scan(house, args.seed), model, title)))
    return done


def summary(results):
    good = [r for r in results.values() if "error" not in r]
    return {k: float(np.mean([r[k]["score"] for r in good])) if good else 0.0 for k in ("roof", "wall")}


def report(results, baseline):
    print(f"{'house':20s} {'roof':>6s} {'walls':>6s}  {'roof m²: missing extra':>23s}  {'walls m²: missing extra':>24s} "
          f"{'worst corner':>13s} {'open':>6s} {'crossing':>8s} {'jags':>5s} {'false':>5s} {'volume':>7s} {'time':>6s}")
    worse = []
    for name, r in results.items():
        if "error" in r:
            print(f"{name:20s} {r['error']}")
            worse.append(f"{name}: failed")
            continue
        notes = []
        for k in ("roof", "wall"):
            old = baseline.get(name, {}).get(k)
            if old is not None and abs(r[k]["score"] - old) > DROP:
                notes.append(f"{k} {old:.0f} → {r[k]['score']:.0f}")
                if r[k]["score"] < old:
                    worse.append(f"{name}: {notes[-1]}")
        if r["closed"]["open_m"] > 0:
            worse.append(f"{name}: not closed, {r['closed']['open_m']:.1f} m of open edges")
        cross, old = r["closed"]["crossing_m"], baseline.get(name, {}).get("crossing_m")
        if old is not None and cross > old + CROSS_DROP:
            worse.append(f"{name}: crossing {old:.1f} m → {cross:.1f} m")
        old = baseline.get(name, {}).get("jags")
        if old is not None and r["jags"] > old + JAGS_DROP:
            worse.append(f"{name}: {old} jags → {r['jags']}")
        corner = f"{r['corner_m']:.2f} m" if r["corner_m"] is not None else "no roof"
        c = r["closed"]
        vol = "-" if c["volume_off"] is None else f"{c['volume_off']:+.1f}%"
        print(f"{name:20s} {r['roof']['score']:6.1f} {r['wall']['score']:6.1f}  "
              f"{r['roof']['missing_m2']:15.1f} {r['roof']['extra_m2']:7.1f}  "
              f"{r['wall']['missing_m2']:16.1f} {r['wall']['extra_m2']:7.1f} {corner:>13s} "
              f"{c['open_m']:6.1f} {c['crossing_m']:8.1f} {r['jags']:5d} {len(r['false_roofs']):5d} {vol:>7s} {r['seconds']:5.0f}s  "
              + ", ".join(notes))
    m = summary(results)
    total = sum(r["jags"] for r in results.values() if "error" not in r)
    false = sum(len(r["false_roofs"]) for r in results.values() if "error" not in r)
    print(f"{'mean':20s} {m['roof']:6.1f} {m['wall']:6.1f}   jags in all: {total}   false roofs: {false}")
    return worse


# ── self-test ────────────────────────────────────────────────────────────────

def edited(faces, kind, change):
    """Copy of `faces` where `change(ring)` replaces each ring of `kind` (None = delete)."""
    out = []
    for f in faces:
        ring = change(f.outer.copy()) if f.kind == kind else f.outer
        if ring is not None:
            out.append(Flat(f.kind, ring))
    return out


def self_test():
    failures = []

    def check(ok, what):
        if not ok:
            failures.append(what)

    # The generated shapes against hand-computed areas.
    def area(house, kind):
        return sum(f.area for f in flats(house.faces) if f.kind == kind)
    box = House("box", [flat(6, 10, 3)])
    check(abs(area(box, "roof") - 60) < 1e-6 and abs(area(box, "wall") - 96) < 1e-6, "box areas")
    house = House("gable", [gable(6, 10, 3, 6, overhang=0.0)])
    check(abs(area(house, "roof") - 2 * 10 * 18 ** 0.5) < 1e-3, "gable roof area")
    check(abs(area(house, "wall") - (2 * 30 + 2 * (18 + 9))) < 1e-3, "gable wall area, gable triangles included")
    pair = House("pair", [flat(6, 10, 5), flat(6, 10, 3, at=(6, 0))])
    check(abs(area(pair, "wall") - (2 * 6 * 5 + 10 * 5 + 10 * 2 + 2 * 6 * 3 + 10 * 3)) < 0.2, "wall between two heights")

    # The closed-shape measures, on a box with every face seen from outside.
    def closed_box():
        base = np.array([[-3, -5, 0], [3, -5, 0], [3, 5, 0], [-3, 5, 0]], float)
        top = base + [0, 0, 3]
        sides = [Flat("wall", [base[i], base[(i + 1) % 4], top[(i + 1) % 4], top[i]]) for i in range(4)]
        return [Flat("roof", top), Flat("ground", base[::-1]), *sides]
    whole = watertight.check(box, closed_box())
    check(whole["open_m"] == 0 and whole["crossing_m"] == 0 and abs(whole["volume_off"]) < 0.1, "closed box")
    check(abs(watertight.true_volume(house) - 6 * 10 * 4.5) < 1, "gable volume")
    check(abs(watertight.open_length(closed_box()[1:]) - 32) < 1e-6, "box without roof: the 32 m around it are open")
    apart = [Flat(f.kind, f.outer + (f.n * 0.1 if f.kind == "wall" else 0)) for f in closed_box()]
    check(watertight.open_length(apart) > 80, "walls 10 cm away from the roof leave it open")
    inside = [Flat("wall", f.outer - f.n) for f in closed_box() if f.kind == "wall"]
    check(abs(watertight.crossing_length(inside) - 4 * 3) < 0.5, "walls 1 m further in cross at the four corners")

    # A 0.4 m step 0.8 m wide every 2 m along one eave.
    def saw(r):
        d, n = (r[1] - r[0]) / 10, np.array([1, 0, 0]) * np.sign(r.mean(0)[0] - r[0][0])
        teeth = [r[0] + d * (k + k0) + n * off for k in range(1, 9, 2) for k0, off in ((0, 0), (0, .4), (.8, .4), (.8, 0))]
        return np.vstack([r[:1], teeth, r[1:]])
    plate = [Flat("roof", [[-5, 10, 3], [-5, 0, 3], [5, 0, 3], [5, 10, 3]])]
    check(jags(plate, [Flat("roof", saw(plate[0].outer))]) == 12, "four steps in an eave: 12 short sides")
    halves = [Flat("roof", plate[0].outer * [1, .5, 1] + [0, y, 0]) for y in (0, 5)]
    check(jags(plate, halves) == 0, "a roof in two pieces has no jags")
    square = [Flat("roof", [[-5, 0, 3], [5, 0, 3], [5, 10, 3], [-5, 10, 3]])]
    check(jags(square, square) == 0, "a model without any short side has no jags")

    def grow(k):
        return lambda r: r.mean(0) + (r - r.mean(0)) * k

    def shift(v):
        return lambda r: r + v

    kinds = {
        "roof faces half as large": ("roof", grow(0.707)),
        "roof faces 50% larger": ("roof", grow(1.225)),
        "roof 1 m too high": ("roof", shift([0, 0, 1.0])),
        "no roof": ("roof", lambda r: None),
        "walls twice as large": ("wall", grow(1.414)),
        "walls shifted 1.5 m": ("wall", shift([1.1, 1.1, 0])),
        "no walls": ("wall", lambda r: None),
    }
    for name, h in catalogue().items():
        truth = flats(h.faces)
        s = score(truth, truth)
        check(min(s["roof"]["score"], s["wall"]["score"]) > 99.5 and s["corner_m"] < 1e-6, f"{name}: exact shape scores 100")
        pos, cls = scan(h)[:2]
        d = np.min([f.distance(pos[cls == 6]) for f in truth], axis=0)
        check(np.percentile(d, 95) < 0.10, f"{name}: laser points lie on the true shape")
        solid_only = [Flat(f.kind, f.outer) for f in truth]
        for what, (kind, change) in kinds.items():
            if what == "roof faces half as large" and max(f.area for f in truth if f.kind == "roof") < 2:
                continue    # the many small faces of a dome lose only a few centimetres each
            got = score(truth, edited(solid_only, kind, change))[kind]["score"]
            check(got < 90, f"{name}: {what} still scores {got:.0f}")
        check(jags(truth, truth, h.rounds) == 0, f"{name}: exact shape has no jags")
        doubled = score(truth, truth + truth)
        check(doubled["roof"]["score"] < 55, f"{name}: doubled roof still scores {doubled['roof']['score']:.0f}")
        ring = max((f for f in truth if f.kind == "roof"), key=lambda f: f.area).outer.copy()
        v = ring[0] - ring.mean(0)
        ring[0] += 3 * v / np.linalg.norm(v)
        corner = score(truth, truth + [Flat("roof", ring)])["corner_m"]
        check(corner > 0.5, f"{name}: corner pulled out by 3 m reads {corner:.2f} m")
    for f in failures:
        print("FAIL", f)
    print(f"self-test: {'FAILED' if failures else 'ok'} ({len(catalogue())} houses)")
    return 1 if failures else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--bin", help="path to dioramap-processor")
    ap.add_argument("--out", help="folder for scans, logs, scores.json and models.png")
    ap.add_argument("--pipeline", default=PIPELINE)
    ap.add_argument("--only", help="comma-separated house names")
    ap.add_argument("--random", type=int, metavar="N", help="score N random houses, without baseline")
    ap.add_argument("--patchy", action="store_true", help="with --random: bent rows with bare patches in the scan")
    ap.add_argument("--wings", action="store_true", help="with --random: houses with wings and round towers at several heights")
    ap.add_argument("--cross", action="store_true", help="with --random: long gables cut in two by a cross wing or a taller block")
    ap.add_argument("--rows", action="store_true", help="with --random: rows of three to five houses, each with a model of its own")
    ap.add_argument("--bare", action="store_true", help="with --random: N plain houses and N with wings, with bare places along ridges, hips and valleys")
    ap.add_argument("--clutter", action="store_true", help="with --random: N plain houses and N with wings, with trees, hedges, low boxes and ledges at their walls")
    ap.add_argument("--one-side", action="store_true", help="scan every house from one side only, so that walls cast a shadow; without baseline")
    ap.add_argument("--trees", action="store_true", help="trees hang over the edges of every roof; without baseline")
    ap.add_argument("--windows", action="store_true", help="every wall has windows, and the laser goes through some of the glass; without baseline")
    ap.add_argument("--pulses", type=float, metavar="N", help="laser pulses per m2 in each of the three strips, 7 when not given; without baseline")
    ap.add_argument("--seed", type=int, default=1, help="scan noise, and shapes with --random")
    ap.add_argument("--jobs", type=int, default=2)
    ap.add_argument("--save-baseline", action="store_true")
    ap.add_argument("--self-test", action="store_true")
    args = ap.parse_args()
    if args.self_test:
        return self_test()
    if not args.bin or not args.out:
        ap.error("--bin and --out are required")
    if (args.patchy or args.wings or args.rows or args.bare or args.clutter or args.cross) and not args.random:
        ap.error("--patchy, --wings, --rows, --bare, --clutter and --cross go with --random")
    other_scan = args.one_side or args.trees or args.windows or args.pulses is not None
    if args.pulses is not None and args.pulses <= 0:
        ap.error("--pulses must be more than 0")
    if (args.random or other_scan) and args.save_baseline:
        ap.error("the baseline only holds catalogue houses")
    make = (random_patchy if args.patchy else random_wings if args.wings else random_rows if args.rows
            else random_cross if args.cross else random_bare if args.bare else random_clutter if args.clutter else random_houses)
    houses = make(args.random, args.seed) if args.random else catalogue()
    for i, house in enumerate(houses.values()):
        house.one_side = args.one_side
        house.windows = args.windows
        house.pulses = args.pulses or house.pulses
        if args.trees:
            with_trees(house, args.seed * 1000 + i)
    names = args.only.split(",") if args.only else list(houses)
    unknown = set(names) - set(houses)
    if unknown:
        ap.error(f"unknown house: {', '.join(sorted(unknown))}")
    Path(args.out).mkdir(parents=True, exist_ok=True)
    with ProcessPoolExecutor(args.jobs) as pool:
        done = [d for row in pool.map(run_house, [(houses[n], args) for n in names]) for d in row]
    results = {n: s for n, s, _ in done}
    baseline = json.loads(BASELINE.read_text()) if BASELINE.exists() and not other_scan else {}
    worse = report(results, baseline)
    Path(args.out, "scores.json").write_text(json.dumps(results, indent=1))
    rows = [r for *_, r in done if r]
    if rows:
        render.sheet(rows, Path(args.out, "models.png"))
        print("images:", Path(args.out, "models.png"))
    if args.save_baseline and not any("error" in r for r in results.values()):
        baseline.update({n: {k: round(r[k]["score"], 1) for k in ("roof", "wall")}
                         | {"crossing_m": round(r["closed"]["crossing_m"], 1), "jags": r["jags"]} for n, r in results.items()})
        BASELINE.write_text(json.dumps(baseline, indent=1) + "\n")
        return 0
    if worse:
        print("worse than the baseline:", *worse, sep="\n  ")
    return 1 if worse else 0


if __name__ == "__main__":
    sys.exit(main())
