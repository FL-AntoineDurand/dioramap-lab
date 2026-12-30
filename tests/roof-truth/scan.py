# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Antoine Durand
"""Simulated airborne laser scan of a house, written as a pipeline test case.

Three overlapping flight strips look down at different angles. Every pulse is
ray-cast against the exact faces, so hidden walls get no points and sloping or
vertical faces are sampled the way a real scanner samples them.
"""
import json
import struct
from pathlib import Path

import numpy as np
import shapely

from surface import flats

STRIPS = ((37, -12.0), (38, 1.0), (39, 14.0))   # (strip id, mean scan angle in degrees)
SPREAD_DEG = 2.0         # scan angle range within a strip over the scene
LINE_ASPECT = 1.5        # line spacing / pulse spacing along the line
RANGE_NOISE_M = 0.02
PLAN_NOISE_M = 0.03
OUTLIERS = 0.004         # share of points moved off the surface
WRONG_CLASS = 0.02
MARGIN_M = 8.0
PATCH_M = 0.7            # a roof that reflects badly loses points patch by patch
PATCH_KEEP = ((0.03, 0.40), (0.25, 0.35), (0.90, 0.25))   # (share of points kept, share of patches)
GROUND, BUILDING, HIGH_VEGETATION = 2, 6, 5
PANE_M, PANE_PITCH_M, SILL_M, LINTEL_M, STOREY_M = 1.2, 2.6, 0.9, 2.2, 2.7   # windows, in a wall and in height
DOOR_EVERY = 3           # one window in three is a glass door, without a sill
GLASS_OPEN = 0.6         # share of the pulses on a window that go through
ROOM_DEPTH_M = 1.5       # mean way through the room, along the ray, before something is hit
ONE_SIDE = tuple((sid, 14.0) for sid, _ in STRIPS)   # every strip from the same side: walls cast a shadow


def through_windows(face, foot, points, ray, rng):
    """How much further each ray goes that hit this wall: into the room where it meets open glass."""
    pane, along = np.divmod((points - face.o) @ np.array([-face.n[1], face.n[0], 0.0]), PANE_PITCH_M)
    height = (points[:, 2] - foot) % STOREY_M
    sill = np.where(pane % DOOR_EVERY == 0, 0.0, SILL_M)
    glass = (along < PANE_M) & (height > sill) & (height < LINTEL_M) & (points[:, 2] > foot)
    way = np.minimum(rng.exponential(ROOM_DEPTH_M, len(points)), height / -ray[2])     # the floor stops it
    return np.where(glass & (rng.random(len(points)) < GLASS_OPEN), way, 0.0)


