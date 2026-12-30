---
id: "2026-12-30-roofs-over-bare-places"
date: 2026-12-30
title: "A roof ends where the laser saw something else, not where its points stop"
tags: [outlines, bare-places, shadows, wings, synthetic, v7]
category: development
status: concluded
refs: ["2026-12-30-bare-ridges", "2026-12-30-whole-sides"]
pipeline: v7
---

# Small wings that lost most of their points

A small wing that lost most of its points (wet slates, glass, a tree) kept a strip of roof, or none.

## Why

The entry of this morning on bare ridges says that the planes of such roofs are not found at all. That was
mostly wrong. On 64 houses with bare places (seeds 31 and 61) 687 m2 of roof were missing, and only 154 of them
belonged to roofs without a plane. The others had a plane, but their outline stopped where the points stop.

`v7-roof-outlines` already counted in a bare place between points of the same roof. A bare place beside
the roof was treated as its end. But the laser sees something everywhere: the roof, or what is next to it.
A roof ends where something else was seen.

## What changed

`v7-roof-outlines` v2 draws a roof as before. If it touches a bare place between the roofs of its building,
it is drawn a second time with that place, up to 4 m from the roof. It does not cross a side that is known:

- a side with something seen beyond it, over 1 m or more;
- a side where the points stop in a straight line, 2 m or more, along or across the slope. Beside a wall the
  ground lies in the shadow and is bare too, but there the roof ends in a straight line.

Two outlines may now cover the same bare place. `v7-close-shape` ends each of them at the ridge, as before.

## Results

Roofs / walls, 32 houses with bare places or 40 others per seed.

| Check | Before | After |
|---|---|---|
| Houses with bare places, seeds 67, 71, 73 (only looked at afterwards) | 94.7 / 83.8 | 96.5 / 92.0 |
| The same, scanned from one side, seed 79 | 94.6 / 80.0 | 95.9 / 84.7 |
| Other houses, seeds 359, 367 | 99.59 / 98.88 | 99.54 / 98.82 |
| Other houses scanned from one side, seeds 373, 379 | 97.2 / 85.9 | 97.3 / 86.6 |
| Standard houses | 99.70 / 97.49 | 99.71 / 97.50 |
| 49 houses in rows | 99.6 / 99.8 | 99.6 / 99.8 |
| 68 contest buildings, points on a roof | 92.2 % | 92.2 % |

New: `bench.py --one-side` scans from one side only, so that walls cast shadows. The standard scan has
strips from both sides and nearly no shadows, and would have hidden the fault of the first version (below).
A very large building (Node_183724) takes 32.6 s instead of 31.3 s in all.

Seeds 31, 47, 61 and 317 served to choose the rules.

## Tried

- Letting `v7-close-shape` fill more gaps as "a roof nobody saw", also those open on one or two sides: no gain
  (seed 31: 95.3 / 88.0 to 95.2 / 88.1). It has no edge to end at there.
- Taking in the bare place without stopping at known sides: main roofs ran on under their wings
  (seed 31: roofs down to 94.2 to 94.8).
- Stopping only at sides with something seen beyond them: best on the normal scan (seed 47: 97.1 / 94.8), but
  roofs ran into the shadows of walls. Scanned from one side, seed 317 fell from 97.0 / 84.7 to 96.1 / 80.1.
- Stopping at every straight edge, whatever its direction: shadows are fine, but walls lose 5 points
  on seed 47. Edges of bare places are sometimes straight, but hardly ever along the slope.

## Still open

- Where one slope of a wing has no plane at all, the other one now goes on over its place and is too high
  there. The area more than 25 cm too high goes from 50 to 162 m2 on seeds 67, 71 and 73.
- One bent roof with bare patches loses 5 points (`patchy-359-03`).
- Telling a shadow from the direction of the laser beam would be closer to the cause than the straight edge.
