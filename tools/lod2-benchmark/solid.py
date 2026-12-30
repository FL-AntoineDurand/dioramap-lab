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
NECK_M = 0.3            # a passage this narrow between two parts of a cell is a missing piece of outline
RIM_M = 1.5             # widest strip between a roof outline and the footprint that follows the roof
SMALL_M2 = 1.0          # a roof piece below this joins a neighbour
STRIP_M2 = 0.3          # a roof cell with more than this in narrow ends is cut there
THIN_M = 0.6            # so does one narrower than this: the LiDAR on a facade or a parapet
PART_M2, UNLIKE_M = 10.0, 0.3       # and one below this size that misses its own LiDAR by this much,
                                    # unless the roof next to it would miss it by much more
SAME_Z_M = 0.01         # heights closer than this at a corner are one
SAME_ROOF_M = 0.2       # planes of two tiles of a large building closer than this are one roof
TILE_SHARE = 0.02       # share of a tile's points a roof without an outline must explain
MOST_SEAMS = 400        # lines through one building between roofs without an outline
MIN_WALL_M = 0.5        # lowest building height above the floor
GAP_POINTS, GAP_FIT_M = 15, 0.5     # LiDAR points needed to judge a piece, and the misfit allowed
STEEPEST, FIT_M = 2.0, 0.15         # slope of a roof made from the LiDAR alone, and its tolerance
MISFIT_CAP_M = 1.0      # a point further than this from the roof counts as this far
CHIMNEY_M2 = 3.0        # a raised part up to this size may stand between several roofs
DORMER_M2 = 10.0        # largest raised part left out: dormers, stair and machine housings
AROUND = 0.65           # share of such a part's outline that must run through the roof below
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


def misses(planes, points):
    """Height difference between every plane (rows) and point (columns)."""
    p = np.array(planes)
    return np.abs(p[:, :2] @ points[:, :2].T + p[:, 2:] - points[:, 2])


