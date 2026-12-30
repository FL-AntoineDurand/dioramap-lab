#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Antoine Durand
"""viewer-buildings repeats steps of two other pipelines. Fails when a param differs.

A scene would still render, with other points or other roofs than those pipelines
give, and nothing else would tell.
"""
import json
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2] / "pipelines"
OWN = {"model-buildings", "flag-modelled-points"}


def steps(doc):
    return {s["step"]: s.get("params") for s in doc["steps"]}


def load(name):
    return json.loads((ROOT / name).read_text())


def differences(got, want, where, complete=False):
    for name, params in got.items():
        if name not in want:
            yield f"{where}: {name} is not in the reference pipeline"
        elif params != want[name]:
            yield f"{where}: {name} has {json.dumps(params)}, the reference {json.dumps(want[name])}"
    if complete:
        yield from (f"{where}: {name} is missing" for name in want if name not in got)


def main():
    mine, viewer = load("smoke/viewer-buildings.json"), load("smoke/viewer-full.json")
    # Steps after the graph is closed (exports, boxes on roofs) are not needed here.
    roofs = load("smoke/v7-from-address.json")
    names = [s["step"] for s in roofs["steps"]]
    needed = steps({"steps": roofs["steps"][: names.index("v7-close-shape") + 1]})
    for scene_only in ("canonicalize-location", "scene-credits"):
        del needed[scene_only]
    outer = steps(mine)
    nested = outer["model-buildings"]
    got = {}
    for part in ("cell", "split", "model"):
        got.update(steps(nested[part]))
    problems = list(differences({k: v for k, v in outer.items() if k not in OWN}, steps(viewer), "scene", True))
    problems += differences(got, needed, "buildings", True)
    for p in problems:
        print(p, file=sys.stderr)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
