# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Antoine Durand
"""python3 -m unittest discover tools/lod2-benchmark"""
import unittest

import numpy as np
import shapely
import shapely.affinity
from shapely.geometry import Polygon, box

import solid
from solid import Roof, build, open_edges


def area(faces, kind):
    out = 0.0
    for f in faces:
        if f.kind == kind:
            out += Polygon([c[:2] for c in f.outer], [[c[:2] for c in h] for h in f.holes]).area
    return out


def volume(faces):
    total = 0.0
    for f in faces:
        for ring in (f.outer, *f.holes):
            p = np.array(ring)
            total += sum(p[0] @ np.cross(p[i], p[i + 1]) for i in range(1, len(p) - 1)) / 6
    return total


class Build(unittest.TestCase):
    def check(self, faces, footprint):
        self.assertAlmostEqual(open_edges(faces), 0)
        self.assertAlmostEqual(area(faces, "roof"), footprint.area, places=1)
        self.assertAlmostEqual(area(faces, "ground"), footprint.area, places=1)

    def test_gable(self):
        plan = box(0, 0, 10, 8)
        roofs = [Roof(box(0, 0, 10, 4), (0, 0.5, 3)), Roof(box(0, 4, 10, 8), (0, -0.5, 7))]
        faces, gap = build(plan, roofs, 0.0)
        self.check(faces, plan)
        self.assertEqual(sum(f.kind == "roof" for f in faces), 2)
        self.assertEqual(sum(f.kind == "wall" for f in faces), 6)   # the gable walls are split at the ridge
        self.assertAlmostEqual(volume(faces), 10 * 8 * 4, places=1)
        self.assertEqual(gap, 0)

    def test_almost_equal_outlines_leave_no_sliver(self):
        plan = box(0, 0, 10, 8)
        roofs = [Roof(box(0.03, 0.02, 9.96, 4.04), (0, 0.5, 3)), Roof(box(-0.05, 3.97, 10.02, 7.95), (0, -0.5, 7))]
        faces, _ = build(plan, roofs, 0.0)
        self.check(faces, plan)
        self.assertEqual(sum(f.kind == "roof" for f in faces), 2)
        self.assertAlmostEqual(max(c[2] for f in faces for c in f.outer), 5, places=1)

    def test_step_courtyard_and_crossing_roofs(self):
        plan = Polygon(box(0, 0, 20, 20).exterior.coords, [box(8, 8, 12, 12).exterior.coords])
        roofs = [Roof(box(0, 0, 10, 20), (0, 0, 9)), Roof(box(10, 0, 20, 20), (0, 0.5, 4))]
        faces, _ = build(plan, roofs, 0.0)
        self.check(faces, plan)

    def test_lidar_overrules_a_wrong_roof(self):
        plan = box(0, 0, 10, 10)
        xy = np.random.default_rng(1).uniform(0, 10, (2000, 2))
        points = np.c_[xy, np.full(2000, 5.0)]
        faces, _ = build(plan, [Roof(plan, (0, 0, 9))], 0.0, points, [(0.0, 0.0, 5.0)])
        self.assertEqual({c[2] for f in faces if f.kind == "roof" for c in f.outer}, {5.0})

    def test_random_piles_are_closed(self):
        rng = np.random.default_rng(3)
        for _ in range(60):
            plan = box(0, 0, *rng.uniform(6, 20, 2))
            roofs = []
            for _ in range(rng.integers(1, 7)):
                at = rng.uniform(-2, 16, 2)
                shape = shapely.affinity.rotate(box(*at, *(at + rng.uniform(2, 12, 2))), rng.uniform(0, 90))
                roofs.append(Roof(shape, (*rng.uniform(-0.8, 0.8, 2), rng.uniform(4, 12))))
            faces, _ = build(plan, roofs, -20.0)
            self.check(faces, plan)

    def test_first_corners_of_a_roof_are_not_in_line(self):
        ring = [(10, 0), (10, 0.02), (10, 8), (0, 8), (0, 0)]
        start = np.array(solid.well_started(ring))[:3]
        self.assertGreater(abs(np.cross(np.r_[start[1] - start[0], 0], np.r_[start[2] - start[0], 0])[2]), 50)


if __name__ == "__main__":
    unittest.main()
