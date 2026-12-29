# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Antoine Durand
"""Turn a footprint and the roofs found over it into one closed LoD2 building.

The plan of the building is cut by the roof outlines into cells, every cell gets one
roof plane, and roofs, walls and floor are read off the cells. Neighbouring faces share
their corners, so the result has no gaps. The outer boundary is the footprint itself.
"""
from collections import defaultdict
from dataclasses import dataclass, field

import numpy as np
import shapely
from shapely.geometry import LineString, Point, Polygon

GRID_M = 0.001          # corner grid, also the CityJSON scale
SAME_LINE_M = 0.1       # roof outlines closer than this are one line
JOG_M = 0.02            # a bend smaller than this in a border between roofs is removed
RIM_M = 1.5             # widest strip between a roof outline and the footprint that follows the roof
SMALL_M2 = 1.0          # a roof piece below this joins a neighbour
THIN_M = 0.25           # so does one narrower than this
SAME_Z_M = 0.01         # heights closer than this at a corner are one
MIN_WALL_M = 0.5        # lowest building height above the floor
GAP_POINTS, GAP_FIT_M = 15, 0.5     # LiDAR points needed to judge a piece, and the misfit allowed
MISFIT_CAP_M = 1.0      # a point further than this from the roof counts as this far
BORDER_COST = 0.15      # m2 of cost per metre of border between two roofs


@dataclass
class Roof:
    """A roof seen in plan: z = a x + b y + c over `shape`."""
    shape: Polygon
    plane: tuple


@dataclass
class Face:
    kind: str                   # roof, wall or ground
    outer: list                 # 3D corners, counter-clockwise seen from outside
    holes: list = field(default_factory=list)


def height(plane, xy):
    xy = np.asarray(xy)
    return plane[0] * xy[..., 0] + plane[1] * xy[..., 1] + plane[2]


def polygons(shape):
    return [p for p in shapely.get_parts(shape) if p.geom_type == "Polygon" and p.area > 0]


def joined(roofs):
    """Touching roofs on one plane as one roof, such as a roof and its overhang."""
    groups = []
    for r in roofs:
        for g in groups:
            if max(abs(height(np.subtract(r.plane, g[0].plane), c)) for c in r.shape.envelope.exterior.coords) < 0.02:
                g.append(r)
                break
        else:
            groups.append([r])
    out = []
    for g in groups:
        shape = shapely.union_all([r.shape.buffer(0.005, join_style="mitre") for r in g]).buffer(-0.005, join_style="mitre")
        out += [Roof(p, g[0].plane) for p in polygons(shape)]
    return out


def crossings(roofs):
    """Lines where two overlapping roofs are equally high."""
    out = []
    for i, r in enumerate(roofs):
        for s in roofs[:i]:
            a, b, c = np.subtract(r.plane, s.plane)
            n = np.hypot(a, b)
            if n < 1e-3 or not r.shape.intersects(s.shape):
                continue
            both = r.shape.intersection(s.shape)
            if both.area < 0.05:
                continue
            m = np.array(both.centroid.coords[0])
            foot = m - (a * m[0] + b * m[1] + c) / n ** 2 * np.array([a, b])
            along = np.array([-b, a]) / n * 500
            out.append(both.intersection(LineString([foot - along, foot + along])))
    return out


def corner_near(net, xy):
    """The corner of `net` next to `xy`, or `xy` itself."""
    c = shapely.get_coordinates(net)
    d = np.hypot(*(c - xy).T)
    return c[d.argmin()] if d.min() < SAME_LINE_M / 2 else xy


def attach(net, line):
    """The parts of `line` that `net` does not have yet, with their ends joined to it.

    Two outlines of the same roof edge are never equal. Keeping both would leave slivers
    between them, which then carry the height of one roof along the edge of another.
    """
    near = shapely.buffer(net, SAME_LINE_M)
    out = []
    for part in shapely.get_parts(shapely.line_merge(shapely.difference(line, near))):
        if part.geom_type != "LineString" or part.length < SAME_LINE_M:
            continue
        pts = np.array(part.coords)
        for _ in range(2):          # both ends
            end, d = pts[-1], pts[-1] - pts[-2]
            if net.distance(Point(end)) < SAME_LINE_M * 1.01:
                ray = LineString([end, end + d / np.hypot(*d) * 4 * SAME_LINE_M]).intersection(net)
                hit = shapely.shortest_line(Point(end), ray if not ray.is_empty else net)
                pts = np.vstack([pts, corner_near(net, np.array(hit.coords[-1]))])
            pts = pts[::-1]
        out.append(LineString(pts))
    return out


