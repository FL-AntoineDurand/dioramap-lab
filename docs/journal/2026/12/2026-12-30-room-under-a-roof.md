---
id: "2026-12-30-room-under-a-roof"
date: 2026-12-30
title: "A roof has a room under it"
tags: [planes, false-roofs, clutter, synthetic, v7]
category: development
status: concluded
refs: ["2026-12-30-slopes-with-few-points", "2026-12-30-whole-sides"]
pipeline: v7
---

# Small roofs that are not real

Models of contest buildings have small roofs that do not look real. The synthetic houses had none, because nothing
stood beside them.

## What they are

On 68 contest buildings, 234 of 476 roofs are smaller than 12 m2. (Counts in earlier entries, such as 928 roofs,
include the strips of overhang.) 129 of the 234 fit less than three quarters of the laser points over them.
Cuts through some of them show canopies, sills, tops of plinths and other ledges along a wall.

`bench.py --random N --clutter` now puts such things beside the houses: trees, hedges, low boxes (cars, bins,
tanks) and ledges on the walls. The survey marks a part of them as building. The new number "false" counts the roofs
of the model that lie for the most part on no true roof. It was 70 on the first 96 houses: 45 low boxes, 15 ledges,
the others hedges, a tree and two on nothing.

## Why

A plane was a roof when it was neither steep nor on ground points. Nothing asked whether it covers anything.

## What changed

`v7-boundary-topology` v7, the step that decides what a plane is, asks if there is a room under it:

- **It is high enough.** Its highest point is at least 1.8 m above the lowest ground within 4 m.
- **It is no strip in front of a wall.** It is wider than 0.9 m, or nothing rises behind it: fewer than 90 % of its
  points have something 0.5 m or more above the plane within 0.7 m.

On 64 houses with such things and 32 with bare places, none of the 473 planes on true roofs failed, and 96 of the
109 others did. Planes that fail are typed `other`. They keep an outline
(`v7-roof-outlines` v3), so that a wall behind a car is measured as before, but they carry no walls
(`v7-wall-detect` v7) and are no part of the model (`v7-close-shape` v11).

## Results

Roofs / walls, 32 houses with things beside them per seed.

| Check | Before | After |
|---|---|---|
| New seeds 19, 23, 29, 43, 47 | 98.09 / 93.85 | 99.36 / 94.96 |
| False roofs there | 106 | 8 |
| The same, scanned from one side, seeds 37, 41, 53 | 96.29 / 86.36 | 97.65 / 88.41 |
| False roofs there | 63 | 8 |
| Houses without such things, with bare places (115), others (403) | 97.50 / 94.00, 99.69 / 97.77 | the same |
| Standard houses, 49 houses in rows | 99.71 / 97.50, 99.6 / 99.8 | the same |
| Chimneys and units found (rooftop.py, seed 1) | 69 of 71 | the same |
| 68 contest buildings, points on a roof | 92.3 % | 92.2 % |
| Small roofs there | 234 | 210 |
| Real building, faces / short sides | 85 / 17 | 70 / 12 |

No house of the new seeds gets noticeably worse. One of those scanned from one side does: clutter-random-41-15 loses 45 on walls,
because its walls, which the laser did not hit, move by about 0.4 m, close to the tolerance of the score.
Seeds 11, 13 and 17 served to choose the rules.

## A building without walls

After v15 of `v7-grow-refit-merge` a large building in the viewer (48.7145, 2.2457) had no walls and no floor. The
chain of causes:

- A small steep plane of about 2 m2 at its side had become a roof.
- Under an eave the laser sees nothing, so `v7-close-shape` runs a lower roof on to the wall, up to 1.5 m. At 70
  degrees that is 4 m down: 4.6 m under the ground.
- The step then lowered the floor of the whole building so that it passes under that roof.
- `model-buildings` leaves out faces that reach more than 2 m past the laser points: here every wall and the floor.

The room rule removes this plane, but any steep roof near the ground could do the same. So now no roof is run on
into the ground (`v7-close-shape` v11): it stops 0.3 m above the floor, on a line of the plan. The walls are back with
either change alone: 1,940 m2 before v15, 120 m2 with it, 1,889 m2 with this change, 1,930 m2 with both. A unit test covers it.

The line is needed: without it, the cells that lie partly under the ground still lower the floor, by 0.9 m here.
On nine sets of synthetic houses and the contest buildings scores stay the same, except one house scanned from one
side (clutter-random-61-01, 2.8 lower on roofs), where a false roof from a tree gets 4 m2 larger.

## Tried

- Rejecting these planes like vegetation: the same false roofs go, but two houses lose 27 and 40 on walls. The points
  on a car were then taken for points on the wall.
- Leaving the points of rejected planes out of the search for walls: still up to 34 lost, the sides of the car
  remain.
- Asking for something higher nearby without looking at the plane itself: every steep roof has its own points higher up.

## Still open

- Trees and steep planes through ledge and wall points still make a false roof now and then.
- Contest buildings keep small roofs that fit their points badly (71 of the 210 have fewer than 60 % of their points
  on them, 96 of 234 before).
