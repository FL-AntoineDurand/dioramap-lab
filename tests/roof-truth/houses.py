# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Antoine Durand
"""Synthetic houses with an exactly known shape.

A house is a set of blocks. A block is a convex plan polygon (its walls) and a
roof given as the lower envelope of planes (or the upper one, for a butterfly
roof), carried past the walls by an overhang. The visible roof faces and walls
follow from exact plan geometry, so there is no hand-written ground truth that
could disagree with the scanned surface. Dormers and towers are just blocks.

Frame: metres, z up, ground at z = 0 unless the house has a slope.
"""
import math
from dataclasses import dataclass, field

import numpy as np
from shapely import affinity
from shapely.geometry import LineString, Point, Polygon, box
from shapely.ops import unary_union

from things import with_clutter

BIG = 1e3
ROUND = 40           # sides of a round plan
MIN_AREA = 0.02      # m², drops slivers left by polygon clipping
UNDER_EAVE = 0.3     # m, a lower roof this far below an overhang still runs up to the wall


@dataclass
class Block:
    body: Polygon                 # plan of the walls, convex, counter-clockwise
    planes: list                  # (a, b, c): z = a·x + b·y + c
    overhang: object = 0.4        # metres, or one value per edge of `body`
    upper: bool = False           # True: highest plane wins (butterfly)
    eaves: Polygon = field(init=False)
    faces: list = field(init=False)

    def __post_init__(self):
        pts = np.array(self.body.exterior.coords)[:-1]
        if self.body.exterior.is_ccw is False:
            raise ValueError("block body must be counter-clockwise")
        over = self.overhang if hasattr(self.overhang, "__len__") else [self.overhang] * len(pts)
        self.eaves = box(-BIG, -BIG, BIG, BIG)
        for p, q, o in zip(pts, np.roll(pts, -1, 0), over):
            n = np.array([q[1] - p[1], p[0] - q[0]]) / np.linalg.norm(q - p)   # outward
            self.eaves = self.eaves.intersection(half_plane(-n[0], -n[1], n @ p + o))
        self.faces = []
        for i, pi in enumerate(self.planes):
            region = self.eaves
            for j, pj in enumerate(self.planes):
                if i != j:
                    d = np.subtract(pj, pi) * (-1 if self.upper else 1)
                    region = region.intersection(half_plane(*d))
            if region.area > MIN_AREA:
                self.faces.append((region, pi))


def half_plane(a, b, c):
    """Plan region where a·x + b·y + c >= 0, as a big polygon."""
    n = math.hypot(a, b)
    if n < 1e-12:
        return box(-BIG, -BIG, BIG, BIG) if c >= 0 else Polygon()
    u, v = np.array([a, b]) / n, np.array([-b, a]) / n
    o = -c / n * u
    return Polygon([o - BIG * v, o + 2 * BIG * u - BIG * v, o + 2 * BIG * u + BIG * v, o + BIG * v])


def polygons(g):
    if g.is_empty:
        return []
    parts = getattr(g, "geoms", [g])
    return [p for q in parts for p in (polygons(q) if hasattr(q, "geoms") else [q])
            if p.geom_type == "Polygon" and p.area > MIN_AREA]


def solid(g):
    """Drop the points and lines that plan clipping leaves behind."""
    return unary_union(polygons(g))


@dataclass
class Face:
    kind: str           # "roof" | "wall"
    outer: np.ndarray   # (n, 3)
    holes: list


