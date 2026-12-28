---
id: "2026-12-28-closed-building-shape"
date: 2026-12-28
title: "One closed building shape — no gaps, no crossing walls"
tags: [close-shape, watertight, walls, overhang, synthetic, scoring, v7]
category: development
status: concluded
refs: ["2026-12-28-walls-from-roof-outlines", "2026-12-28-roof-truth-synthetic-shape-check"]
pipeline: v7
---

# One closed building shape

Until now the model was a set of separate polygons. On the 24 synthetic houses a model had
213 m of open edges on average, and surfaces cut through each other along 1.9 m (20 m on
`cross`). Measuring a volume or computing the sun on such a model is not possible.

## Why not repair the polygons

Snapping corners and trimming walls against each other needs a rule for every way two
polygons can miss each other, and a missed case leaves a hole. `v7-close-shape` rebuilds
the shape instead, in a way that cannot leave one:

1. Full lines cut the plan into cells: creases between roof planes, walls, eaves, other
   roof edges.
2. Each cell gets one roof, or nothing. The roof polygons vote, and a small cost on wall
   area removes steps and notches that the data hardly supports.
3. A wall stands wherever two neighbouring cells differ in height. The floor closes the
   bottom.

Neighbouring cells share their corners, so every edge joins two faces by construction. The
steps after that (joining close corners, dropping corners on straight edges) act on all
faces at once and keep this property. Overhangs are separate faces with their own flag.

The details are in `steps/v7/v7-close-shape.doc.json`.

## Results

| 24 houses | Before | Now |
|---|---:|---:|
| closed models | 0 | 24 |
| open edges, mean | 213 m | 0 m |
| crossing surfaces, mean | 1.9 m | 0.05 m |
| roofs | 97.6 | 98.9 |
| walls | 96.0 | 95.9 |

The volume is within 2.5 % of the true one, except on two houses: `gable-wide-eaves`
(+10 %, the laser gives no hint of its 1 m overhangs) and `mansard` (-19 %). What still crosses is 1.2 m of
overhang at the inner corners of `cross`, a few centimetres deep.

Biggest gains: roofs of `cross` 87 to 100, `l-shape` 92 to 99 and `dormers` 87 to 96. Losses:
walls of `mansard` 38 to 29, `dormers` 87 to 83 and `hexagonal-tower` 100 to 97.

Random houses, all closed: seed 7 roofs 100 and walls 99.7, seed 11 100 and 96.9. Seed 31, run
once at the end: roofs 98.6 to 99.2, walls 96.6 to 97.8. A unit test also closes 600 random piles of
tilted roofs and walls.

The real building `dahouet` had 598 m of open edges and now has none. There is no score for
it, because its exact shape is not known. The step takes about 0.2 s on it.

## What is left

- A roof side that plane detection missed is closed with a wall (`random-31-01-hip`,
  `mansard`). The model is watertight, but wrong there. This is the next defect to fix.
- On `l-shape`, the wing roof outline runs 0.4 m past the gable wall of the main house, and
  a small piece of building is now built under it.
- One block of touching roofs has one floor, so a building on terraces gets the ground most
  of its walls stand on.
- The `model-score` steps still read the graph before this step.
