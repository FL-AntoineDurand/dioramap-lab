# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Antoine Durand
"""Flat polygons in 3D: area, sampling, exact distance and ray hits."""
import numpy as np
import shapely
from shapely.geometry import Polygon


class Flat:
    """One planar polygon, with its own 2D frame."""

    def __init__(self, kind, outer, holes=(), overhang=False):
        self.kind, self.outer, self.holes, self.overhang = kind, np.asarray(outer, float), holes, overhang
        nxt = np.roll(self.outer, -1, 0)
        n = np.cross(self.outer - self.outer[0], nxt - self.outer[0]).sum(0)
        size = np.linalg.norm(n)
        self.shape = Polygon()
        self.area = 0.0
        if size < 1e-9:
            return
        self.n = n / size
        ref = np.array([1.0, 0, 0]) if abs(self.n[2]) > 0.9 else np.array([0, 0, 1.0])
        self.e = np.cross(ref, self.n)
        self.e /= np.linalg.norm(self.e)
        self.f = np.cross(self.n, self.e)
        self.o = self.outer.mean(0)
        shape = Polygon(self.to2d(self.outer), [self.to2d(np.asarray(h, float)) for h in holes])
        self.shape = shape if shape.is_valid else shape.buffer(0)
        self.area = self.shape.area
        shapely.prepare(self.shape)

    def to2d(self, p):
        return np.c_[(p - self.o) @ self.e, (p - self.o) @ self.f]

    def sample(self, step):
        """Points on the polygon, each standing for area / len(points)."""
        if self.area < 1e-4:
            return np.zeros((0, 3))
        x0, y0, x1, y1 = self.shape.bounds
        step = min(step, max(self.area ** 0.5 / 4, 0.02))
        u, v = np.meshgrid(np.arange(x0 + step / 2, x1, step), np.arange(y0 + step / 2, y1, step))
        u, v = u.ravel(), v.ravel()
        m = np.atleast_1d(shapely.contains_xy(self.shape, u, v)) if u.size else np.zeros(0, bool)
        if not m.any():
            q = self.shape.representative_point()
            u, v, m = np.array([q.x]), np.array([q.y]), np.array([True])
        return self.o + u[m, None] * self.e + v[m, None] * self.f

    def distance(self, p):
        """Exact distance from points to the polygon."""
        if self.area < 1e-4:
            return np.full(len(p), np.inf)
        q = self.to2d(p)
        return np.hypot((p - self.o) @ self.n, shapely.distance(self.shape, shapely.points(q)))

    def hit(self, origin, ray):
        """Ray parameter of the hit for each origin, inf where the ray misses."""
        t = np.full(len(origin), np.inf)
        c = ray @ self.n
        if self.area < 1e-4 or abs(c) < 1e-6:
            return t
        s = ((self.o - origin) @ self.n) / c
        q = self.to2d(origin + s[:, None] * ray)
        m = shapely.contains_xy(self.shape, q[:, 0], q[:, 1])
        t[m] = s[m]
        return t


def flats(faces):
    return [Flat(f.kind, f.outer, f.holes) for f in faces]
