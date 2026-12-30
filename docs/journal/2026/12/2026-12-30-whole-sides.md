---
id: "2026-12-30-whole-sides"
date: 2026-12-30
title: "Roof outlines as whole sides — one step in place of five"
tags: [outlines, corners, walls, rows, speed, v7]
category: development
status: concluded
refs: ["2026-12-30-walls-that-cut-corners", "2026-12-29-roof-sides-without-a-plane", "2026-12-29-old-dense-blocks-finish"]
pipeline: v7
---

# Roof outlines as whole sides

Outer corners of gables and hipped wings were cut off. The change of this morning (walls that cut
corners) corrected one effect of that afterwards. This one looks for the cause.

## Cause

The outline was made from corners, and corners were searched for one by one: places near the edge with
much open space around them (`v7-boundary-signals`, `-corners`), then the best order of them
(`-polygons-2`), then hundreds of small moves (`-regularize`). A corner is the worst place to look: few
laser points are near it, and a missing or stray one moves it. Tiny changes of the input made single
houses swing by 10 points.

A side is the opposite: dozens of points show where it runs. So `v7-roof-outlines` looks for whole
sides, and a corner is only where two of them meet.

## The step

1. A wheel of 0.75 m radius rolls around the points of the roof. That is the contour.
2. An edge is evidence only where the laser saw something else just beyond it. It counts less the
   further away that is. Beside a bare place or a round tower the roof may go on, so nothing is
   concluded there. The same holds inside a roof: two groups of its points with nothing at all seen
   between them are one roof.
3. Of all ways to divide the contour into straight sides, the cheapest one (dynamic programming). Sides
   along or across the slope cost less than others.
4. Neighbouring sides are extended until they meet.

It takes the place of `v7-boundary-signals`, `-corners`, `-polygons-2`, `-regularize` and `-classify` in
all three pipelines. Their code is still in the repository, unused by these pipelines.

`v7-close-shape` v9 drops the check for walls that cut corners (v8): with the new outlines it changes no
synthetic house.

## Results

Roofs / walls, today's main and this change:

| Check | Before | After |
|---|---|---|
| Standard houses (39) | 99.5 / 98.6, 42 jags | 99.7 / 99.4, 37 jags |
| 160 new houses (seeds 271, 277, 281, 283; two of 281 showed the tower fault below) | 99.68 / 97.49 | 99.77 / 98.65 |
| 80 more after the last changes (293, 307) | 99.60 / 97.81 | 99.69 / 98.60 |
| 49 houses in rows (seed 211) | 96.7 / 95.4 | 99.6 / 99.8 |
| The same, each computed by itself as the viewer does | 98.1 / 95.0 | 99.6 / 99.8 |
| 40 houses, 7.5 points per m2 instead of 21 (seed 107) | 93.1 / 80.2 | 96.7 / 90.2 |
| 40 houses, 3 points per m2 | 72.9 / 48.4 | 78.9 / 52.2 |
| 68 contest buildings, laser points on a roof | 86.0 % | 92.3 % |
| Roofs of `viewer-buildings` in Delft (52.0116, 4.3571, 60 m), building points that a model stands for | 78.4 % | 87.7 % |
| Dense old block in Roeselare, these steps | 18.5 s | 0.3 s |

The contest buildings are only used to see where things go wrong. Their numbers in earlier entries (85.2,
85.3 %) are a little too low: the script rounded coordinates to half a metre.

"Before" is main at `v7-boundary-regularize` v20, for Delft at v21 (random moves no longer depend on what
ran before; a few houses in rows move by some points, up or down).

## Tried and rejected

- Points of a tower added to every roof near it: the contour ran around the tower and into the next roof
  (`wings-281-05` lost 5 points). A tower is now a bare place like any other, with less code.
- A yes or no for "something seen beyond": patches bite into an edge a little at a time. A weight that
  falls with the distance brought patchy roofs from 94 to 97.
- Checking the way to a hidden corner for other points, and ignoring short hidden pieces: no gain.
- Dropping every point that has three points of something else nearer than its own roof: patchy roofs lost
  up to 10 points. Now they must be all around it, and it must stand 0.5 m off.
- Letting the neighbours decide which plane a point is on (walls take a strip of roof points): no gain
  on average with the old outlines, not tried with the new ones.

## Still open

- On a bare place next to a ridge no roof has points, and `v7-close-shape` can let one run past the ridge.
  This shows on the front of the standard real building.
- More small roofs are kept (940 instead of 691 on the contest buildings). Most are real parts, some are not.
- The lengths (0.35 m, 0.75 m) are fixed. Below 5 points per m2 they should follow the point spacing.