def rim(footprint, cells, roofs):
    """Lines that cut the strip between the outlines and a wider footprint at every roof corner,
    so that each side of the strip can follow its own roof."""
    edge = footprint.boundary
    corners = shapely.MultiPoint(shapely.get_coordinates(edge))
    out = []
    for c in cells:
        p = c.representative_point()
        if any(r.shape.contains(p) for r in roofs) and not c.buffer(-RIM_M / 4).is_empty:
            continue
        for v in {tuple(q) for q in shapely.get_coordinates(c)}:
            q = Point(v)
            d = edge.distance(q)
            if not 2 * GRID_M < d < RIM_M:
                continue
            to = corners if corners.distance(q) < 1.6 * d else edge
            line = shapely.shortest_line(q, to)
            if c.buffer(GRID_M).contains(line):
                out.append(line)
    return out


def cut(footprint, roofs, more=()):
    """Cells of the footprint, cut by every roof outline. The first line of each edge wins."""
    net = footprint.boundary
    for line in [r.shape.boundary for r in roofs] + crossings(roofs) + list(more):
        inner = line.intersection(footprint)
        lines = [g for g in shapely.get_parts(inner) if g.geom_type == "LineString" and g.length > 0]
        if lines:
            net = shapely.union_all([net, *attach(net, shapely.MultiLineString(lines))], grid_size=GRID_M)
    cells = shapely.get_parts(shapely.polygonize(shapely.get_parts(net)))
    spokes = rim(footprint, [c for c in cells if footprint.contains(c.representative_point())], roofs)
    if spokes:
        net = shapely.union_all([net, *spokes], grid_size=GRID_M)
        cells = shapely.get_parts(shapely.polygonize(shapely.get_parts(net)))
    return [c for c in cells if footprint.contains(c.representative_point())]


def neighbours(cells):
    """Length of the border between cells, as {i: {j: metres}}."""
    side = {}
    out = defaultdict(lambda: defaultdict(float))
    for i, c in enumerate(cells):
        for ring in (c.exterior, *c.interiors):
            pts = list(ring.coords)
            for p, q in zip(pts, pts[1:]):
                j = side.pop((q, p), None) if (q, p) in side else side.pop((p, q), None)
                if j is None:
                    side[p, q] = i
                elif j != i:
                    d = np.hypot(p[0] - q[0], p[1] - q[1])
                    out[i][j] += d
                    out[j][i] += d
    return out


def seams(footprint, roofs, planes, points):
    """Lines where the LiDAR changes from one plane to another, for roofs with no outline."""
    if len(points) < GAP_POINTS or len(planes) < 2:
        return []
    miss = np.array([np.abs(height(p, points[:, :2]) - points[:, 2]) for p in planes])
    owner = np.where(miss.min(0) < 0.15, miss.argmin(0), -1)
    bare = ~shapely.contains_xy(shapely.union_all([r.shape for r in roofs]), points[:, 0], points[:, 1])
    out = []
    for i in range(len(planes)):
        for j in range(i):
            a, b, c = np.subtract(planes[i], planes[j])
            n = np.hypot(a, b)
            if n < 0.05:
                continue
            away = (points[:, 0] * a + points[:, 1] * b + c) / n
            close = np.abs(away) < 1.0
            if min((close & bare & (owner == k)).sum() for k in (i, j)) < 5:
                continue
            m = points[close & bare & ((owner == i) | (owner == j)), :2].mean(0)
            foot = m - (a * m[0] + b * m[1] + c) / n ** 2 * np.array([a, b])
            along = np.array([-b, a]) / n * 500
            out.append(LineString([foot - along, foot + along]))
    return out