class House:
    one_side = False        # scanned from one side only, so that walls cast a shadow
    windows = False         # walls have windows, and the laser goes through some of the glass
    pulses = 7.0            # per m2 and flight strip

    def __init__(self, name, blocks, slope=(0.0, 0.0), weak=None, bare=None):
        """`weak`: plan region where the roof reflects badly and loses most of its points.
        `bare`: plan region where the laser saw nothing at all."""
        self.things = []        # what stands on or hangs over the roof (rooftop.py): scanned, not part of the shape
        self.blur = None        # (strip offset, spread of single points) in plan, metres: a scan less exact than usual
        self.name, self.blocks, self.slope, self.weak, self.bare = name, blocks, slope, weak, bare
        self.faces = self._roofs() + self._walls()
        self.outline = unary_union([b.eaves for b in blocks])
        # Round parts, as centre x, centre y and radius of the eave.
        self.rounds = [(*b.eaves.centroid.coords[0], math.sqrt(b.eaves.area / math.pi))
                       for b in blocks if len(b.body.exterior.coords) > 12]

    def ground(self, x, y):
        return self.slope[0] * x + self.slope[1] * y

    def _roofs(self):
        out = []
        for i, b in enumerate(self.blocks):
            for region, (a, bb, c) in b.faces:
                for j, other in enumerate(self.blocks):
                    if i == j:
                        continue
                    for r2, p2 in other.faces:
                        d = np.subtract(p2, (a, bb, c))
                        # Ties go to the first block, so coincident faces are not doubled.
                        above = half_plane(d[0], d[1], d[2] + (1e-9 if j < i else -1e-9))
                        low = half_plane(d[0], d[1], d[2] - UNDER_EAVE).intersection(b.body)
                        low = solid(solid(low).difference(other.body))
                        hidden = solid(solid(r2.intersection(above)).difference(low))
                        region = solid(region.difference(hidden))
                for p in polygons(region):
                    lift = lambda ring: np.array([[x, y, a * x + bb * y + c] for x, y in ring.coords[:-1]])
                    out.append(Face("roof", lift(p.exterior), [lift(h) for h in p.interiors]))
        return out

    def _under(self, block, p, q):
        """Region of the vertical plane through p→q that lies under `block`'s roof,
        in (distance along the edge, z), where the edge runs inside its walls."""
        line, u = LineString([p, q]), (q - p) / np.linalg.norm(q - p)
        zone = []
        for region, (a, b, c) in block.faces:
            part = line.intersection(region.intersection(block.body).buffer(1e-6))
            if part.length < 1e-3 or part.geom_type != "LineString":
                continue
            ends = sorted(float((np.array(e) - p) @ u) for e in (part.coords[0], part.coords[-1]))
            top = [a * (p + u * s)[0] + b * (p + u * s)[1] + c for s in ends]
            zone.append(Polygon([(ends[0], -50), (ends[1], -50), (ends[1], top[1]), (ends[0], top[0])]))
        return unary_union(zone) if zone else Polygon()

    def _walls(self):
        out = []
        for i, b in enumerate(self.blocks):
            pts = np.array(b.body.exterior.coords)[:-1]
            for p, q in zip(pts, np.roll(pts, -1, 0)):
                length = np.linalg.norm(q - p)
                u = (q - p) / length
                wall = self._under(b, p, q)
                g0, g1 = self.ground(*p), self.ground(*q)
                wall = wall.intersection(Polygon([(0, g0), (length, g1), (length, BIG), (0, BIG)]))
                for j, other in enumerate(self.blocks):
                    if i == j:
                        continue
                    # Covered just outside: hidden in the other block. Covered only just
                    # inside: both blocks share this wall, and the first one keeps it.
                    out_dir = np.array([u[1], -u[0]]) * 1e-3
                    for shift in ([out_dir, -out_dir] if j < i else [out_dir]):
                        wall = wall.difference(self._under(other, p + shift, q + shift).buffer(5e-3, join_style="mitre"))
                for w in polygons(wall.simplify(1e-4)):
                    lift = lambda ring: np.array([[*(p + u * s), z] for s, z in ring.coords[:-1]])
                    out.append(Face("wall", lift(w.exterior), [lift(h) for h in w.interiors]))
        return out


# ── roof shapes on a w × l rectangle, ridge along y ───────────────────────────

def _place(body, planes, at, deg):
    t = math.radians(deg)
    ca, sa = math.cos(t), math.sin(t)
    body = affinity.translate(affinity.rotate(body, deg, origin=(0, 0)), *at)
    out = []
    for a, b, c in planes:
        a2, b2 = a * ca - b * sa, a * sa + b * ca
        out.append((a2, b2, c - a2 * at[0] - b2 * at[1]))
    return body, out


