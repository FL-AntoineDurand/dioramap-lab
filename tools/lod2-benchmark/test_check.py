# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Antoine Durand
"""The output file, and the checker itself: every way to break a file must be reported.

python3 -m unittest discover tools/lod2-benchmark"""
import copy
import json
import unittest

import numpy as np
import shapely
import shapely.affinity
from shapely.geometry import Polygon, box

import check
from lod2_benchmark import cityjson
from solid import Roof, build

AT = np.array([892000.0, 6247000.0, 0.0])


def example(geometry="MultiSurface"):
    """A gable house, a tower with a courtyard, and the footprints of both."""
    gable = box(0, 0, 10, 8)
    yard = Polygon(box(30, 0, 50, 20).exterior.coords, [box(38, 8, 42, 12).exterior.coords])
    made = {"house": (gable, [Roof(box(0, 0, 10, 4), (0, 0.5, 3)), Roof(box(0, 4, 10, 8), (0, -0.5, 7))]),
            "yard": (yard, [Roof(box(30, 0, 40, 20), (0, 0, 9)), Roof(box(40, 0, 50, 20), (0, 0.1, 4))])}
    buildings, footprints = {}, {}
    for name, (plan, roofs) in made.items():
        faces, _ = build(plan, roofs, 0.0)
        buildings[name] = {"source": "pipeline"}, [
            (f.kind, [[tuple(np.round(AT + c, 3)) for c in r] for r in (f.outer, *f.holes)]) for f in faces]
        footprints[name] = shapely.transform(plan, lambda xy: xy + AT[:2])
    return json.loads(json.dumps(cityjson(buildings, geometry))), footprints


def faces_of(doc, name, kind):
    g = doc["CityObjects"][name]["geometry"][0]
    return [i for i, v in enumerate(g["semantics"]["values"]) if g["semantics"]["surfaces"][v]["type"] == kind]


class Output(unittest.TestCase):
    def test_file_is_right(self):
        for geometry in ("MultiSurface", "Solid"):
            doc, footprints = example(geometry)
            self.assertEqual(check.check(doc, footprints), [], geometry)

    def test_coordinates_survive(self):
        doc, _ = example()
        at = np.concatenate([r for _, rings in check.read(doc)["house"] for r in rings])
        np.testing.assert_allclose(at.min(0), AT + [0, 0, 0], atol=1e-6)
        np.testing.assert_allclose(at.max(0), AT + [10, 8, 5], atol=1e-6)

    def test_a_file_equals_itself_and_not_a_raised_one(self):
        doc, _ = example()
        higher = copy.deepcopy(doc)
        higher["transform"]["translate"][2] += 1
        a, b = check.read(doc), check.read(higher)
        self.assertEqual({r[0] for r in check.compare(a, a).values()}, {0.0})
        for rmse, roofs, want in check.compare(b, a).values():
            self.assertAlmostEqual(rmse, 1, places=6)
            self.assertEqual(roofs, want)


class Checker(unittest.TestCase):
    def broken(self, change, expect):
        doc, footprints = example()
        change(doc, doc["CityObjects"]["house"]["geometry"][0], footprints)
        problems = check.check(doc, footprints)
        self.assertTrue(any(expect in p for p in problems), f"wanted '{expect}', got {problems}")

    def test_format(self):
        self.broken(lambda d, g, f: d.pop("transform"), "schema")
        self.broken(lambda d, g, f: d.update(version="1.1"), "schema")
        self.broken(lambda d, g, f: g["semantics"]["surfaces"][0].update(type="Roof"), "schema")
        self.broken(lambda d, g, f: d["metadata"].update(referenceSystem="https://www.opengis.net/def/crs/EPSG/0/4326"), "EPSG:2154")
        self.broken(lambda d, g, f: g.update(lod="1"), "LoD 2")
        self.broken(lambda d, g, f: g["semantics"]["values"].pop(), "one semantic surface per face")
        self.broken(lambda d, g, f: g["boundaries"][0][0].__setitem__(0, 9999), "out of range")
        self.broken(lambda d, g, f: d["vertices"].append([1, 2, 3]), "not used")
        self.broken(lambda d, g, f: d["metadata"].update(geographicalExtent=[0, 0, 0, 1, 1, 1]), "geographicalExtent")

    def test_shape(self):
        def drop(d, g, f):
            i = faces_of(d, "house", "WallSurface")[0]
            g["boundaries"].pop(i), g["semantics"]["values"].pop(i)

        def bend(d, g, f):
            roof = g["boundaries"][faces_of(d, "house", "RoofSurface")[0]][0]
            d["vertices"][roof[0]][2] += 500

        def flip(d, g, f):
            for face in g["boundaries"]:
                face[0].reverse()

        def relabel(d, g, f):
            for s in g["semantics"]["surfaces"]:
                s["type"] = "RoofSurface"

        def repeat(d, g, f):
            ring = g["boundaries"][0][0]
            ring.insert(1, ring[0])

        self.broken(drop, "not closed")
        self.broken(bend, "not flat")
        self.broken(flip, "inside out")
        self.broken(flip, "roof does not face up")
        self.broken(relabel, "no WallSurface")
        self.broken(repeat, "corner used twice")

    def test_footprints(self):
        self.broken(lambda d, g, f: f.update(shed=box(0, 0, 1, 1)), "shed: footprint without a building")
        self.broken(lambda d, g, f: f.pop("yard"), "yard: building without a footprint")
        self.broken(lambda d, g, f: f.update(house=shapely.affinity.translate(f["house"], 0.5, 0)), "does not fill the footprint")
        self.broken(lambda d, g, f: f.update(yard=Polygon(f["yard"].exterior)), "does not fill the footprint")

    def test_pyscoring_traps(self):
        ring = np.array([(0, 0, 3), (5, 0.3, 3), (10, 0, 3), (10, 8, 3), (0, 8, 3)], float)
        self.assertEqual(len(check.scorer_corners(ring)), 3)
        line = np.array([(0, 0, 3), (0, 4, 3), (-2, 4, 3), (-2, 0, 3)], float)
        np.testing.assert_array_equal(check.scorer_corners(line), line[:3])
        # A corner sticking out and back on one line: the first three real corners are in line.
        spike = [np.array([(5, 0, 3), (5, 9, 3), (5, 6, 3), (0, 6, 3), (0, 0, 3)], float)]
        problems = check.check_building([("RoofSurface", spike)])
        self.assertTrue(any("PyScoring would stop" in p for p in problems), problems)


if __name__ == "__main__":
    unittest.main()
