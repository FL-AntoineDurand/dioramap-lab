# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Antoine Durand
"""Is the model one closed shape, and is its volume right?

  open_m       length of edges that do not join exactly two faces. 0 for a closed shape
  crossing_m   length along which two faces cut through each other. 0 for a clean shape
  volume_off   model volume against the true volume, in percent. None unless closed

Roof overhangs stick out of the closed shape, so they do not count for the open
edges and the volume. They do count for crossings.
"""
from collections import Counter

import numpy as np
import shapely
from shapely.geometry import LineString

SAME_POINT_M = 1e-3
TOUCH_M = 0.03          # faces that only meet along their edges do not cross
CELL_M = 0.05


def rings(face):
    """Outline and holes, all with the face on their left."""
    yield face.outer
    for h in face.holes:
        h = np.asarray(h, float)
        turn = np.cross(h - h[0], np.roll(h, -1, 0) - h[0]).sum(0) @ face.n
        yield h if turn < 0 else h[::-1]


def solid(faces):
    return [f for f in faces if f.area > 0 and not f.overhang]


def open_length(faces):
    count, length = Counter(), {}
    for f in solid(faces):
        for ring in rings(f):
            keys = [tuple(k) for k in np.round(ring / SAME_POINT_M).astype(int)]
            for a, b, p, q in zip(keys, keys[1:] + keys[:1], ring, np.roll(ring, -1, 0)):
                if a != b:
                    count[a, b] += 1
                    length[a, b] = np.linalg.norm(q - p)
    # Each edge must be walked once in each direction (or equally often, where shapes touch).
    return float(sum(max(0, n - count[b, a]) * length[a, b] for (a, b), n in count.items()))


def crossing_length(faces):
    faces = [f for f in faces if f.area > 1e-4]
    inner = [f.shape.buffer(-TOUCH_M) for f in faces]
    lo, hi = (np.array([m(f.outer, 0) for f in faces]) for m in (np.min, np.max))
    total = 0.0
    for i, f in enumerate(faces):
        for j in np.flatnonzero((lo[i] < hi).all(1) & (lo < hi[i]).all(1)):
            g = faces[j]
            u = np.cross(f.n, g.n)
            if j <= i or np.linalg.norm(u) < 0.02:
                continue
            u /= np.linalg.norm(u)
            p = np.linalg.lstsq(np.array([f.n, g.n, u]), np.array([f.n @ f.o, g.n @ g.o, u @ f.o]), rcond=None)[0]
            spans = []
            for face, shape in ((f, inner[i]), (g, inner[j])):
                a, b = face.to2d(np.array([p - 1e3 * u, p + 1e3 * u]))
                cut = shapely.intersection(LineString([a, b]), shape)
                spans.append(shapely.MultiLineString([
                    [((np.array(c) - a) @ (b - a) / 2e3, 0) for c in s.coords]
                    for s in shapely.get_parts(cut) if s.length > 0 and s.geom_type == "LineString"]))
            total += shapely.intersection(*spans).length
    return float(total)


def volume(faces):
    """Divergence theorem; only meaningful for a closed shape."""
    return float(sum(f.area * (f.n @ f.o) for f in solid(faces)) / 3)


def true_volume(house):
    """Everything between the ground and the highest roof, inside the walls."""
    x0, y0, x1, y1 = house.outline.bounds
    x, y = (g.ravel() for g in np.meshgrid(np.arange(x0 + CELL_M / 2, x1, CELL_M), np.arange(y0 + CELL_M / 2, y1, CELL_M)))
    ground = house.ground(x, y)
    top = ground.copy()
    for b in house.blocks:
        z = np.array([a * x + c * y + d for a, c, d in b.planes])
        z = z.max(0) if b.upper else z.min(0)
        top = np.where(shapely.contains_xy(b.body, x, y), np.maximum(top, z), top)
    return float((top - ground).sum() * CELL_M ** 2)


def check(house, model):
    out = {"open_m": open_length(model), "crossing_m": crossing_length(model), "volume_off": None}
    if model and out["open_m"] < 1e-6:
        out["volume_off"] = 100 * (volume(model) / true_volume(house) - 1)
    return out