def _rect(w, l):
    return Polygon([(-w / 2, -l / 2), (w / 2, -l / 2), (w / 2, l / 2), (-w / 2, l / 2)])


def _block(w, l, planes, at, deg, overhang, upper=False):
    body, planes = _place(_rect(w, l), planes, at, deg)
    return Block(body, planes, overhang, upper)


def _slope(nx, ny, reach, z0, z1, run):
    """Plane rising from z0 at distance `reach` along n to z1, `run` metres inwards."""
    s = (z1 - z0) / run
    return (-s * nx, -s * ny, z0 + s * reach)


def flat(w, l, h, at=(0, 0), deg=0, overhang=0.0):
    return _block(w, l, [(0, 0, h)], at, deg, overhang)


def shed(w, l, low, high, at=(0, 0), deg=0, overhang=0.3):
    return _block(w, l, [_slope(1, 0, w / 2, low, high, w)], at, deg, overhang)


def gable(w, l, eave, ridge, at=(0, 0), deg=0, overhang=0.4, shift=0.0):
    """`shift` moves the ridge sideways (saltbox)."""
    return _block(w, l, [_slope(1, 0, w / 2, eave, ridge, w / 2 - shift),
                         _slope(-1, 0, w / 2, eave, ridge, w / 2 + shift)], at, deg, overhang)


def hip(w, l, eave, ridge, at=(0, 0), deg=0, overhang=0.4):
    return _block(w, l, [_slope(1, 0, w / 2, eave, ridge, w / 2), _slope(-1, 0, w / 2, eave, ridge, w / 2),
                         _slope(0, 1, l / 2, eave, ridge, w / 2), _slope(0, -1, l / 2, eave, ridge, w / 2)],
                  at, deg, overhang)


def gambrel(w, l, eave, knee, ridge, run, at=(0, 0), deg=0, overhang=0.2):
    planes = []
    for s in (1, -1):
        planes += [_slope(s, 0, w / 2, eave, knee, run), _slope(s, 0, w / 2 - run, knee, ridge, w / 2 - run)]
    return _block(w, l, planes, at, deg, overhang)


def mansard(w, l, eave, knee, ridge, run, at=(0, 0), deg=0, overhang=0.2):
    planes = []
    for nx, ny, half in ((1, 0, w / 2), (-1, 0, w / 2), (0, 1, l / 2), (0, -1, l / 2)):
        planes += [_slope(nx, ny, half, eave, knee, run),
                   _slope(nx, ny, half - run, knee, ridge, w / 2 - run)]
    return _block(w, l, planes, at, deg, overhang)


def butterfly(w, l, valley, edge, at=(0, 0), deg=0, overhang=0.3):
    return _block(w, l, [_slope(1, 0, w / 2, edge, valley, w / 2), _slope(-1, 0, w / 2, edge, valley, w / 2)],
                  at, deg, overhang, upper=True)


def spire(sides, radius, eave, apex, at=(0, 0), overhang=0.3):
    ang = [2 * math.pi * k / sides for k in range(sides)]
    body = Polygon([(at[0] + radius * math.cos(a), at[1] + radius * math.sin(a)) for a in ang])
    r = radius * math.cos(math.pi / sides)
    planes = []
    for a in ang:
        nx, ny = math.cos(a + math.pi / sides), math.sin(a + math.pi / sides)
        p = _slope(nx, ny, r, eave, apex, r)
        planes.append((p[0], p[1], p[2] - p[0] * at[0] - p[1] * at[1]))
    return Block(body, planes, overhang)


def cone(radius, eave, apex, at=(0, 0), overhang=0.15):
    """Round tower. 40 sides are within 1 cm of a circle."""
    return spire(ROUND, radius, eave, apex, at=at, overhang=overhang)


def dome(radius, eave, at=(0, 0), rings=6):
    """Half sphere on round walls, from flat pieces that touch it."""
    planes = [(0.0, 0.0, eave + radius)]
    for t in np.radians(np.linspace(0, 78, rings + 1)[1:]):
        for a in np.linspace(0, 2 * math.pi, 24, endpoint=False):
            x, y = -math.tan(t) * math.cos(a), -math.tan(t) * math.sin(a)
            planes.append((x, y, eave + radius / math.cos(t) - x * at[0] - y * at[1]))
    body = Polygon([(at[0] + radius * math.cos(a), at[1] + radius * math.sin(a))
                    for a in np.linspace(0, 2 * math.pi, ROUND, endpoint=False)])
    return Block(body, planes, 0.0)