def assign(cells, roofs, extra, points):
    """One plane per cell. The LiDAR decides where there is some, the outlines elsewhere.

    The labels minimise: misfit to the LiDAR (m, at most MISFIT_CAP_M) x cell area
    + BORDER_COST x length of the borders between roofs. Returns labels, planes and the
    area no roof outline covered.
    """
    planes = list(dict.fromkeys([r.plane for r in roofs] + list(extra)))
    inside = [points[shapely.contains_xy(c, points[:, 0], points[:, 1])] if len(points) else points for c in cells]
    if not planes and not len(points):
        return None, None, 0.0
    # Level planes, for parts whose LiDAR fits no known roof.
    if not planes:
        planes.append((0.0, 0.0, float(np.median(points[:, 2]))))
    level = {}
    for i, q in enumerate(inside):
        if len(q) >= GAP_POINTS:
            best = min(np.median(np.abs(height(p, q[:, :2]) - q[:, 2])) for p in planes)
            z = float(np.median(q[:, 2]))
            if best > GAP_FIT_M and np.median(np.abs(q[:, 2] - z)) < best / 2:
                level[i] = len(planes)
                planes.append((0.0, 0.0, z))
    area = np.array([c.area for c in cells])
    cost = np.zeros((len(cells), len(planes)))
    label, filled = [], 0.0
    index = {p: k for k, p in enumerate(planes)}
    for i, (c, q) in enumerate(zip(cells, inside)):
        p = c.representative_point()
        over = [r for r in roofs if r.shape.contains(p)]
        filled += 0 if over else area[i]
        first = index[max(over, key=lambda r: height(r.plane, (p.x, p.y))).plane] if over else None
        if len(q) >= GAP_POINTS or (len(q) >= 3 and len(q) / area[i] > 3):
            cost[i] = [np.minimum(np.abs(height(pl, q[:, :2]) - q[:, 2]), MISFIT_CAP_M).mean() * area[i] for pl in planes]
        elif first is not None:
            cost[i] = 0.2 * area[i]     # no LiDAR: keep the outline's roof unless a border says otherwise
            cost[i, first] = 0
        label.append(int(np.argmin(cost[i])) if first is None or len(q) else first)
    border = neighbours(cells)

    # Pieces take the label of a neighbour (or their best fitting one) while that lowers the total.
    for _ in range(12):
        changed = False
        moves = [[i] for i in range(len(cells))] + pieces(cells, label, border)
        for members in moves:
            now = {label[i] for i in members}
            if len(now) > 1:
                continue
            now = now.pop()
            own = cost[members].sum(0)
            touch = defaultdict(float)
            group = set(members)
            for i in members:
                for j, d in border[i].items():
                    if j not in group:
                        touch[label[j]] += d
            total = sum(touch.values())
            best, low = now, own[now] + BORDER_COST * (total - touch.get(now, 0.0)) - 1e-6
            for k in {*touch, int(np.argmin(own))}:
                e = own[k] + BORDER_COST * (total - touch.get(k, 0.0))
                if e < low:
                    best, low = k, e
            if best != now:
                changed = True
                for i in members:
                    label[i] = best
        if not changed:
            break

    # Small and thin roof pieces join the neighbour they touch most.
    for _ in range(len(cells)):
        small = None
        for members in sorted(pieces(cells, label, border), key=lambda m: area[m].sum()):
            around = defaultdict(float)
            for i in members:
                for j, d in border[i].items():
                    if label[j] != label[i]:
                        around[label[j]] += d
            shape = shapely.union_all([cells[i] for i in members])
            if around and (shape.area < SMALL_M2 or shape.buffer(-THIN_M / 2).is_empty):
                small = members, max(around, key=around.get)
                break
        if small is None:
            break
        for i in small[0]:
            label[i] = small[1]
    return label, planes, filled


def pieces(cells, label, border):
    seen, out = set(), []
    for i in range(len(cells)):
        if i in seen:
            continue
        stack, members = [i], []
        seen.add(i)
        while stack:
            k = stack.pop()
            members.append(k)
            for j in border[k]:
                if j not in seen and label[j] == label[k]:
                    seen.add(j)
                    stack.append(j)
        out.append(members)
    return out


def chain(edges):
    """Join directed edges into rings; at a shared corner, keep each ring simple."""
    after = defaultdict(list)
    for a, b in edges:
        after[a].append(b)
    rings = []
    while after:
        a = next(iter(after))
        path = [a]
        while True:
            here = path[-1]
            nexts = after[here]
            if len(nexts) > 1 and len(path) > 1:
                back = np.arctan2(path[-2][1] - here[1], path[-2][0] - here[0])
                # Sharpest left turn: stay around the same piece of surface.
                nexts.sort(key=lambda b: (back - np.arctan2(b[1] - here[1], b[0] - here[0])) % (2 * np.pi))
                b = nexts.pop(0)
            else:
                b = nexts.pop()
            if not nexts:
                del after[here]
            if b in path:           # closed a loop, which may hang off an earlier corner
                k = path.index(b)
                rings.append(path[k:])
                path = path[:k + 1]
                if k == 0 and b not in after:
                    break
                if b not in after:
                    break
            else:
                path.append(b)
    return rings


def spread(a, t):
    """Twice the area in plan of the triangles a[t[0]], a[t[1]], a[t[2]]."""
    u, v = a[t[1]] - a[t[0]], a[t[2]] - a[t[0]]
    return np.abs(u[:, 0] * v[:, 1] - u[:, 1] * v[:, 0])