def scan(house, seed=1):
    """Return positions, classes, scan angles, strip ids."""
    rng = np.random.default_rng(seed)
    faces = flats(house.faces)
    x0, y0, x1, y1 = np.array(house.outline.bounds) + [-MARGIN_M, -MARGIN_M, MARGIN_M, MARGIN_M]
    top = max([f.outer[:, 2].max() for f in faces] + [t.top for t in house.things]) + 5
    gn = np.array([-house.slope[0], -house.slope[1], 1.0])
    glass_rng = np.random.default_rng(seed + 33)    # its own numbers: the rest of the scan stays the same
    out = []
    for sid, mean in ONE_SIDE if house.one_side else STRIPS:
        across = (house.pulses * LINE_ASPECT) ** -0.5
        # Start wide enough that oblique rays still cover the margins.
        pad = top * np.tan(np.radians(abs(mean) + SPREAD_DEG)) + 1
        xs = np.arange(x0 - pad, x1 + pad, across)
        ys = np.arange(y0, y1, across * LINE_ASPECT) + rng.uniform(0, across)
        gx, gy = (a.ravel() for a in np.meshgrid(xs, ys))
        gx, gy = gx + rng.normal(0, 0.05, gx.size), gy + rng.normal(0, 0.05, gy.size)
        angle = mean + SPREAD_DEG * (2 * (gx - x0) / (x1 - x0) - 1)
        # Rays share one direction per half degree, so each face is hit in one call.
        for a in np.unique(np.round(angle * 2) / 2):
            m = np.round(angle * 2) / 2 == a
            ray = np.array([np.tan(np.radians(a)), 0.0, -1.0])
            ray /= np.linalg.norm(ray)
            origin = np.c_[gx[m], gy[m], np.full(m.sum(), top)]
            best = -(origin @ gn) / (ray @ gn)
            cls = np.full(len(best), GROUND)
            wall = np.full(len(best), -1)
            for i, f in enumerate(faces):
                t = f.hit(origin, ray)
                cls[t < best] = BUILDING
                wall[t < best] = i if f.kind == "wall" else -1
                best = np.minimum(best, t)
            for thing in house.things:
                t = thing.hit(origin, ray, rng)
                cls[t < best] = thing.cls
                wall[t < best] = -1
                best = np.minimum(best, t)
            for i in np.unique(wall[wall >= 0]) if house.windows else ():
                k = wall == i
                best[k] += through_windows(faces[i], faces[i].outer[:, 2].min(), origin[k] + best[k, None] * ray, ray, glass_rng)
            p = origin + best[:, None] * ray
            p += rng.normal(0, RANGE_NOISE_M, len(p))[:, None] * ray
            p[:, :2] += rng.normal(0, PLAN_NOISE_M, (len(p), 2))
            keep = (p[:, 0] > x0) & (p[:, 0] < x1) & (p[:, 1] > y0) & (p[:, 1] < y1)
            out.append((p[keep], cls[keep], np.full(keep.sum(), a), np.full(keep.sum(), sid)))
    pos, cls, ang, strip = (np.concatenate(c) for c in zip(*out))
    bad = rng.random(len(pos)) < OUTLIERS
    pos[bad, 2] += rng.uniform(0.3, 2.0, bad.sum())
    wrong = rng.random(len(pos)) < WRONG_CLASS
    cls[wrong & (cls == BUILDING)] = HIGH_VEGETATION
    if house.blur is not None:
        rng = np.random.default_rng(seed + 55)
        offset, spread = house.blur
        for sid, _ in STRIPS:
            pos[strip == sid, :2] += rng.normal(0, offset, 2)
        pos[:, :2] += rng.normal(0, spread, (len(pos), 2))
    if house.weak is not None:
        rng = np.random.default_rng(seed + 77)
        keep, share = zip(*PATCH_KEEP)
        patches = rng.choice(keep, size=(200, 200), p=share)
        i, j = (np.floor(pos[:, :2] / PATCH_M).astype(int) % 200).T
        lost = shapely.contains_xy(house.weak, pos[:, 0], pos[:, 1]) & (cls != GROUND)
        ok = ~lost | (rng.random(len(pos)) < patches[i, j])
        pos, cls, ang, strip = pos[ok], cls[ok], ang[ok], strip[ok]
    if house.bare is not None:
        ok = ~shapely.contains_xy(house.bare, pos[:, 0], pos[:, 1]) | (cls == GROUND)
        pos, cls, ang, strip = pos[ok], cls[ok], ang[ok], strip[ok]
    return pos, cls, ang, strip


def write_case(house, folder, seed=1):
    """Write <name>.bin (TCBD v2) and <name>.json; return the spec path."""
    folder = Path(folder)
    folder.mkdir(parents=True, exist_ok=True)
    pos, cls, ang, strip = scan(house, seed)
    n = len(pos)
    yup = np.c_[pos[:, 0], pos[:, 2], -pos[:, 1]].astype("<f4")   # test cases are y-up
    ones = np.ones(n, "u1").tobytes()
    (folder / f"{house.name}.bin").write_bytes(
        b"TCBD" + struct.pack("<HIHI", 2, n, 0b1111, 0) + yup.tobytes() + cls.astype("u1").tobytes()
        + ang.astype("<f4").tobytes() + strip.astype("<u2").tobytes() + ones + ones)
    # Real building outlines are slightly off, so the pipeline never gets a perfect one.
    rng = np.random.default_rng(seed + 1000)
    dx, dy = rng.uniform(-0.4, 0.4, 2)
    rings = [[{"x": x + dx, "z": -(y + dy)} for x, y in np.array(o.simplify(0.01).exterior.coords)[:-1]]
             for o in ([u.outline for u in house.units] if hasattr(house, "units") else [house.outline])]
    spec = folder / f"{house.name}.json"
    spec.write_text(json.dumps({
        "type": "real", "id": house.name, "dataFile": f"{house.name}.bin",
        "footprint": rings[0], "neighbours": rings[1:],
        "metadata": {"l93_center": {"x": 0, "y": 0}},
    }))
    return spec