def courtyard(outer, depth, eave, ridge, overhang=0.4):
    """Four mitred gable wings around a square court."""
    o, i = outer / 2, outer / 2 - depth
    wing = Polygon([(-i, -i), (-o, -o), (o, -o), (i, -i)])
    planes = [_slope(0, -1, o, eave, ridge, depth / 2), _slope(0, 1, -i, eave, ridge, depth / 2)]
    out = []
    for k in range(4):
        body, pl = _place(wing, planes, (0, 0), 90 * k)
        out.append(Block(body, pl, [0, overhang, 0, overhang]))
    return out


def bent_row(lengths, bend, width, eave, ridge, deg=0, overhang=0.4):
    """Gable wings end to end, each turned `bend` degrees from the one before and
    mitred to it. `lengths` are measured along the ridge."""
    heading = [math.radians(deg + bend * k) for k in range(len(lengths))]
    along = [np.array([math.cos(h), math.sin(h)]) for h in heading]
    nodes = np.cumsum([np.zeros(2)] + [u * n for u, n in zip(along, lengths)], axis=0)
    nodes -= nodes.mean(0)
    out = []
    for k, u in enumerate(along):
        left = np.array([-u[1], u[0]])
        def cut(node, other):          # half the wing's width, along the mitre line
            d = left if other is None else (left + np.array([-other[1], other[0]]))
            return d / (d @ left) * width / 2
        a, b = nodes[k], nodes[k + 1]
        ca = cut(a, along[k - 1] if k else None)
        cb = cut(b, along[k + 1] if k + 1 < len(along) else None)
        steep = (ridge - eave) / (width / 2)
        planes = [(*(-steep * n), ridge + steep * (n @ a)) for n in (left, -left)]
        ends = [overhang if k + 1 == len(along) else 1e-6, overhang if k == 0 else 1e-6]   # no gap at a mitre
        out.append(Block(Polygon([a - ca, b - cb, b + cb, a + ca]), planes, [overhang, ends[0], overhang, ends[1]]))
    return out


class Row(House):
    """Houses side by side, sharing the walls between them. Each one has a footprint and
    a model of its own, so each block is also a house in `units`."""
    def __init__(self, name, blocks):
        super().__init__(name, blocks)
        self.units = [House(f"{name}-{k}", [b]) for k, b in enumerate(blocks)]


def house_row(name, kind, widths, depth, eaves, rise, deg=0, overhang=0.3, setback=None):
    """Row along x: `kind` "flat", or "gable" with the ridges along the row. `setback` moves
    each house to the back by that much."""
    t, x, blocks = math.radians(deg), -sum(widths) / 2, []
    for k, (w, eave) in enumerate(zip(widths, eaves)):
        cx, cy = x + w / 2, (setback or [0] * len(widths))[k]
        at = (math.cos(t) * cx - math.sin(t) * cy, math.sin(t) * cx + math.cos(t) * cy)
        # _rect starts at the lower left: its four sides face -y, +x, +y, -x.
        if kind == "flat":
            blocks.append(flat(w, depth, eave, at=at, deg=deg))
        else:
            ends = [overhang if k == 0 else 1e-6, overhang if k == len(widths) - 1 else 1e-6]
            blocks.append(gable(depth, w, eave, eave + rise, at=at, deg=deg + 90,
                                overhang=[ends[1], overhang, ends[0], overhang]))
        x += w
    return Row(name, blocks)


