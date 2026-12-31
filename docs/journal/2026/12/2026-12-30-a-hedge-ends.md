---
id: "2026-12-30-a-hedge-ends"
date: 2026-12-30
title: "A wall runs along the eave, a hedge ends"
tags: [walls, overhang, clutter, synthetic, v7]
category: development
status: concluded
refs: ["2026-12-30-room-under-a-roof", "2026-12-30-eaves-that-agree"]
pipeline: v7
---

# A wall runs along the eave, a hedge ends

Trees, hedges, cars and ledges beside a house cost about 3 to 5 points on walls. The same synthetic houses with nothing
beside them get 98.5 to 99.7.

## Why

`v7-wall-detect` looks for the wall behind an eave by taking the densest line of points under it. The laser looks
down steeply and often never hits the wall, but it does hit the hedge in front of it. Then the hedge is the wall.
Its place also becomes the usual overhang of the house, so the other walls move too.

## What changed

`v7-wall-detect` v9 asks if the line can be the wall of that eave. A wall runs along the whole eave. A hedge or a car
ends, and beside it the view goes on. So points that lie clearly deeper than the line (0.16 m from its middle), and
beside it (0.5 m along the eave from any of its points), speak against it. When they are more than a third
of the points of the line, it is no wall, and the overhang is guessed as for any eave without wall points.

Points straight behind the line do not count. Real walls have windows, and the laser sees into the rooms.

`bench.py --windows` gives synthetic walls windows and glass doors, through which a part of the pulses goes.

The limit was one per ten points at first. See "A tenth was too strict" below.

## Results of the first version (a tenth)

Roofs / walls. "Beside" is with trees, hedges, low boxes and ledges.

| Check | Before | After |
|---|---|---|
| 96 new houses, beside (seeds 193, 197, 199, 211) | 99.17 / 93.90 | 99.23 / 96.06 |
| the same with windows | 99.27 / 94.88 | 99.33 / 97.05 |
| the same, nothing beside them, with windows | 99.79 / 98.48 | 99.80 / 98.53 |
| scanned from one side, beside (seeds 181, 191) | 98.29 and 90.39 walls | 98.29 and 93.05 |
| random, bent rows, wings (547), from one side (557), bare places (485) | 99.29, 97.85, 95.78 walls | the same |
| Contest buildings, points on a roof | 92.2 % | 92.2 % |
| Contest buildings, sides under 1 m | 521 | 529 |
| Viewer, Delft, points explained | 85.5 % | 85.4 % |
| Viewer, suburb, points explained | 93.0 % | 92.9 % |

With windows, 9 of the 96 houses get clearly better on walls and one gets worse (clutter-wings-198-00, 100 to 92).
Seeds 113 to 179 served to choose the rule.

## A tenth was too strict

A comparison of 2026-12-31 with main, building by building, showed what the averages hid: a wall that the laser hit five
times lost its place to a single stray point beside it. The overhang then came from another eave, or from ground
seen under a wrong outline, and could be a metre off.

608 synthetic houses (2771 lines of 5 points or more under eaves that have a wall) tell how many points are seen beside
a line, per point of it. Among the 123 lines with more than a tenth, true walls have 0.17 in the middle and 0.22 at three
quarters. Lines that are no wall have 0.17 at one quarter and 0.40 in the middle. So the limit is now a third.

Roofs / walls of new houses with windows (seeds 269, 271, 277 with things beside them, 499 with bare places, 673 for
the others), before v9, with a tenth, with a third:

| Check | Before | A tenth | A third |
|---|---|---|---|
| 72 houses, things beside them | 98.97 / 96.47 | 98.97 / 96.91 | 98.97 / 97.02 |
| the same, from one side | 99.19 / 96.25 | 99.18 / 96.81 | 99.19 / 96.76 |
| 21 houses with bare places | 96.65 / 95.37 | 96.62 / 93.84 | the same as before |
| the same, from one side | 96.28 / 92.63 | 96.28 / 91.22 | the same as before |
| 96 plain, winged and patchy ones, half from one side | | | the same as before |
| All 282 houses: better, worse by more than 0.5 | | 14, 4 | 9, 1 (by 0.8) |
| Contest buildings, points on a roof, mean | 92.06 % | 92.10 % | 92.07 % |
| Contest buildings, sides under 1 m | 521 | 529 | 510 |
| Viewer, Delft, points explained | 85.51 % | 85.39 % | 85.51 % |
| Viewer, suburb, points explained | 92.95 % | 92.94 % | 92.91 % |

The building in Delft keeps its walls again. Still lower than before: a house in the suburb (644477, 6846336), 99 to
97 % and 65 to 47 m2 of walls. Under that eave the ground is seen from 0.0 to 0.8 m deep all along, and points at
all depths, so there is probably no wall at the old place. Two buildings in the viewer and three contest buildings
lose 0.6 to 0.9 points. Of the lines dropped on those three, one lies at the height of a man, and one has all its points
at the same height, like a gutter.

Also tried: a fifth and six tenths (a fifth loses more in Delft, six tenths gains less beside hedges), and keeping
lines that reach higher than 3 m (no better). How thin the line is tells little: 3.5 cm for walls, 4.7 cm for others.

## Tried and rejected

- **Nothing can be seen behind a wall** (each point behind a line costs four): walls 95.1 to 97.4 on 144 synthetic
  houses, better than the rule kept. But on 68 real buildings 141 eaves lost a line, among them clear walls with some
  points in the rooms behind. The synthetic walls had no windows, so they did not show it.
- **The deepest line instead of the densest**: no change. When a hedge wins, the wall behind it has hardly any points.
- **Ground behind the line, wherever along the eave**: real walls with glass doors are lost again. At a limit of one per
  ten, clean houses with windows go from 99.4 to 98.6.
- **No distance for "deeper"**: a single ground point 3 cm behind a line of 5 points dropped a true wall (45 lost).
- **The usual overhang of a house weighed by the length of the eaves, or by their points**: some houses gain 30, others
  lose 30, and the sum depends on the seeds.

## Still open

- The usual overhang is the median of the eaves where a wall was seen, each counting the same: a stub counts like a side.
- A guessed overhang can be some decimetres off. The score hardly shows it, its tolerance is about that large.
- Trees still make a false roof now and then.
