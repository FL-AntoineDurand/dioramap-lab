---
id: "2026-12-29-roof-sides-without-a-plane"
date: 2026-12-29
title: "Roof sides without a plane of their own — a larger roof ran across them"
tags: [grow-refit-merge, planes, corners, synthetic, v7]
category: bugfix
status: concluded
refs: ["2026-12-29-harder-synthetic-houses", "2026-12-29-laser-points-choose-the-roof"]
pipeline: v7
---

# Roof sides without a plane of their own

Small hipped wings came out with cut corners and slanted walls. It looked like a fault of the
last step, `v7-close-shape`, but it starts much earlier.

## Cause

One side of the wing of `hip-wings` (8 m², 42°) never gets a plane. The main roof (31°) crosses
it, takes a band of its points, and the other half of the points belongs to nobody. From there
every outline around that side is wrong. In 319 roof sides of the standard houses and of seed 107,
without the round towers, only 2 were like this, but each cost its house a lot of wall.

## The change (`v7-grow-refit-merge` v12 to v14)

- After the usual pass, flat patches are searched among the points nobody owns: 1.5 m² or more,
  0.8 m wide or more, within 5 cm (rms) of a plane, not a wall. Each one becomes a seed, and the
  pass runs again with all seeds. Without such a patch nothing changes.
- A merge must now also fit the points that each of the two planes owned, and not only the average
  over both. Otherwise the new plane goes straight back into the main roof: 7.9° apart, and 100
  points hardly show in the average of 1400.
- Ground points never start a patch. Without this, patches of rough ground got planes too, and
  one building of the contest sample lost its roof.

## Result

Roofs / walls:

| | Before | Now |
|---|---|---|
| 33 standard houses | 99.57 / 98.03 | 99.61 / 98.25 |
| 40 random houses, seed 107 | 98.62 / 95.34 | 98.83 / 96.08 |
| 80 new random houses, seeds 137 and 139 | 98.37 / 93.83 | 98.87 / 94.75 |

All closed. The jagged sides go up a little (68 to 71, and 447 to 463 on the 80 new houses).
On 68 contest buildings the model explains 84.9% of the roof points instead of 82.7%, and the
planes 93.0% instead of 89.1%. The rooftop objects check stays the same within one chimney
(154 of 159, 4 false boxes). The step takes under a second on the largest of these buildings.

Still wrong: round towers, and corners where a wing meets the main roof. The south wing of
`hip-wings` is now pinched there, although the house as a whole gains 7.5 points of walls.

## Tried first and rejected

- **Lines where the points of a roof end**, along and across its slope, as extra places for an
  edge in `v7-close-shape` (three widths, 0.25 to 0.6 m). No better scores, and many more jagged
  sides: 68 became 104 to 132 on the standard houses.
- **Putting cut corners back**: replace a short slanted edge by the point where its neighbours
  meet, when the points there belong to that roof. It repairs little (walls 95.34 to 95.41 on
  seed 107), because the corner is mostly lost before there is an edge to repair.