def random_rows(count, seed):
    """Random rows of three to five houses, flat or gabled, level or stepped."""
    rng = np.random.default_rng(seed)
    pick = lambda lo, hi: float(rng.uniform(lo, hi))
    out = {}
    for k in range(count):
        n = int(rng.integers(3, 6))
        base, step = pick(3.5, 9), (0.0, pick(0.4, 1.0), pick(1, 3))[k % 3]
        eaves = [base + (step * float(rng.integers(0, 3))) for _ in range(n)]
        back = [pick(0, 2) for _ in range(n)] if k % 4 == 3 else None
        name = f"row-{seed}-{k:02d}"
        out[name] = house_row(name, ("flat", "gable")[k % 2], [pick(5, 12) for _ in range(n)], pick(8, 12),
                              eaves, pick(2.5, 4.5), pick(0, 90), pick(0.1, 0.5), back)
    return out


def dormer_row(name, lengths, width, eave, rise, dormer, deg=0, patchy=False):
    """Bent row with a dormer cutting through the inner eave of the middle wing.
    `dormer`: width, height of its roof over the eave, shift along the eave. `patchy`:
    the inner roof sides have bare patches in the scan."""
    row = bent_row(lengths, 45, width, eave, eave + width / 2 * rise, deg, overhang=0.0)
    c = np.array(row[1].body.exterior.coords)[:-1]
    along = (c[2] - c[3]) / np.linalg.norm(c[2] - c[3])
    out = np.array([-along[1], along[0]])
    w, up, shift = dormer
    depth = up / rise + 0.9
    at = (c[2] + c[3]) / 2 - out * (depth / 2 - 0.02) + along * shift
    turn = math.degrees(math.atan2(out[1], out[0]))
    top = flat(depth, w, eave + up, at=tuple(at), deg=turn, overhang=0.1)
    weak = solid(unary_union([b.faces[0][0] for b in row]).difference(top.eaves)) if patchy else None
    return House(name, row + [top], weak=weak)


def with_wings(name, main, w, l, eave, ridge, deg, overhang, wings):
    """House of block type `main` with a wing or a round tower on some of its sides. A wing is
    (side, type, width, length away from the house, eave, rise, shift, overhang): side 0 and
    1 are the long sides, 2 and 3 the ends, and shift is a share of that side. A tower's
    width is its radius."""
    t = math.radians(deg)
    blocks = [main(w, l, eave, ridge, deg=deg, overhang=overhang)]
    for side, kind, ww, wl, h, rise, shift, over in wings:
        out = 0 if kind == "tower" else wl / 2 - 0.6      # a wing reaches 0.6 m into the house
        x, y = [(w / 2 + out, shift * l), (-w / 2 - out, shift * l),
                (shift * w, l / 2 + out), (shift * w, -l / 2 - out)][side]
        at = (math.cos(t) * x - math.sin(t) * y, math.sin(t) * x + math.cos(t) * y)
        turn = deg + (90 if side < 2 else 0)
        if kind == "tower":
            blocks.append(spire(12, ww, h, h + rise, at=at, overhang=over))
        elif kind == "flat":
            blocks.append(flat(ww, wl, h, at=at, deg=turn, overhang=over))
        elif kind == "hip" and ww > wl:
            blocks.append(hip(wl, ww, h, h + rise, at=at, deg=turn + 90, overhang=over))
        else:
            make = {"gable": gable, "hip": hip, "shed": shed}[kind]
            blocks.append(make(ww, wl, h, h + rise, at=at, deg=turn, overhang=over))
    return House(name, blocks)