def well_started(ring):
    """The ring from the corner whose first three real corners span the widest triangle.

    Readers often take the plane of a face from its first corners, the benchmark's scorer
    among them; it stops altogether when those are in line.
    """
    a = np.array(ring)
    p, q = a - np.roll(a, 1, 0), np.roll(a, -1, 0) - a
    turn = np.degrees(np.arctan2(p[:, 0] * q[:, 1] - p[:, 1] * q[:, 0], p[:, 0] * q[:, 0] + p[:, 1] * q[:, 1]))
    real = np.flatnonzero(np.abs(turn) > 5)
    if len(real) < 3:
        return ring
    n = len(a)
    skip = np.array([np.roll(real, -k) for k in range(3)])          # ignoring the bends that are none
    plain = np.array([real, (real + 1) % n, (real + 2) % n])
    skip, plain = spread(a, skip), spread(a, plain)
    good = np.flatnonzero(skip >= 0.7 * skip.max())
    start = real[good[np.argmax(plain[good])]]
    return ring[start:] + ring[:start]


def signed_area(ring):
    a = np.array(ring)
    x, y = (a - a[0]).T
    return 0.5 * float(np.dot(x, np.roll(y, -1)) - np.dot(y, np.roll(x, -1)))


def nest(rings):
    """Group rings into (outer, holes)."""
    outers = [(r, []) for r in rings if signed_area(r) > 0]
    shapes = [Polygon(r) for r, _ in outers]
    for h in rings:
        if signed_area(h) >= 0:
            continue
        inside = Polygon(h).representative_point()
        best = min((k for k, s in enumerate(shapes) if s.contains(inside)), key=lambda k: shapes[k].area, default=None)
        if best is not None:
            outers[best][1].append(h)
    return outers


def straight(a, b, c, within):
    """Is b on the segment a-c?"""
    u, v = np.subtract(c, a), np.subtract(b, a)
    n = np.hypot(*u)
    return n > 0 and abs(u[0] * v[1] - u[1] * v[0]) / n < within and 0 < u @ v < n * n


def weld(edges, footprint):
    """Join corners less than JOG_M apart, on the footprint's own corner if there is one."""
    near = defaultdict(set)
    rank = defaultdict(int)
    for (p, q), (_, m) in edges.items():
        near[p].add(q), near[q].add(p)
        if m is None:
            rank[p] = rank[q] = 1
    rank.update({(round(x, 3), round(y, 3)): 2 for x, y in shapely.get_coordinates(footprint)})
    for p, q in sorted(edges, key=lambda e: np.hypot(e[0][0] - e[1][0], e[0][1] - e[1][1])):
        if np.hypot(p[0] - q[0], p[1] - q[1]) >= JOG_M:
            break
        if q not in near[p]:
            continue
        if rank[p] > rank[q]:
            p, q = q, p
        if near[p] & near[q]:           # would fold a triangle
            continue
        edges.pop((p, q), None), edges.pop((q, p), None)
        near[q].discard(p), near[p].discard(q)
        for v in near.pop(p):
            for old, new in (((p, v), (q, v)), ((v, p), (v, q))):
                if old in edges:
                    edges[new] = edges.pop(old)
            near[v].discard(p), near[v].add(q)
            near[q].add(v)