def plain_roof(points):
    """One roof for points no known roof fits: the slope most of them lie on, else level."""
    z = float(np.median(points[:, 2]))
    if len(points) < GAP_POINTS:
        return 0.0, 0.0, z
    q = points[::len(points) // 5000 + 1]
    three = q[np.random.default_rng(1).integers(len(q), size=(300, 3))]
    flat = np.concatenate([three[..., :2], np.ones((300, 3, 1))], 2)
    real = np.abs(np.linalg.det(flat)) > 1
    tries = np.linalg.solve(flat[real], three[real][..., 2:])[..., 0]
    tries = tries[np.hypot(tries[:, 0], tries[:, 1]) < STEEPEST]
    if len(tries):
        near = misses(tries, q) < FIT_M
        best = near.sum(1).argmax()
        # A slope needs most of the points, and clearly more of them than a level roof.
        if near[best].mean() > max(0.5, 1.2 * (np.abs(q[:, 2] - z) < FIT_M).mean()):
            on = q[near[best]]
            return tuple(float(v) for v in np.linalg.lstsq(np.c_[on[:, :2], np.ones(len(on))], on[:, 2], rcond=None)[0])
    return 0.0, 0.0, z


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
        out += [Roof(p, g[0].plane) for p in polygons(shapely.make_valid(shape))]
    return out


def one_plane(roofs, extra, points):
    """Give the parts of one large roof one plane, when a building was modelled in tiles.

    `extra`: (tile, plane) of roofs without an outline. Returns the roofs, and the planes of
    `extra` that explain a good part of the points the roofs do not."""
    points = points[::len(points) // 200_000 + 1]
    groups = []                 # [plane, shapes, points]
    for r in sorted(roofs, key=lambda r: -r.shape.area):
        ends = shapely.get_coordinates(r.shape)
        mine = points[shapely.contains_xy(r.shape, points[:, 0], points[:, 1])]
        near = [g for g in groups if np.abs(height(np.subtract(r.plane, g[0]), ends)).max() < SAME_ROOF_M]
        if not near:
            groups.append([r.plane, [r.shape], mine])
            continue
        g = min(near, key=lambda g: np.abs(height(np.subtract(r.plane, g[0]), ends)).max())
        g[1].append(r.shape)
        g[2] = q = np.concatenate([g[2], mine])
        q = q[np.abs(height(g[0], q[:, :2]) - q[:, 2]) < SAME_ROOF_M]
        if len(q) >= GAP_POINTS:
            g[0] = tuple(float(v) for v in np.linalg.lstsq(np.c_[q[:, :2], np.ones(len(q))], q[:, 2], rcond=None)[0])
    planes = []
    for tile in {id(t): t for t, _ in extra}.values():
        rest = points[shapely.contains_xy(tile, points[:, 0], points[:, 1])]
        enough = max(GAP_POINTS, TILE_SHARE * len(rest))
        for p in [g[0] for g in groups] + planes:
            rest = rest[np.abs(height(p, rest[:, :2]) - rest[:, 2]) > SAME_ROOF_M]
        for plane in [p for t, p in extra if t is tile]:
            miss = np.abs(height(plane, rest[:, :2]) - rest[:, 2]) > SAME_ROOF_M
            if (~miss).sum() >= enough:
                planes.append(plane)
                rest = rest[miss]
    return [Roof(s, g[0]) for g in groups for s in g[1]], planes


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
    near = shapely.union_all(shapely.buffer(shapely.get_parts(net), SAME_LINE_M))      # far faster than all at once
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
        p, reach = c.representative_point(), RIM_M
        if any(r.shape.contains(p) for r in roofs) and not c.buffer(-RIM_M / 4).is_empty:
            # A roof cell, but it may run on into the strip along the other sides.
            wide = shapely.union_all(polygons(shapely.make_valid(c.buffer(-THIN_M / 2).buffer(THIN_M / 2 + JOG_M, join_style="mitre"))))
            if shapely.difference(c, wide, grid_size=GRID_M).area < STRIP_M2:
                continue
            reach = THIN_M
        at = shapely.points(np.unique(shapely.get_coordinates(c), axis=0))
        away = shapely.distance(edge, at)
        close = (away > 2 * GRID_M) & (away < reach)
        inside = c.buffer(GRID_M) if close.any() else None
        for q, d in zip(at[close], away[close]):
            to = corners if corners.distance(q) < 1.6 * d else edge
            line = shapely.shortest_line(q, to)
            if inside.contains(line):
                out.append(line)
    return out


def longer(line):
    """The line with both ends moved out a little, so that it surely meets what it ends on."""
    a, b = np.array(line.coords)
    over = (b - a) / line.length * 2 * GRID_M
    return LineString([a - over, b + over])


def necks(cells, net):
    """Lines that close narrow passages between two parts of a cell.

    Where two outlines end just short of each other or of the footprint, two roofs would share
    one cell, and one of them would lose its plane. Then the line between them is in `net`, but
    part of no cell's outline, or the cell is almost cut in two."""
    out = []
    _, cuts, dangles, _ = shapely.polygonize_full(net)
    loose = np.array([g for g in [*shapely.get_parts(cuts), *shapely.get_parts(dangles)] if g.length > 2 * GRID_M])
    tree = shapely.STRtree(loose)
    todo = []
    for c in cells:
        if c.area > 2 * SMALL_M2:
            walls = loose[tree.query(c, "intersects")] if len(loose) else []
            todo.append((c, [w for w in walls if c.contains(w.interpolate(0.5, normalized=True))]))
    while todo:
        c, walls = todo.pop()
        space = shapely.difference(c, shapely.union_all(shapely.buffer(walls, GRID_M)), grid_size=GRID_M / 10) if walls else c
        parts = [p for p in shapely.get_parts(space.buffer(-NECK_M / 2)) if p.area > SMALL_M2]
        if len(parts) < 2:
            continue
        rings = [c.exterior, *c.interiors, *walls]
        own = np.array([k for k, ring in enumerate(rings) for _ in ring.coords[1:]])       # ring of a side
        sides = [LineString(e) for ring in rings for e in zip(ring.coords, ring.coords[1:])]
        near = shapely.STRtree(sides)
        corners = np.unique(np.c_[shapely.get_coordinates(rings, return_index=True)], axis=0)
        q, k = near.query(shapely.points(corners[:, :2]), "dwithin", NECK_M)
        lines = shapely.shortest_line(shapely.points(corners[q, :2]), np.array(sides)[k])
        far = shapely.length(lines)
        inside = c.buffer(GRID_M)
        keep = np.flatnonzero((far > GRID_M) & shapely.contains(inside, lines))
        keep = keep[np.argsort(far[keep], kind="stable")]
        # First join the loose lines to what is next to them, each by its shortest way.
        group = np.arange(len(rings))
        for i, j in zip(*shapely.STRtree(rings).query(rings, "dwithin", GRID_M)):
            group[group == group[i]] = group[j]
        links = []
        for n in keep:
            i, j = group[int(corners[q[n], 2])], group[own[k[n]]]
            if i != j:
                group[group == i] = j
                links.append(lines[n])
        out += links
        links = [longer(g) for g in links]
        walls, rings = walls + links, rings + links
        for line in lines[keep]:
            halves = shapely.get_parts(shapely.polygonize(shapely.get_parts(shapely.union_all([*rings, longer(line)], grid_size=GRID_M))))
            halves = [h for h in halves if c.contains(h.representative_point())]
            if len(halves) > 1 and sorted(h.area for h in halves)[-2] > SMALL_M2:
                out.append(line)
                todo += [(h, [w for w in walls if h.contains(w.interpolate(0.5, normalized=True))]) for h in halves]
                break
    return out


def cut(footprint, roofs, more=()):
    """Cells of the footprint, cut by every roof outline. The first line of each edge wins."""
    net = shapely.get_parts(footprint.boundary)
    for line in [r.shape.boundary for r in roofs] + crossings(roofs) + list(more):
        inner = line.intersection(footprint)
        lines = [g for g in shapely.get_parts(inner) if g.geom_type == "LineString" and g.length > 0]
        if lines:
            lines = shapely.MultiLineString(lines)
            close = shapely.dwithin(net, lines, 5 * SAME_LINE_M)    # a large hall has thousands of lines
            near = shapely.multilinestrings(net[close])
            new = attach(near, lines)
            if new:
                net = np.concatenate([net[~close], shapely.get_parts(shapely.union_all([near, *new], grid_size=GRID_M))])
    cells = shapely.get_parts(shapely.polygonize(net))
    cells = [c for c in cells if footprint.contains(c.representative_point())]
    spokes = rim(footprint, cells, roofs) + necks(cells, net)
    # A line that just misses a corner of the footprint would give a roof a spike without width there.
    corners = shapely.MultiPoint(shapely.get_coordinates(footprint))
    net = shapely.set_precision(shapely.snap([*net, *spokes], corners, 5 * GRID_M), GRID_M)
    net = shapely.union_all(net[shapely.length(net) > 0], grid_size=GRID_M)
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
    miss = misses(planes, points)
    owner = np.where(miss.min(0) < 0.15, miss.argmin(0), -1)
    bare = ~shapely.contains_xy(shapely.union_all([r.shape for r in roofs], grid_size=GRID_M), points[:, 0], points[:, 1])
    mine = [points[bare & (owner == k), :2] for k in range(len(planes))]
    out = []
    for i in range(len(planes)):
        for j in range(i):
            if min(len(mine[i]), len(mine[j])) < 5:
                continue
            a, b, c = np.subtract(planes[i], planes[j])
            n = np.hypot(a, b)
            if n < 0.05:
                continue
            close = [q[np.abs(q @ (a, b) + c) < n] for q in (mine[i], mine[j])]     # within 1 m of it
            if min(len(q) for q in close) < 5:
                continue
            m = np.concatenate(close).mean(0)
            foot = m - (a * m[0] + b * m[1] + c) / n ** 2 * np.array([a, b])
            along = np.array([-b, a]) / n * 500
            out.append((min(len(q) for q in close), LineString([foot - along, foot + along])))
    if len(out) > MOST_SEAMS:       # dense old blocks: keep the ones with the most points
        out = sorted(out, key=lambda s: -s[0])[:MOST_SEAMS]
    return [line for _, line in out]


def drop_superstructures(cells, label, planes, border, area):
    """Give chimneys, dormers and housings the roof they stand on. LoD2 has the main roof slopes only.

    One is a small group of roof pieces that rises above the roof around it."""
    corners = [shapely.get_coordinates(c) for c in cells]
    tried = True
    while tried:
        tried = False
        found = pieces(cells, label, border)
        small = {i for m in found if area[m].sum() < DORMER_M2 for i in m}
        groups = pieces(cells, [i in small for i in range(len(cells))], border)
        groups = [g for g in groups if g[0] in small] + [m for m in found if m[0] in small]
        moved = set()
        for g in sorted(groups, key=lambda g: area[g].sum()):
            inside, around = set(g), defaultdict(float)
            if inside & moved:
                continue
            for i in g:
                for j, d in border[i].items():
                    if j not in inside:
                        around[label[j]] += d
            if not around:
                continue
            base = max(around, key=around.get)
            whole = shapely.union_all([cells[i] for i in g])
            # A chimney may stand on a ridge, between several roofs.
            next_to = sum(around.values()) if area[g].sum() <= CHIMNEY_M2 else around[base]
            if area[g].sum() > DORMER_M2 or next_to < AROUND * whole.length or base in {label[i] for i in g}:
                continue
            up = [height(np.subtract(planes[label[i]], planes[base]), corners[i]) for i in g]
            if min(u.min() for u in up) < -0.3 or np.average([u.mean() for u in up], weights=area[g]) < 0.2:
                continue
            for i in g:
                label[i] = base
            moved |= inside
            tried = True


def assign(cells, roofs, extra, points, details=False):
    """One plane per cell. The LiDAR decides where there is some, the outlines elsewhere.

    The labels minimise: misfit to the LiDAR (m, at most MISFIT_CAP_M) x cell area
    + BORDER_COST x length of the borders between roofs. Returns labels, planes and the
    area no roof outline covered.
    """
    planes = list(dict.fromkeys([r.plane for r in roofs] + list(extra)))
    which, cell = shapely.STRtree(cells).query(shapely.points(points[:, :2]), "within")
    order = np.argsort(cell, kind="stable")
    inside = np.split(points[which[order]], np.searchsorted(cell[order], np.arange(1, len(cells))))
    if not planes and not len(points):
        return None, None, 0.0
    # New planes, for parts whose LiDAR fits no known roof.
    if not planes:
        planes.append(plain_roof(points))
    for i, q in enumerate(inside):
        if len(q) >= GAP_POINTS:
            best = np.median(misses(planes, q), axis=1).min()
            if best > GAP_FIT_M and np.median(misses([new := plain_roof(q)], q)) < best / 2:
                planes.append(new)
    area = np.array([c.area for c in cells])
    cost = np.zeros((len(cells), len(planes)))
    label, filled = [], 0.0
    edge = shapely.union_all(cells, grid_size=GRID_M).boundary
    some = points[::len(points) // 5000 + 1]
    index = {p: k for k, p in enumerate(planes)}
    for i, (c, q) in enumerate(zip(cells, inside)):
        p = c.representative_point()
        over = [r for r in roofs if r.shape.contains(p)]
        filled += 0 if over else area[i]
        first = index[max(over, key=lambda r: height(r.plane, (p.x, p.y))).plane] if over else None
        strip = c.buffer(-THIN_M / 2).is_empty and c.distance(edge) < GRID_M
        if strip and first is None:     # between the outline and the footprint: its LiDAR lies on the facade
            q = q[:0]
        elif len(q) >= GAP_POINTS or (len(q) >= 3 and len(q) / area[i] > 3):
            cost[i] = np.minimum(misses(planes, q), MISFIT_CAP_M).mean(1) * area[i]
        elif first is not None:
            cost[i] = 0.2 * area[i]     # no LiDAR: keep the outline's roof unless a border says otherwise
            cost[i, first] = 0
        elif not strip and len(some):   # neither: a roof about as high as the nearest LiDAR
            z = np.median(some[np.argsort(np.hypot(*(some[:, :2] - [p.x, p.y]).T))[:GAP_POINTS], 2])
            ends = shapely.get_coordinates(c)
            cost[i] = 0.1 * area[i] * misses(planes, np.c_[ends, np.full(len(ends), z)]).clip(max=MISFIT_CAP_M).mean(1)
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

    if not details:
        drop_superstructures(cells, label, planes, border, area)

    # Small and thin roof pieces join the neighbour that fits best, or that they touch most.
    changed = True
    while changed:
        changed, moved = False, set()
        for members in sorted(pieces(cells, label, border), key=lambda m: area[m].sum()):
            around = defaultdict(float)
            for i in members:
                for j, d in border[i].items():
                    if label[j] != label[i]:
                        around[label[j]] += d
            if not around or moved & {*members, *(j for i in members for j in border[i])}:
                continue            # a piece next to a change waits for the next round
            shape = shapely.union_all([cells[i] for i in members])
            own = cost[members].sum(0)
            k = min(around, key=lambda k: own[k] - BORDER_COST * around[k])
            now = own[label[members[0]]]
            unlike = shape.area < PART_M2 and now > UNLIKE_M * shape.area and own[k] - now < UNLIKE_M / 2 * shape.area
            if shape.area < SMALL_M2 or unlike or shape.buffer(-THIN_M / 2).is_empty:
                for i in members:
                    label[i] = k
                moved.update(members)
                changed = True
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


def tilt(a, t):
    """How far the corners `a` lie from the planes through a[t[0]], a[t[1]], a[t[2]], in height."""
    n = np.cross(a[t[1]] - a[t[0]], a[t[2]] - a[t[0]])
    flat = np.abs(n[:, 2]) < 1e-9
    slope = n[:, :2] / np.where(flat, 1, n[:, 2])[:, None]
    away = a[None] - a[t[0]][:, None]
    miss = np.abs(away[..., 2] + (away[..., :2] * slope[:, None]).sum(2)).max(1)
    return np.where(flat, np.inf, miss)


def well_started(ring):
    """The ring from the corner whose first three real corners give the plane of the roof best,
    or span the widest triangle where that makes no difference.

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
    miss = tilt(a, skip)
    skip, plain = spread(a, skip), spread(a, plain)
    skip[miss > max(0.03, miss.min())] = 0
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


def build(footprint, roofs, floor, points=np.empty((0, 3)), extra=(), details=False):
    """Faces of the closed building, and the footprint area no roof outline covered (m2).

    `extra`: planes of roofs that were found without an outline.
    `details`: keep chimneys and dormers.
    """
    footprint = shapely.set_precision(shapely.make_valid(footprint), GRID_M)
    parts = polygons(footprint)
    if not parts:
        return [], 0.0
    footprint = shapely.union_all(parts)
    roofs = joined(roofs)
    known = list(dict.fromkeys([r.plane for r in roofs] + list(extra)))
    cells = cut(footprint, roofs, seams(footprint, roofs, known, points))
    label, planes, filled = assign(cells, roofs, extra, points, details)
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
    every = np.array(list(out))
    for v in list(out):
        inner = {n for n in out[v] | into[v]}
        if len(inner) != 2:
            continue
        a, c = inner
        outside = any(None in edges[e] for e in ((a, v), (v, a), (v, c), (c, v)) if e in edges)
        if not straight(a, v, c, GRID_M * 0.75 if outside else JOG_M) or (a, c) in edges or (c, a) in edges:
            continue
        if not straight(a, v, c, GRID_M * 0.75):        # no other corner may end up on the wrong side of the line
            swept = LineString([a, v, c, a]).convex_hull.buffer(GRID_M)
            x0, y0, x1, y1 = swept.bounds
            near = every[(every[:, 0] > x0) & (every[:, 0] < x1) & (every[:, 1] > y0) & (every[:, 1] < y1)]
            if shapely.contains_xy(swept, near[:, 0], near[:, 1]).sum() > sum(tuple(w) in (a, v, c) for w in near.tolist()):
                continue
        for a, c in ((a, c), (c, a)):
            if (a, v) in edges and (v, c) in edges and edges[a, v] == edges[v, c]:
                edges[a, c] = edges.pop((a, v))
                edges.pop((v, c))
                out[a].discard(v), out[a].add(c)
                into[c].discard(v), into[c].add(a)

    before = 0
    while len(edges) != before:         # joining two corners can bring others together
        before = len(edges)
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
            faces.append(Face("roof", well_started([(*v, top[v, k]) for v in outer]), [[(*v, top[v, k]) for v in h] for h in holes]))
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
