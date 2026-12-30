# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Antoine Durand
"""Are the roof outlines as simple as those of the house?

Small steps hardly change an area, so `score` does not see a jagged edge. Here
the pieces of each roof plane are joined in plan, overhangs included, and the
sides of the outlines that are shorter than SHORT_M are counted.

  jags   short sides of the model where the house itself has none

A round roof is short sides all over, so round parts are left out.
"""
import numpy as np
from shapely.geometry import Polygon
from shapely.ops import unary_union

SHORT_M = 1.0
SAME_POINT_M = 0.02     # closes the seams between pieces of one roof
SAME_PLANE_M = 0.08     # heights up to 5 cm apart are one corner in the model
SAME_SIDE_M = 0.5       # how far from a true short side one of the model may be
ROUND_EDGE_M = 0.3      # sides up to this far outside a round part belong to it
STRAIGHT_M = 0.05       # a corner this close to the line between its neighbours is none


def by_plane(faces):
    """Roof faces that lie in one plane, together, largest first."""
    groups = []
    for f in sorted(faces, key=lambda f: -f.area):
        if f.kind != "roof" or f.area < 1e-4 or abs(f.n[2]) < 0.05:
            continue
        for g in groups:
            if abs(f.n @ g[0].n) > 0.95 and np.abs((f.outer - g[0].o) @ g[0].n).max() < SAME_PLANE_M:
                g.append(f)
                break
        else:
            groups.append([f])
    return groups


def short_sides(faces):
    """(midpoint x, midpoint y, length) of the short sides of all roof outlines in plan."""
    out = [np.zeros((0, 3))]
    for group in by_plane(faces):
        with np.errstate(all="ignore"):     # very thin pieces
            plan = unary_union([Polygon(f.outer[:, :2], [np.asarray(h)[:, :2] for h in f.holes])
                                .buffer(SAME_POINT_M, join_style="mitre") for f in group])
        plan = plan.buffer(-SAME_POINT_M, join_style="mitre")
        for p in () if plan.is_empty else getattr(plan, "geoms", [plan]):
            for ring in (p.exterior, *p.interiors):
                a = straightened(np.array(ring.coords)[:-1])
                b = np.roll(a, -1, 0)
                length = np.linalg.norm(b - a, axis=1)
                out.append(np.c_[(a + b) / 2, length][length < SHORT_M])
    return np.vstack(out)


def straightened(ring):
    """The ring without the corners on straight stretches."""
    ring = list(ring)
    while len(ring) > 3:
        off = []
        for a, b, c in zip(ring[-1:] + ring[:-1], ring, ring[1:] + ring[:1]):
            d = c - a
            n = np.linalg.norm(d)
            off.append(abs(d[0] * (b - a)[1] - d[1] * (b - a)[0]) / n if n > 1e-9 else 0.0)
        k = int(np.argmin(off))
        if off[k] > STRAIGHT_M:
            break
        ring.pop(k)
    return np.array(ring)


def outside(sides, rounds):
    """The sides that are not in one of the round parts (centre x, centre y, radius)."""
    for x, y, r in rounds:
        sides = sides[np.hypot(sides[:, 0] - x, sides[:, 1] - y) > r + ROUND_EDGE_M]
    return sides


def jags(truth, model, rounds=()):
    left = list(outside(short_sides(truth), rounds))
    count = 0
    for side in outside(short_sides(model), rounds):
        far = [np.linalg.norm(side - t) for t in left]
        if far and min(far) < SAME_SIDE_M:
            left.pop(int(np.argmin(far)))
        else:
            count += 1
    return count