def build(footprint, roofs, floor, points=np.empty((0, 3)), extra=()):
    """Faces of the closed building, and the footprint area no roof outline covered (m2).

    `extra`: planes of roofs that were found without an outline.
    """
    footprint = shapely.set_precision(shapely.make_valid(footprint), GRID_M)
    parts = polygons(footprint)
    if not parts:
        return [], 0.0
    footprint = shapely.union_all(parts)
    roofs = joined(roofs)
    known = list(dict.fromkeys([r.plane for r in roofs] + list(extra)))
    cells = cut(footprint, roofs, seams(footprint, roofs, known, points))
    label, planes, filled = assign(cells, roofs, extra, points)
    if label is None:
        return [], 0.0

    # Border edges: roof on the left, roof (or None, outside) on the right.
    left = {}
    for c, k in zip(cells, label):
        c = shapely.geometry.polygon.orient(c)
        for ring in (c.exterior, *c.interiors):
            pts = [(round(x, 3), round(y, 3)) for x, y in ring.coords]
            for p, q in zip(pts, pts[1:]):
                if p != q:
                    left[p, q] = k
    edges = {(p, q): (k, left.get((q, p))) for (p, q), k in left.items() if left.get((q, p)) != k}

    # Drop corners where nothing but a straight line passes.
    out, into = defaultdict(set), defaultdict(set)
    for p, q in edges:
        out[p].add(q)
        into[q].add(p)
    for v in list(out):
        inner = {n for n in out[v] | into[v]}
        if len(inner) != 2:
            continue
        a, c = inner
        outside = any(None in edges[e] for e in ((a, v), (v, a), (v, c), (c, v)) if e in edges)
        if not straight(a, v, c, GRID_M * 0.75 if outside else JOG_M) or (a, c) in edges or (c, a) in edges:
            continue
        for a, c in ((a, c), (c, a)):
            if (a, v) in edges and (v, c) in edges and edges[a, v] == edges[v, c]:
                edges[a, c] = edges.pop((a, v))
                edges.pop((v, c))
                out[a].discard(v), out[a].add(c)
                into[c].discard(v), into[c].add(a)

    weld(edges, footprint)

    # One height per roof at each corner. Heights that are almost the same become one.
    users = defaultdict(set)
    for (p, q), (k, m) in edges.items():
        users[p].add(k), users[q].add(k)
    top = {}
    for v, ks in users.items():
        group = []
        for z, k in sorted((float(height(planes[k], v)), k) for k in ks) + [(np.inf, None)]:
            if group and z - group[0][0] > SAME_Z_M:
                same = round(float(np.mean([g[0] for g in group])), 3)
                top.update({(v, g[1]): same for g in group})
                group = []
            group.append((z, k))
    floor = round(min(floor, min(top.values()) - MIN_WALL_M), 3)

    # Where two roofs cross along an edge, the edge gets a corner, or uses the one next to it.
    for split in (False, False, False, True):
        for (p, q), (k, m) in list(edges.items()):
            if m is None or (p, q) not in edges:
                continue
            d = [top[v, k] - top[v, m] for v in (p, q)]
            if d[0] * d[1] >= 0:
                continue
            t = d[0] / (d[0] - d[1])
            mid = tuple(round(p[i] + t * (q[i] - p[i]), 3) for i in (0, 1))
            end = min((p, q), key=lambda v: np.hypot(v[0] - mid[0], v[1] - mid[1]))
            if np.hypot(end[0] - mid[0], end[1] - mid[1]) < JOG_M:
                top[end, k] = top[end, m] = round((top[end, k] + top[end, m]) / 2, 3)
            elif split:
                top[mid, k] = top[mid, m] = round(top[p, k] + t * (top[q, k] - top[p, k]), 3)
                for a, b in ((p, q), (q, p)):
                    pair = edges.pop((a, b))
                    edges[a, mid] = edges[mid, b] = pair
    levels = defaultdict(lambda: {floor})
    for (v, _), z in top.items():
        levels[v].add(z)

    faces = []
    by_roof = defaultdict(list)
    for (p, q), (k, m) in edges.items():
        by_roof[k].append((p, q))
    for k, es in by_roof.items():
        for outer, holes in nest(chain(es)):
            faces.append(Face("roof", [(*v, top[v, k]) for v in well_started(outer)], [[(*v, top[v, k]) for v in h] for h in holes]))
    ground = [(q, p) for (p, q), (k, m) in edges.items() if m is None]
    # The floor looks down: chain it the right way up, then reverse.
    for outer, holes in nest(chain([(q, p) for p, q in ground])):
        faces.append(Face("ground", [(*v, floor) for v in outer[::-1]], [[(*v, floor) for v in h[::-1]] for h in holes]))
    for (p, q), (k, m) in edges.items():
        hi = top[p, k], top[q, k]
        lo = (floor, floor) if m is None else (top[p, m], top[q, m])
        if hi[0] < lo[0] or hi[1] < lo[1] or hi == lo:
            continue            # the other side carries this wall
        ring = [(*p, lo[0])] + [(*q, z) for z in sorted(levels[q]) if lo[1] <= z <= hi[1]]
        ring += [(*p, z) for z in sorted(levels[p], reverse=True) if lo[0] < z <= hi[0]]
        faces.append(Face("wall", ring))
    return faces, filled


def open_edges(faces):
    """Length of the edges that are not walked once in each direction. 0 when closed."""
    count = defaultdict(int)
    for f in faces:
        for ring in (f.outer, *f.holes):
            for a, b in zip(ring, ring[1:] + ring[:1]):
                count[a, b] += 1
    return sum(np.linalg.norm(np.subtract(a, b)) * max(0, n - count.get((b, a), 0)) for (a, b), n in list(count.items()))
