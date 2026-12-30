---
id: "2026-12-30-price-of-a-corner"
date: 2026-12-30
title: "Short roof sides on real buildings, and the price of a corner"
tags: [outlines, jags, closing, contest, v7]
category: experiment
status: concluded
refs: ["2026-12-29-straight-roof-edges", "2026-12-30-original-and-new-outlines", "2026-12-30-whole-sides"]
pipeline: v7
---

# Short roof sides on real buildings, and the price of a corner

Roofs of the contest buildings have more than twice as many sides under 1 m as before `v7-roof-outlines` (438 to 1045 on
38 buildings of the suburb). A part of it is that there are more roofs (593 to 884): 0.7 short sides per roof became 1.2.
Is there one fault behind it?

## Where they are

616 short sides on 68 buildings of the suburb. A third are already in the outlines. Two thirds arise in `v7-close-shape`,
where outlines disagree. Sorted by what lies on the other side (nothing, a roof at the same height, a small step, a
large step) and by shape (jog, cut corner, several in a row), no kind stands out.

## What changed

`v7-close-shape` moves a small piece of roof to its neighbour when the corners this saves outweigh the area that is
then wrong. A corner was worth 0.15 m2, and is now worth 0.22 (v12). Synthetic houses do not tell the two apart,
so the simpler model is taken.

| | 0.15 | 0.22 | 0.30 |
|---|---|---|---|
| Short sides, 68 contest buildings | 616 | 521 | 470 |
| Points on a roof there | 92.3 % | 92.2 % | 91.9 % |
| Points explained in the viewer, a suburb (48.7145, 2.2457) | 93.2 % | 93.0 % | 92.5 % |
| The same, Delft (52.0116, 4.3571) | 85.6 % | 85.5 % | 85.4 % |

Seven new sets of synthetic houses (seeds 487, 491, 499, bare 473 and 475, clutter 101 and 103; 499, 475 and 103 scanned
from one side): roofs / walls 98.86 / 95.24 before, 98.85 / 95.23 after, jags 1407 to 1361. Standard houses 99.7 / 99.5
to 99.7 / 99.6.

At 0.30 parts of real roofs start to go. Also at 0.22 one building in the viewer goes from 81 to 73 % of its points
explained: two planes 0.1 m apart describe one roof there, and the line between them moves.

This is a better balance, not the end of a fault. The short sides that are left have several causes.

## Tried

Measured before v16 of `v7-grow-refit-merge`, where the count started at 630.

- **Scan lines.** Where scan lines are 0.45 m apart and run at a small angle to an edge, the last points form steps as
  high as that, and the outline follows them (Node_2712). Each side was given a tolerance by the distance between points
  across it. The count did not go down (630 to 639), and some houses with bare patches lost up to 12 points on walls.
- **A price that follows the point density.** The contest scans are as dense as the synthetic ones, 21 points per m2, so
  it would change nothing.
- **More tolerance for all sides** (`SIGMA_M` 0.15 instead of 0.10): 630 to 553, but walls of synthetic houses get 0.4 lower.
- **Two nearly equal planes for one roof**: 111 of the 616 short sides lie where such planes touch. Not looked into further.

## Still open

- One roof described by two nearly equal planes, in `v7-grow-refit-merge`.
- Steps along scan lines.