def catalogue():
    """The standard set: name → House. Every roof family, plain to complex."""
    H = [
        House("flat", [flat(9, 14, 3.5, deg=20)]),
        House("flat-steps", [flat(9, 10, 6.5), flat(8, 9, 3.2, at=(0.0, 9.5))]),
        House("shed", [shed(8, 11, 2.8, 4.6, deg=35)]),
        House("gable", [gable(8, 12, 3.0, 6.0, deg=15)]),
        House("gable-no-overhang", [gable(8, 12, 3.0, 6.0, deg=15, overhang=0.0)]),
        House("gable-wide-eaves", [gable(9, 12, 3.2, 5.6, deg=-25, overhang=0.9)]),
        House("gable-on-slope", [gable(8, 12, 4.0, 7.0, deg=30)], slope=(0.10, 0.04)),
        House("saltbox", [gable(9, 11, 3.0, 6.5, deg=10, shift=1.5)]),
        House("hip", [hip(9, 13, 3.0, 6.0, deg=40)]),
        House("pyramid", [hip(9, 9, 3.2, 6.6, deg=10)]),
        House("gambrel", [gambrel(9, 12, 3.0, 5.6, 7.2, 1.6, deg=-15)]),
        House("mansard", [mansard(10, 13, 6.0, 8.4, 9.2, 1.2, deg=5)]),
        House("butterfly", [butterfly(9, 12, 3.2, 4.8, deg=25)]),
        House("l-shape", [gable(7, 14, 3.0, 5.8), gable(7, 9, 3.0, 5.8, at=(5.0, -3.5), deg=90)]),
        House("t-shape-hip", [hip(8, 15, 3.2, 6.0, deg=90), gable(6, 9, 3.2, 5.3, at=(0, -5.0))]),
        House("cross", [gable(6, 14, 3.4, 6.4, deg=12), gable(6, 14, 3.4, 6.4, deg=102)]),
        House("split-level", [gable(8, 9, 5.8, 8.6), gable(8, 8, 3.0, 5.8, at=(0, 8.5))]),
        House("row-houses", [gable(9, 6, 3.0 + s, 6.2 + s, at=(0, 6 * k), overhang=0.0)
                             for k, s in enumerate((0.0, 0.9, 0.3, 1.4))]),
        House("dormers", [gable(9, 13, 3.4, 7.4, overhang=0.4)]
              + [gable(2.0, 4.0, 5.6, 6.6, at=(2.4, y), deg=90, overhang=0.15) for y in (-3.5, 0.0, 3.5)]),
        House("church", [gable(8, 16, 5.0, 9.0), hip(4.5, 4.5, 13.0, 16.0, at=(0, 9.5), overhang=0.2)]),
        House("hexagonal-tower", [spire(6, 4.5, 7.0, 13.0)]),
        House("courtyard", courtyard(22, 7, 3.2, 5.6)),
        House("lean-to", [gable(8, 12, 4.6, 7.4), shed(3, 8, 2.4, 3.8, at=(5.5, 0))]),
        House("bent-row", bent_row([9, 7, 8], 45, 8, 3.2, 6.6, deg=10)),
        House("bare-hip", [hip(8, 13, 4.2, 7.4, deg=25)],
              bare=unary_union([Point(-0.2, 5.6).buffer(1.6), Point(-1.7, 3.6).buffer(1.3), Point(1.2, -3.6).buffer(1.5)])),
        dormer_row("patchy-roof", [7.5, 7.5, 8.0], 7.6, 3.6, 0.92, (2.4, 1.2, 0.1), deg=35, patchy=True),
        dormer_row("eave-dormer", [8.5, 7.0, 7.5], 8.0, 3.3, 0.95, (1.8, 1.1, -0.2), deg=65),
        House("garage", [hip(10, 11, 3.0, 6.2), flat(4, 6, 2.6, at=(7.0, -1.5), overhang=0.1)]),
        House("tall-flat", [flat(5.4, 5.4, 9, deg=10)]),
        House("turret", [flat(10, 12, 6, deg=20), flat(4, 4, 12, at=(3, 4), deg=20)]),
        with_wings("farmhouse", gable, 9, 14, 5.4, 8.4, 20, 0.3,
                   [(0, "hip", 5, 6, 3.6, 1.8, 0.1, 0.2), (1, "shed", 5, 4, 2.8, 1.2, -0.15, 0.2),
                    (3, "flat", 5, 5, 3.0, 0, 0.1, 0)]),
        with_wings("hip-wings", gable, 9.8, 11.5, 6.2, 9.2, 75, 0.4,
                   [(1, "hip", 4.5, 5.6, 5.1, 2.0, 0.0, 0.0), (3, "hip", 5.6, 4.8, 6.6, 2.0, 0.1, 0.25),
                    (0, "gable", 5.8, 5.4, 4.7, 1.7, 0.1, 0.1)]),
        with_wings("round-tower", gable, 9, 13, 5.2, 8.2, 70, 0.3,
                   [(0, "tower", 2.3, 0, 6.6, 3.8, 0.15, 0.1), (1, "gable", 5, 6, 3.4, 2.0, 0.0, 0.2)]),
        with_wings("manor", hip, 10, 15, 6.0, 9.4, 30, 0.3,
                   [(3, "tower", 2.5, 0, 7.6, 4.0, 0.1, 0.1), (0, "hip", 5, 7, 4.2, 2.0, 0.15, 0.2),
                    (1, "flat", 5, 6, 3.4, 0, -0.1, 0)]),
        House("silo", [dome(3.2, 8.0)]),
        House("cone-turret", [gable(9, 13, 5.2, 8.2, deg=20, overhang=0.3), cone(1.3, 6.8, 10.0, at=(2.0, 7.6))]),
        House("dome-on-hall", [flat(13, 16, 5.0, deg=15), dome(4.0, 5.6)]),
        house_row("flat-row", "flat", [9, 7, 10], 11, [6.5, 6.5, 6.5], 0, deg=15),
        house_row("gable-row", "gable", [8, 6.5, 9, 7], 9.5, [5.0, 5.0, 6.8, 5.6], 3.4, deg=55, setback=[0, 0, 1.2, 0]),
        House("church-apse", [gable(8, 16, 6, 10, deg=80, overhang=0.2), cone(3.4, 5.0, 7.6, at=(-7.9, 1.4))]),
    ]
    return {h.name: h for h in H}


