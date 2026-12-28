---
id: "2026-12-28-walls-from-roof-outlines"
date: 2026-12-28
title: "Walls from the roof outlines — wall score 29 to 96 on synthetic houses"
tags: [wall-detect, overhang, eave, synthetic, scoring, skip-wall-planes, v7]
category: development
status: concluded
refs: ["2026-12-28-roof-truth-synthetic-shape-check", "2026-12-28-ground-out-of-roof-cleanup", "2026-07-03-type-aware-regularization-plan"]
pipeline: v7
---

# Walls from the roof outlines

The [roof shape check](2026-12-28-roof-truth-synthetic-shape-check.md) showed that walls
were the main defect: 29 out of 100. `v7-wall-detect` took any point below and behind an
eave as proof that the wall was further in. One such point was enough to reach the 1.5 m
cap. It also ran every wall down to the lowest point of the scene, one wall per edge with
nothing joining at the corners, and delivered the raw outlines of planes fitted on wall
points.

## What v7-wall-detect v3 does

1. A roof edge carries a wall where no other roof continues it or covers it just outside.
   The LiDAR points on both sides are checked too, so a missing roof face does not get a
   wall, and an outline that spans empty space does not either.
2. The overhang is the densest distance of the points between roof and floor behind the
   eave. Eaves on one line share it. A wall without points takes the median of the walls
   that have some, else how far the ground was seen under the eaves, else 0.3 m.
3. A wall ends where its line meets the neighbouring edges of the outline: next wall, hip,
   ridge or valley.
4. It stands on the roof found just outside, else on the ground plane, and is cut where
   that changes.
5. Raw wall planes only lend their id. Their outlines are dropped, so `skipWallPlanes` is
   now on in `v7.json` (step 4 of the type-aware plan).

## Results

| House | Walls before | Walls now |
|---|---:|---:|
| flat | 98 | 100 |
| flat-steps | 47 | 97 |
| shed | 38 | 100 |
| gable | 0 | 100 |
| gable-no-overhang | 98 | 100 |
| gable-wide-eaves | 0 | 98 |
| gable-on-slope | 30 | 100 |
| saltbox | 0 | 100 |
| hip | 0 | 100 |
| pyramid | 0 | 100 |
| gambrel | 11 | 100 |
| mansard | 26 | 38 |
| butterfly | 42 | 99 |
| l-shape | 25 | 98 |
| t-shape-hip | 13 | 98 |
| cross | 23 | 100 |
| split-level | 41 | 100 |
| row-houses | 44 | 98 |
| dormers | 28 | 87 |
| church | 44 | 98 |
| hexagonal-tower | 31 | 100 |
| courtyard | 22 | 99 |
| lean-to | 17 | 100 |
| garage | 21 | 97 |
| **mean** | **29** | **96** |

Roof scores are unchanged on average (97.6).

Random houses, not in the catalogue (`--random 24 --seed N`): seed 7 went from 31 to 99.
Seed 11 gives 97; it was used to find one bug in the corner logic. Seed 23, run once at the
end, gives 93.

## What is left

- A wall the LiDAR never hit is a guess. On the random gables that score about 60, the two
  gable ends have different overhangs and at least one was not hit. The scan flies along
  one axis, so walls facing along it get no points. Crossing flight lines would help; a
  better guess would not.
- Mansard walls stay at 38, because plane detection merges one steep roof
  face with the wall below it, so the roof outline there is missing.
- Where a roof outline has a cut corner, the two walls can leave a gap of a few tens of
  centimetres. The score tolerates it, the images show it (hip, garage).
- Dormers (87) follow the errors of the small roof faces.
- Trees touching an eave can look like a continued roof. The synthetic houses have none.
