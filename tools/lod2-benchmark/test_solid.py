# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Antoine Durand
"""python3 -m unittest discover tools/lod2-benchmark"""
import unittest
from pathlib import Path
from unittest import mock

import numpy as np
import shapely
import shapely.affinity
from shapely.geometry import LineString, Polygon, box

import lod2_benchmark
import solid
from lod2_benchmark import TILED_POINTS, tiles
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

    def test_chimneys_and_dormers_are_left_out(self):
        plan = box(0, 0, 12, 8)
        gable = [Roof(box(0, 0, 12, 4), (0, 0.5, 3)), Roof(box(0, 4, 12, 8), (0, -0.5, 7))]
        chimney = Roof(box(2, 5, 3.2, 6.2), (0, 0, 7))
        ridge = Roof(box(8, 3.5, 9, 4.6), (0, 0, 7))
        dormer = [Roof(box(5, 1, 6, 3.4), (0.4, 0, 2.3)), Roof(box(6, 1, 7, 3.4), (-0.4, 0, 7.1))]
        tower = Roof(box(0, 0, 3, 3), (0, 0, 8))        # in a corner: part of the building

        def model(roofs, **how):
            xy = np.stack(np.meshgrid(np.arange(0.1, 12, 0.2), np.arange(0.1, 8, 0.2)), -1).reshape(-1, 2)
            z = np.max([np.where(shapely.contains_xy(r.shape, xy), solid.height(r.plane, xy), -99) for r in roofs], 0)
            faces, _ = build(plan, roofs, 0.0, np.c_[xy, z], **how)
            self.check(faces, plan)
            return sum(f.kind == "roof" for f in faces)

        for parts, left in (([chimney], 2), ([ridge], 2), (dormer, 2), ([tower], 3), ([chimney, ridge, *dormer, tower], 3)):
            self.assertEqual(model(gable + parts), left)
        self.assertEqual(model(gable + [chimney, *dormer], details=True), 5)
        # A raised storey stays.
        self.assertEqual(model([Roof(plan, (0, 0, 5)), Roof(box(4, 2, 8, 6), (0, 0, 8))]), 2)

    def test_lidar_overrules_a_wrong_roof(self):
        plan = box(0, 0, 10, 10)
        xy = np.random.default_rng(1).uniform(0, 10, (2000, 2))
        points = np.c_[xy, np.full(2000, 5.0)]
        faces, _ = build(plan, [Roof(plan, (0, 0, 9))], 0.0, points, [(0.0, 0.0, 5.0)])
        self.assertEqual({c[2] for f in faces if f.kind == "roof" for c in f.outer}, {5.0})

    def test_a_roof_the_pipeline_missed_follows_the_lidar(self):
        rng = np.random.default_rng(4)
        xy = rng.uniform((0, 0), (10, 8), (800, 2))
        z = 3 + 0.4 * xy[:, 0] + rng.normal(0, 0.03, 800)
        z[:200] = rng.uniform(0, 3, 200)        # a wall and other things
        faces, _ = build(box(0, 0, 10, 8), [], 0.0, np.c_[xy, z])
        top = [c for f in faces if f.kind == "roof" for c in f.outer]
        self.assertTrue(all(abs(c[2] - 3 - 0.4 * c[0]) < 0.05 for c in top), top)
        self.assertEqual(solid.plain_roof(np.c_[xy, rng.normal(5, 0.03, 800)])[:2], (0.0, 0.0))

    def test_the_strip_along_the_eaves_follows_the_roof_beside_it(self):
        # Outlines 20 cm short of the footprint, and points on the facades in the strip between.
        plan = box(0, 0, 12, 8)
        planes = [(0, 1, 3), (-1, 0, 15), (0, -1, 11), (1, 0, 3)]
        shapes = [[(0.2, 0), (11.8, 0), (8, 4), (4, 4)], [(11.8, 0), (11.8, 7.8), (8, 4)],
                  [(11.8, 7.8), (0.2, 7.8), (4, 4), (8, 4)], [(0.2, 7.8), (0.2, 0), (4, 4)]]
        xy = np.stack(np.meshgrid(np.arange(0.05, 12, 0.2), np.arange(0.05, 8, 0.2)), -1).reshape(-1, 2)
        true = np.min([solid.height(p, xy) for p in planes], 0)
        strip = (xy[:, 0] < 0.2) | (xy[:, 0] > 11.8) | (xy[:, 1] > 7.8)
        seen = true - strip * np.random.default_rng(1).uniform(0, 3, len(xy))
        faces, _ = build(plan, [Roof(Polygon(s), p) for s, p in zip(shapes, planes)], 0.0, np.c_[xy, seen])
        self.check(faces, plan)
        self.assertEqual(sum(f.kind == "roof" for f in faces), 4)
        self.assertLess(lod2_benchmark.misfit(faces, np.c_[xy, true])[1], 0.02)

    def test_passage_in_a_cell_is_closed(self):
        cell = Polygon([(0, 0), (4, 0), (4, 1.9), (4.2, 1.9), (4.2, 0), (8, 0), (8, 4), (4.2, 4), (4.2, 2.1), (4, 2.1), (4, 4), (0, 4)])
        lines = solid.necks([cell], [cell.boundary])
        self.assertEqual(len(lines), 1)
        self.assertAlmostEqual(lines[0].length, 0.2)
        self.assertEqual(solid.necks([box(0, 0, 8, 4)], [box(0, 0, 8, 4).boundary]), [])
        # A ridge that starts at one eave and stops just short of the other.
        cell, ridge = Polygon([(0, 0), (4, 0), (8, 0), (8, 4), (0, 4)]), LineString([(4, 0), (4, 3.8)])
        self.assertAlmostEqual(sum(g.length for g in solid.necks([cell], [LineString([(4, 0), (8, 0), (8, 4), (0, 4), (0, 0), (4, 0)]), ridge])), 0.2)
        ridge = LineString([(4, 0.2), (4, 3.8)])        # or short of both
        self.assertAlmostEqual(sum(g.length for g in solid.necks([cell], [cell.boundary, ridge])), 0.4)

    def test_planes_of_the_pipeline_are_in_map_coordinates(self):
        n, on = np.array([0.0, 0.6, 0.8]), np.array([888866.0, 6264577.0, 167.0])
        with mock.patch.object(lod2_benchmark, "read_flats", return_value=[]), \
                mock.patch.object(lod2_benchmark, "read_planes", return_value=[(0, "roof", n, -(n @ on)), (0, "wall", n, 0.0)]):
            _, planes = lod2_benchmark.model_roofs(Path("x"), np.array([[0, 0, 165.0], [0, 0, 170.0]]), on[:2])
        np.testing.assert_allclose(planes, [(0, -0.75, 167)], atol=1e-6)

    def test_tiles_of_a_large_roof_become_one(self):
        plan = box(0, 0, 100, 40)
        parts = tiles(plan, 3 * TILED_POINTS)
        self.assertGreater(len(parts), 4)
        self.assertAlmostEqual(sum(p.area for p in parts), plan.area, places=6)
        self.assertEqual(tiles(plan, TILED_POINTS), [plan])
        rng = np.random.default_rng(3)
        xy = rng.uniform((0, 0), (100, 40), (20000, 2))
        z = np.minimum(5 + 0.1 * xy[:, 1], 9 - 0.1 * xy[:, 1]) + rng.normal(0, 0.02, len(xy))
        roofs = []
        for p in parts:         # both sides of the ridge, a little off in every tile
            for side, plane in ((box(0, 0, 100, 20), (0, 0.1, 5)), (box(0, 20, 100, 40), (0, -0.1, 9))):
                roofs += [Roof(q, tuple(plane + rng.normal(0, (1e-4, 1e-4, 0.03)))) for q in solid.polygons(p.intersection(side))]
        points = np.c_[xy, z]
        roofs, planes = solid.one_plane(roofs, [(parts[0], (0, 0.1, 5.02)), (parts[0], (0.3, 0.3, 8))], points)
        self.assertEqual(planes, [])
        faces, _ = build(plan, roofs, 0.0, points)
        self.check(faces, plan)
        self.assertEqual(sum(f.kind == "roof" for f in faces), 2)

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
        ring = [(10, 0, 5), (10, 0.02, 5), (10, 8, 5), (0, 8, 5), (0, 0, 5)]
        start = np.array(solid.well_started(ring))[:3]
        self.assertGreater(abs(np.cross(start[1] - start[0], start[2] - start[0])[2]), 50)

    def test_first_corners_of_a_roof_give_its_plane(self):
        # A long thin end, one corner of which is 1 cm off: its triangle is the widest, and tilted.
        ring = [(0, 0, 5), (9, 0, 5), (9, 0.1, 5.01), (3, 0.1, 5), (2.9, 0.4, 5), (0.1, 0.4, 5)]
        a = np.array(solid.well_started(ring))
        m = np.cross(a[1] - a[0], a[2] - a[0])
        self.assertLess(np.abs((a - a[0]) @ m / m[2]).max(), 0.03)

    def test_roofs_without_a_point_are_dropped(self):
        xy = np.random.default_rng(1).uniform(0, 5, (200, 2))
        pts = np.c_[xy, np.full(200, 4.0)]
        real, part, made_up = Roof(box(0, 0, 5, 5), (0, 0, 4)), Roof(box(5, 0, 8, 5), (0, 0, 4)), Roof(box(8, 0, 9, 5), (0, 1.2, 4))
        self.assertEqual(lod2_benchmark.seen([real, part, made_up], pts), [real, part])

    def test_a_plain_roof_that_fits_the_points_better_is_used(self):
        fp = box(0, 0, 10, 4)
        xy = np.random.default_rng(1).uniform((0, 0), (10, 4), (400, 2))
        pts = np.c_[xy, np.where(np.arange(400) % 4, 20.0, 5.0)]    # a quarter of them on the facade
        street = Roof(fp, (0, 0, 5))
        parts = mock.Mock(exists=lambda: True, read_text=lambda: "")
        with mock.patch.object(lod2_benchmark, "model_roofs", return_value=([street], [])), \
                mock.patch.object(solid, "build", side_effect=lambda here, roofs, *a: build(here, roofs, 0.0, pts[pts[:, 2] < 9] if roofs else pts, a[2])):
            folder = mock.MagicMock()
            folder.__truediv__.return_value = parts
            info, _ = lod2_benchmark.finish((folder, [(folder, fp)], fp, pts, np.full(400, 6), 0.0, False))
        self.assertEqual((info["source"], info["points_off"]), ("lidar", 0.25))


if __name__ == "__main__":
    unittest.main()
