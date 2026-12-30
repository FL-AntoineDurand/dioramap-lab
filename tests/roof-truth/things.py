# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Antoine Durand
"""What stands on, against or beside a house and is no part of its shape: the laser sees it,
the model should not carry it as a roof."""
import numpy as np
import shapely
from shapely import affinity
from shapely.geometry import box

from surface import Flat, flats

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
    """A solid box."""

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


class Hedge:
    """A box of leaves."""
    kind = "hedge"

    def __init__(self, plan, height, cls, depth=0.25):
        self.box, self.top, self.cls, self.depth = Thing("hedge", plan, -1.0, height, cls), height, cls, depth

    def hit(self, origin, ray, rng):
        t = np.array([f.hit(origin, ray) for f in self.box.faces])
        enter = t.min(0)
        leave = np.where(np.isfinite(t), t, -np.inf).max(0)
        # The bottom is no face: a ray that leaves through it ends in the ground anyway.
        leave = np.where(np.isfinite(t).sum(0) == 1, np.inf, leave)
        t = enter + rng.exponential(self.depth, len(origin))
        return np.where(t < leave, t, np.inf)


class Ledge:
    """A slab that sticks out of a wall: a canopy, a sill, the top of a plinth."""
    kind = "ledge"

    def __init__(self, a, b, out, z, drop, cls, thick=0.12):
        """From a to b along the wall, `out` = how far it sticks out (vector), dropping by `drop`."""
        ring = np.array([[*a, z], [*b, z], [*(b + out), z - drop], [*(a + out), z - drop]])
        under = ring - [0, 0, thick]
        self.cls, self.top = cls, z
        self.faces = [Flat("ledge", ring), Flat("ledge", [under[3], under[2], ring[2], ring[3]])]

    def hit(self, origin, ray, rng):
        return np.min([f.hit(origin, ray) for f in self.faces], axis=0)


def roof_height(faces, x, y):
    z = [f.o[2] - ((x - f.o[0]) * f.n[0] + (y - f.o[1]) * f.n[1]) / f.n[2] for f in faces
         if f.kind == "roof" and shapely.contains_xy(f.plan, x, y)]
    return max(z) if z else None


def with_clutter(house, rng):
    """Put trees, hedges, low boxes (cars, bins, tanks) and ledges against or beside the walls."""
    pick = lambda lo, hi: float(rng.uniform(lo, hi))
    faces = flats(house.faces)
    top = max(f.outer[:, 2].max() for f in faces if f.kind == "roof")
    walls = []      # start and end in plan, foot and top of each wall that ends outside
    for f in faces:
        if f.kind != "wall":
            continue
        p = f.outer
        along = np.array([-f.n[1], f.n[0]])
        s = p[:, :2] @ along
        a, b = p[s.argmin(), :2], p[s.argmax(), :2]
        foot, high = p[:, 2].min(), min(p[s < s.min() + 0.01, 2].max(), p[s > s.max() - 0.01, 2].max())
        out = f.n[:2] if not shapely.contains_xy(house.outline, *((a + b) / 2 + f.n[:2] * 1.0)) else -f.n[:2]
        if np.hypot(*(b - a)) > 3 and foot < house.ground(*a) + 0.3 and not shapely.contains_xy(house.outline, *((a + b) / 2 + out)):
            walls.append((a, b, out, foot, high))
    if not walls:
        return house
    for kind in ("tree", "hedge", "low box", "ledge", "ledge", "ledge"):
        if rng.random() < 0.25:
            continue
        a, b, out, foot, high = walls[int(rng.integers(len(walls)))]
        length, u = np.hypot(*(b - a)), (b - a) / np.hypot(*(b - a))
        angle = np.arctan2(u[1], u[0])
        # The survey marks some of it as building, most of what touches a wall.
        cls = int(rng.choice([BUILDING, UNCLASSIFIED, VEGETATION if kind in ("tree", "hedge") else BUILDING]))
        if kind == "tree":
            r, h = pick(1.2, 3), pick(1.2, 2.5)
            at = a + u * pick(0, length) + out * pick(0.5, 3.5)
            house.things.append(Tree((*at, foot + pick(h + 0.5, max(h + 0.6, top - foot + 1))), (r, r, h), cls))
        elif kind == "hedge":
            deep, long = pick(0.6, 1.4), pick(2, min(8, length))
            at = a + u * pick(long / 2, length - long / 2) + out * (deep / 2 + pick(0.05, 1.0))
            house.things.append(Hedge(rectangle(*at, long, deep, angle), foot + pick(1.0, 2.5), cls))
        elif kind == "low box":
            deep, long = pick(0.8, 2.0), pick(1.0, min(4.5, length))
            at = a + u * pick(long / 2, length - long / 2) + out * (deep / 2 + pick(0.05, 0.8))
            house.things.append(Thing("low box", rectangle(*at, long, deep, angle), foot - 1.0, foot + pick(0.8, 1.7), cls))
        else:
            long, deep = pick(1.2, min(6, length)), pick(0.25, 0.6)
            s = pick(0, length - long)
            z = foot + pick(0.4, max(0.6, high - foot - 0.8))
            house.things.append(Ledge(a + u * s, a + u * (s + long), out * deep, z, deep * pick(0, 0.8), BUILDING))
    return house
