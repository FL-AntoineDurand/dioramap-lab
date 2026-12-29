---
id: "2026-12-28-missing-roof-sides"
date: 2026-12-28
title: "Missing roof sides — three causes, mansard walls 29 to 100"
tags: [hemisphere-segment, boundary-polygons, wall-detect, mansard, hip, synthetic, bugfix, v7]
category: bugfix
status: concluded
refs: ["2026-03-16-lambert-antipodal-normal-merge", "2026-12-28-walls-from-roof-outlines", "2026-12-28-closed-building-shape"]
pipeline: v7
---

# Missing roof sides

Some synthetic houses lost a whole roof side. Each had its own cause.

1. **`v7-hemisphere-segment` v4.** PCA normals have a random sign, so peaks that are back to
   back are merged. The limit was dot < -0.85 (32°). A 63° mansard side and the wall on the
   *opposite* side of the house are 27° from back to back, so they were merged and the roof side
   was lost. The limit is now -0.95 (18°). -0.92 and -0.97 give the same means within 0.1.
2. **`v7-boundary-polygons-2` v6.** The outline follows the corners in their order along the
   contour. Where several corners project to the same place the order can cross itself, and the
   outline was then dropped without a message. Crossings are now undone first.
3. **`v7-wall-detect` v4.** "The LiDAR saw the ground this far under the eave" also counted
   points of the next roof side near a hip. A wall without points of its own was placed 1.4 m
   too far in. Only ground points count now.

## Results

Means over the 24 houses of `tests/roof-truth`, roofs / walls:

| Scan | Before | After |
|---|---|---|
| seed 1 (baseline) | 98.9 / 95.9 | 99.7 / 99.1 |
| seed 2 | 99.2 / 96.5 | 99.7 / 99.2 |
| random houses, seed 31 | 99.2 / 97.8 | 100 / 99.6 |
| random houses, seeds 7, 11, 47 | 100 / 99.7, 96.9, 98.2 | the same |

Mansard 82 / 29 → 99.7 / 100, dormers walls 83 → 91. Every model is still closed.

## Not better

- `hexagonal-tower` walls 97 → 95, with 0.9 m of crossing surfaces. On seed 2, `church` walls
  99 → 96. Both move by a few points from scan to scan.
- Random gables with a wall the LiDAR never hit stay near 60 to 70 on walls (seeds 11 and 47):
  the overhang is a guess there.
- On the real case of `v7.json` the model is still closed, but one roof side gains a jagged
  notch next to the front gable. There is no exact shape to score it against. Not explained yet.