def random_patchy(count, seed):
    """Random patchy bent rows."""
    rng = np.random.default_rng(seed)
    pick = lambda lo, hi: float(rng.uniform(lo, hi))
    out = {}
    for k in range(count):
        w, inner = pick(7, 8.5), pick(3.4, 5)
        mitre = w * math.tan(math.radians(22.5))
        name = f"patchy-{seed}-{k:02d}"
        out[name] = dormer_row(name, [pick(4, 7) + mitre / 2, inner + mitre, pick(4, 7) + mitre / 2], w,
                                    pick(3, 4.5), pick(0.85, 1.0),
                                    (inner - pick(1.2, 2.0), pick(0.9, 1.5), pick(-0.25, 0.25)), pick(0, 90), patchy=True)
    return out


def random_wings(count, seed):
    """Random houses with two to four wings or round towers, at several heights."""
    rng = np.random.default_rng(seed)
    pick = lambda lo, hi: float(rng.uniform(lo, hi))
    out = {}
    for k in range(count):
        w, l, eave = pick(8, 11), pick(11, 16), pick(4.5, 6.5)
        ridge, deg, over = eave + pick(2.2, 4), pick(0, 90), pick(0.1, 0.4)
        sides = rng.permutation(4)[:int(rng.integers(2, 4)) + (k % 3 == 0)]
        wings = []
        for j, side in enumerate(sides):
            kind = ("flat", "gable", "shed", "hip", "tower")[(k + 2 * j) % 5]
            if kind == "tower":
                h = eave + pick(0.5, 2)
                wings.append((side, kind, pick(1.8, 2.6), 0, h, ridge + pick(1, 3) - h, pick(-0.2, 0.2), 0.1))
            else:
                h = max(2.4, eave + (pick(-2.2, -0.8) if j % 2 == 0 else pick(-3, 1.5)))
                rise = {"flat": 0.0, "shed": pick(0.6, 1.5)}.get(kind, pick(1.2, 2.4))
                wings.append((side, kind, pick(4, 6), pick(4, 7), h, rise, pick(-0.2, 0.2),
                              0.0 if kind == "flat" else pick(0, 0.3)))
        name = f"wings-{seed}-{k:02d}"
        out[name] = with_wings(name, (gable, hip)[k % 2], w, l, eave, ridge, deg, over, wings)
    return out


