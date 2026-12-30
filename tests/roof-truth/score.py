# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Antoine Durand
"""Compare a model's final polygons with the exact shape of the house.

For roofs and for walls separately, in square metres:
  matched  true surface that the model has, within tolerance and facing the same way
  missing  true surface that the model does not have
  extra    model surface that is not on a true surface, plus doubled-up surface
  score    100 * matched / (matched + missing + extra)

`corner_m` is the distance from the worst model roof corner to the nearest true
corner or edge, because one bad corner barely moves the areas.
"""
import numpy as np

ROOF_TOL_M = 0.30
WALL_TOL_M = 0.50       # walls are thinly sampled by an airborne scanner
SAME_WAY = np.cos(np.radians(25))
STEP_M = 0.20


def on_surface(faces, others, tol):
    """(area on `others`, total area) of `faces`."""
    hit = total = 0.0
    for f in faces:
        p = f.sample(STEP_M)
        if not len(p):
            continue
        ok = np.zeros(len(p), bool)
        for g in others:
            if g.area > 1e-4 and abs(f.n @ g.n) > SAME_WAY:
                ok |= g.distance(p) <= tol
        hit += f.area * ok.mean()
        total += f.area
    return hit, total


def compare(truth, model, kind, tol):
    t, m = ([f for f in fs if f.kind == kind] for fs in (truth, model))
    matched, true_area = on_surface(t, m, tol)
    good, model_area = on_surface(m, t, tol)
    missing = true_area - matched
    extra = (model_area - good) + max(0.0, good - matched)
    return {"score": 100 * matched / (matched + missing + extra) if true_area + extra else 0.0,
            "true_m2": true_area, "model_m2": model_area, "missing_m2": missing, "extra_m2": extra}


def false_roofs(truth, model):
    """Areas of the model roofs that lie for the most part on no true roof, overhangs left out."""
    true = [f for f in truth if f.kind == "roof"]
    out = []
    for f in model:
        if f.kind == "roof" and not f.overhang and f.area > 0.2:
            good, area = on_surface([f], true, ROOF_TOL_M)
            if good < area / 2:
                out.append(round(float(f.area), 2))
    return out


def segments(faces):
    for f in faces:
        ring = np.vstack([f.outer, f.outer[:1]])
        yield from zip(ring[:-1], ring[1:])


def worst_corner(truth, model):
    """Largest distance from a model roof corner to a true roof edge."""
    corners = [f.outer for f in model if f.kind == "roof" and f.area > 1e-4]
    if not corners:
        return None
    p, best = np.vstack(corners), np.inf
    for a, b in segments([f for f in truth if f.kind == "roof"]):
        d = b - a
        s = np.clip((p - a) @ d / max(d @ d, 1e-12), 0, 1)
        best = np.minimum(best, np.linalg.norm(p - a - s[:, None] * d, axis=1))
    return float(best.max())


def score(truth, model):
    return {"roof": compare(truth, model, "roof", ROOF_TOL_M),
            "wall": compare(truth, model, "wall", WALL_TOL_M),
            "false_roofs": false_roofs(truth, model),
            "corner_m": worst_corner(truth, model)}
