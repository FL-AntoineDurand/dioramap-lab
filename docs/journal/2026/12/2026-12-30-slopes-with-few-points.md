---
id: "2026-12-30-slopes-with-few-points"
date: 2026-12-30
title: "A roof counts when its points show its slope, not when it is large"
tags: [planes, bare-places, wings, synthetic, v7]
category: development
status: concluded
refs: ["2026-12-29-roof-sides-without-a-plane", "2026-12-30-roofs-over-bare-places"]
pipeline: v7
---

# Small slopes that get no plane at all

On 96 houses with bare places (seeds 31, 47 and 61) 43 of 469 roofs had no plane. The slope next to such a
roof then runs over its place, too high.

## Why

- 21 of the 43 have fewer than 10 laser points.
- 22 have 11 to 61. Most of these points belong to nobody, and they are flat to about 2 cm.

`v7-grow-refit-merge` already looks for flat patches among the points nobody owns. But a patch had to have
1.5 m2 and to be 0.8 m wide. These sizes stood in for two other questions: do the points show a plane well enough,
and is it a roof at all?

## What changed

`v7-grow-refit-merge` v15 asks the two questions themselves.

- **Do the points show the slope?** The error of a fitted slope is the noise of the points, divided by their
  spread across the narrow side and by the square root of their number. It must be 2 degrees at most. So a narrow
  strip with many points counts, and a wide one with few points too. At least 12 points, 2 cm of noise at least.
- **Is it a roof?** A roof is opaque: the laser sees nothing under it. A patch with more than 20 % of its own
  number of points right under it (0.25 to 1.5 m) is the top of a hedge or a tree.

They replace the two fixed sizes.

## Results

Roofs / walls, 32 houses with bare places or 40 others per seed.

| Check | Before | After |
|---|---|---|
| Houses with bare places, seeds 91, 93, 97, 101, 103, 107 (only looked at afterwards) | 96.93 / 93.94 | 97.05 / 94.18 |
| The same, scanned from one side, seeds 89, 99, 109, 113 | 95.81 / 86.99 | 95.93 / 87.17 |
| Houses with bare places that served to choose, seeds 31, 47, 61 | 96.82 / 93.11 | 97.12 / 93.78 |
| Other houses, seeds 397, 401 | 99.64 / 98.33 | 99.67 / 98.33 |
| Standard houses | 99.71 / 97.50 | 99.71 / 97.50 |
| 49 houses in rows | 99.6 / 99.8 | 99.6 / 99.8 |
| 68 contest buildings, points on a roof | 92.2 % | 92.3 % |
| The same, number of roofs | 921 | 928 |
| Real building, faces / short sides | 100 / 22 | 85 / 17 |

The gain is small on average, because few houses have such a slope: most stay the same, some gain up to 10 points on
walls, and one lost 10 (bare-wings-104-06). Roofs without a plane go from 43 to 36 of 469. The real
building loses a small false roof that stood beside it.

A very large building (Node_183724) takes as long as before in this step (0.6 s).

## Tried

- Only the slope question (at 3 degrees), without the one about points underneath: the real building gets 123 faces and 48 short
  sides, and the contest buildings 948 roofs.
- 3 degrees instead of 2: about the same on synthetic houses, more small roofs on the real building (102 faces).
- 5 % of points underneath instead of 20 %: real roofs near trees and walls are lost (seed 31 walls 97.6 to 96.2).
- Asking the slope question of the planes of the first pass too, and giving the points of those that fail back:
  a little better on seed 61, no steady gain on new seeds (seed 99: 96.7 / 86.8 to 96.3 / 85.9).
- A minimum width of 0.4 m on top: changes nothing, so there is none.

## Still open

- Roofs with fewer than 12 points get no plane.
- 15 of the 22 roofs with 11 to 61 points still have no plane. A neighbour owns part of their points, not looked at further.

Seeds 81, 83, 87, 383 and 389 are used up as well.
