---
id: "2026-12-29-outline-from-the-contour"
date: 2026-12-29
title: "A large roof with too few corners takes its outline from the points"
tags: [roof, outline, corners, terraced-houses, v7]
category: bugfix
status: concluded
refs: ["2026-12-29-berlin-buildings-marked-as-trees"]
pipeline: v7
---

# A large roof with too few corners

The middle house of a terraced row in Berlin (52.44886, 13.44903) had 2835 points on one flat roof,
and no roof in the model.

## Cause

`v7-boundary-polygons-2` joins corners that earlier steps found. This roof runs on into the houses
next to it, so it has no edge there, and no corner. Three corners were left, all on one side: a
sliver of 3 m², which `v7-boundary-regularize` removes. A plane with fewer than three corners got no
outline at all.

## The change

When the outline covers less than half of the contour of the points, the outline is taken from that
contour: simplified to 0.5 m, with known corners within 0.75 m used in place of its own. The other
corners are new, and belong to this plane only. Walls, the ground and contours under 10 m² are left
alone. So is a contour where fewer than 80% of the 1 m cells hold a point of the plane.

## Result

| Check | Before | After |
|---|---|---|
| Middle house, points inside its footprint that lie on a roof | 0% | 87% |
| Other houses of that place | | within 1.5 points, one with 23 points loses 2 of them |
| 37 standard houses, roofs / walls | 99.64 / 98.65 | the same |
| 80 new random houses (seeds 191, 193) | | 79 the same, one has roofs 0.3 and walls 0.7 lower |
| 48 new houses in rows, roofs / walls | 52.4 / 34.4 | 52.3 / 34.3 |
| 68 contest buildings, points on a roof | 84.9% | 85.2%, 6 better, 1 worse |

The houses in rows score badly for another reason: each one also takes the points of the houses next
to it. That is the next thing to fix.

## Rejected

A first version started at 4 m² and included the ground. Five of 40 new houses lost up to 11 points
on their walls: the small contours were mostly wall points on a steep plane.

A second version took any contour from 10 m² on. It passed the standard houses, 120 random ones and
the contest buildings, and failed on houses in rows whose neighbours' points had been left out:
roofs 73 instead of 98. The contour is not only made of points. `v7-boundary-signals` also fills the
empty places that a plane may run across, so it can reach metres past the roof. Hence the 80% rule.

## Still open

Houses in a row overlap. Each building takes the points up to 5 m around it, so its flat roof runs
on over the houses next door.
