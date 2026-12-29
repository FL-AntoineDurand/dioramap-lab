# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Antoine Durand
"""Draw scan, true shape and model side by side."""
import numpy as np
from PIL import Image, ImageDraw, ImageFont

from surface import flats

COLOURS = {"roof": (205, 92, 66), "wall": (200, 196, 184), "ground": (120, 130, 110)}
W, H, TITLE = 520, 400, 34
FINE = 2        # drawn this much larger, then reduced, so that pixels do not look like jagged edges
SUN = np.array([0.35, -0.5, 0.79])


def camera(points, azimuth=-55, elevation=32):
    a, e = np.radians([azimuth, elevation])
    away = -np.array([np.cos(e) * np.cos(a), np.cos(e) * np.sin(a), np.sin(e)])
    right = np.array([-np.sin(a), np.cos(a), 0])
    up = np.cross(right, away)
    lo, hi = points.min(0), points.max(0)
    x, y = (points - (lo + hi) / 2) @ right, (points - (lo + hi) / 2) @ up
    # Leave a margin so that stray model surface stays visible.
    scale = 0.68 * min(W / np.ptp(x), H / np.ptp(y))
    return (lo + hi) / 2, right, up, away, scale


def draw(points, colours, cam, size=2):
    centre, right, up, away, scale = cam
    w, h, scale, size = FINE * W, FINE * H, FINE * scale, FINE * size
    v = points - centre
    x, y, depth = (w / 2 + v @ right * scale).astype(int), (h / 2 - v @ up * scale).astype(int), v @ away
    grid = [(dx, dy) for dx in range(size) for dy in range(size)]
    x, y = (np.concatenate([a + g[k] for g in grid]) for k, a in enumerate((x, y)))
    depth, colours = np.tile(depth, len(grid)), np.tile(colours, (len(grid), 1))
    ok = (x >= 0) & (x < w) & (y >= 0) & (y < h)
    order = np.flatnonzero(ok)[np.argsort(-depth[ok], kind="stable")]   # near drawn last
    img = np.full((h, w, 3), 250, "u1")
    img[y[order], x[order]] = colours[order]
    return Image.fromarray(img).resize((W, H), Image.LANCZOS)


def paint(faces, cam):
    pts, cols = [np.zeros((0, 3))], [np.zeros((0, 3), "u1")]
    for i, f in enumerate(faces):
        p = f.sample(1.6 / cam[4] / FINE)
        if len(p):
            light = (0.55 + 0.45 * abs(f.n @ SUN)) * (0.9 + 0.2 * (i * 0.618 % 1))
            pts.append(p)
            cols.append(np.tile(np.clip(np.array(COLOURS[f.kind]) * light, 0, 255).astype("u1"), (len(p), 1)))
    return draw(np.concatenate(pts), np.concatenate(cols), cam)


def row(house, scan, model, title):
    truth = flats(house.faces)
    cam = camera(np.vstack([f.outer for f in truth]))
    pos, cls = scan[:2]
    p = pos[cls == 6]
    q = np.clip((p[:, 2:] - p[:, 2].min()) / max(np.ptp(p[:, 2]), 1e-6), 0, 1)
    heat = (np.array([60, 80, 200]) * (1 - q) + np.array([240, 120, 30]) * q).astype("u1")
    out = Image.new("RGB", (3 * W, H + TITLE), "white")
    for i, im in enumerate((draw(p, heat, cam), paint(truth, cam), paint(model, cam))):
        out.paste(im, (i * W, TITLE))
    ImageDraw.Draw(out).text((10, 7), title, font=ImageFont.load_default(18), fill=(120, 0, 0))
    return out


def sheet(rows, path):
    out = Image.new("RGB", (3 * W, TITLE + sum(r.height for r in rows)), "white")
    for i, t in enumerate(("Laser points on the building", "True shape", "Model")):
        ImageDraw.Draw(out).text((i * W + 10, 7), t, font=ImageFont.load_default(20), fill=(0, 0, 0))
    y = TITLE
    for r in rows:
        out.paste(r, (0, y))
        y += r.height
    out.save(path)
