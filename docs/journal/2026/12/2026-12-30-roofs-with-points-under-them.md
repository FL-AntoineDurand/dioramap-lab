---
id: "2026-12-30-roofs-with-points-under-them"
date: 2026-12-30
title: "Points seen under a small roof no longer rule it out"
tags: [planes, viewer, synthetic, v7]
category: bugfix
status: concluded
refs: ["2026-12-30-slopes-with-few-points", "2026-12-30-room-under-a-roof"]
pipeline: v7
---

# Real roofs were taken for hedges

All roof changes of 2026-12-30 were compared step by step, on synthetic houses, benchmark buildings and four places
in `viewer-buildings`. One loss was left on main: small houses in Delft (52.0116, 4.3571), Caen (49.1829, -0.3707) and
Chenonceau (47.3249, 1.0703) lost 10 to 26 % of their points from `v7-grow-refit-merge` v15 on, and four of them fell
under the 60 % a model needs.

## Why

v15 finds flat patches among the points nobody owns, and asked two questions: do the points show the slope, and does the
laser see nothing under it (0.25 to 1.5 m below, at most 20 % of the patch's own number)? The second one was meant for hedges
and trees. But the points were also counted when they lie beside the edge, and a real small roof often has a wall or a lower
roof there. In Delft 173 finds of patches that were large enough for v14 were thrown away.

## What changed

v16 drops the second question. It is not needed any more: since `v7-boundary-topology` v7 a plane counts as a roof only when a
room fits under it, and this sorts out the hedges and cars.

## Results

| Check | v15 | v16 |
|---|---|---|
| Delft, points explained | 84.97 % | 86.16 % |
| Caen | 88.29 % | 88.63 % |
| Saclay | 82.88 % | 82.87 % |
| Chenonceau | 28.15 % | 27.52 % |
| 38 benchmark buildings of the suburb, points on a roof | 95.53 % | 95.69 % |
| 39 of the old town | 80.46 % | 80.88 % |
| The same 77, roofs / short sides | 2588 / 3536 | 2690 / 3763 |
| 267 synthetic houses of 13 kinds, seed 1401, false roofs | 7 | 7 |
| 88 new ones of 5 hard kinds, seed 1411, roofs / walls | 98.90 / 95.09 | 98.87 / 95.09 |

Three of the four houses have a model again: both in Delft and the one in Caen. Chenonceau gets a little worse: the castle
goes from 77 to 75 %, and the small part beside it that lost its model stays without one. Of the 355 synthetic houses one gets clearly worse
(clutter-random-1411-08-gable, roofs 97.9 to 95.4).

The synthetic houses did not show the fault: none has a small roof with a wall or a lower roof right at its edge and no plane from the first
pass.

## Tried

- Ask the question only of patches smaller than the old fixed size (1.5 m2, 0.8 m wide): Delft 86.22 %, Caen 88.53 %, but the benchmark
  gains less (95.57 / 80.58 %), and it needs both sets of numbers.

Seed 1411 is used up as well.