def random_cross(count, seed):
    """Random long gables cut in two by a cross wing or a taller block, so that two roofs lie on one plane."""
    rng = np.random.default_rng(seed + 9000)
    pick = lambda lo, hi: float(rng.uniform(lo, hi))
    out = {}
    for k in range(count):
        w, l, eave, deg = pick(7.5, 10), pick(17, 24), pick(4, 6), pick(0, 180)
        ridge, over = eave + pick(2.2, 3.6), pick(0.0, 0.4)
        wide, y = pick(4.5, 7), pick(-2, 2)
        a = np.radians(deg)
        at = (-y * np.sin(a), y * np.cos(a))
        kind = ("same", "taller", "block")[k % 3]
        if kind == "block":
            cut = flat(w + pick(0.5, 3), wide, ridge + pick(0.5, 2.5), at=at, deg=deg)
        else:
            up = 0.0 if kind == "same" else pick(0.6, 2)
            cut = gable(wide, w + pick(2, 5), eave + up, ridge + up, at=at, deg=deg + 90, overhang=over)
        name = f"cross-{seed}-{k:02d}-{kind}"
        out[name] = House(name, [gable(w, l, eave, ridge, deg=deg, overhang=over), cut])
    return out


def random_bare(count, seed):
    """Random gables, hips and houses with wings, with bare places along the lines where roofs meet."""
    rng = np.random.default_rng(seed + 5000)
    out = {}
    for house in [*random_houses(count, seed).values(), *random_wings(count, seed + 1).values()]:
        roofs = [Polygon(f.outer[:, :2]).buffer(0.01) for f in house.faces if f.kind == "roof"
                 and not any(np.hypot(*(f.outer[:, :2].mean(0) - (x, y))) < r for x, y, r in house.rounds)]
        spots = []
        for i, one in enumerate(roofs):
            for other in roofs[:i]:
                strip = one.intersection(other)
                if strip.is_empty or strip.length < 3:
                    continue
                c = np.array(strip.minimum_rotated_rectangle.exterior.coords)
                long = np.hypot(*(c[1] - c[0])) > np.hypot(*(c[2] - c[1]))
                a, b = ((c[0] + c[3]) / 2, (c[1] + c[2]) / 2) if long else ((c[0] + c[1]) / 2, (c[2] + c[3]) / 2)
                for _ in range(max(1, round(np.hypot(*(b - a)) / 4))):
                    at = a + (b - a) * rng.uniform(0, 1) + rng.normal(0, 0.6, 2)
                    spots.append(Point(at).buffer(rng.uniform(0.8, 1.9)))
        if spots:
            house.name, house.bare = f"bare-{house.name}", unary_union(spots)
            out[house.name] = house
    return out


def random_clutter(count, seed):
    """Random houses, half of them with wings, with trees, hedges, low boxes and ledges at their walls."""
    rng = np.random.default_rng(seed + 9000)
    out = {}
    for house in [*random_houses(count, seed).values(), *random_wings(count, seed + 1).values()]:
        house.name = f"clutter-{house.name}"
        out[house.name] = with_clutter(house, rng)
    return out


def random_houses(count, seed):
    """Houses with random size, height, slope, overhang and direction, to check that a
    change is not fitted to the catalogue."""
    rng = np.random.default_rng(seed)
    pick = lambda lo, hi: float(rng.uniform(lo, hi))
    out = {}
    for k in range(count):
        w, l, h, deg = pick(7, 11), pick(10, 16), pick(2.5, 6), pick(0, 90)
        slope, blocks = (0.0, 0.0), None
        if k % 4 == 0:
            name = "gable"
            blocks = [gable(w, l, h, h + pick(1.8, 4), deg=deg, overhang=[pick(0, 0.8) for _ in range(4)])]
            slope = (pick(-0.12, 0.12), pick(-0.12, 0.12))
        elif k % 4 == 1:
            name = "hip"
            blocks = [hip(w, l, h, h + pick(1.8, 4), deg=deg, overhang=pick(0, 0.8))]
        elif k % 4 == 2:
            name = "shed"
            blocks = [shed(w, l, h, h + pick(1, 2.5), deg=deg, overhang=pick(0, 0.8))]
        else:
            name = "lean-to"
            side, over = pick(3, 4), pick(0, 0.8)
            blocks = [gable(w, l, h + 2, h + 5, overhang=over),
                      shed(side, 0.7 * l, h - 0.3, h + 1, at=((w + side) / 2, 0), overhang=min(over, 0.3))]
        name = f"random-{seed}-{k:02d}-{name}"
        out[name] = House(name, blocks, slope)
    return out
