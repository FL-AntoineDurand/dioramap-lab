---
id: "2026-12-29-round-towers-and-domes"
date: 2026-12-29
title: "Round towers and domes — found first, put back last"
tags: [round-parts, tower, dome, close-shape, synthetic, v7]
category: development
status: concluded
refs: ["2026-12-28-closed-building-shape", "2026-12-29-harder-synthetic-houses", "2026-12-29-lod2-benchmark-files"]
pipeline: v7
---

# Round towers and domes

The v7 steps look for flat roofs. A cone or dome became a few large facets, or vanished into
the roof beside it. Barrel roofs and curved rows were already fine as flat strips.

![Before and after](../../../assets/round-parts.png)

## What was there

Ten detectors for curved shapes were tried in the JavaScript prototype in March 2026 and then
parked. Retried on synthetic buildings, most call flat roofs curved. One idea holds: on a cone
or dome every slope points away from one vertical axis.

## The change

- `v7-round-parts`, right after `extract-buildings`: the slopes vote for an axis, the height by
  distance to the axis gives a profile, and the points of the part leave the building's record.
  All other steps then work on the rest. The limits are in its doc.json.
- `v7-close-shape` v7 cuts the outline, the flat sides (12, 16 or 24) and the profile of each part
  into its cells, and keeps the higher of round and flat roof. So the shape stays closed.
- `extract-buildings` writes `extracted-buildings`, because two steps may not write one artifact.

## Result

8 new buildings with a cone or dome (seed 271, not used for tuning):

| | Roofs | Walls |
|---|---|---|
| Before | 91.8 | 76.5 |
| Now | 99.5 | 98.6 |

`v7-grow-refit-merge` v14 was merged just after this. With it the first line is 92.9 and 76.6, the second the same.

- The 33 standard houses: `round-tower` and `manor` get better (walls 84 to 99.5, 98 to 100), the
  other 31 are the same to the byte. 4 houses are new: `silo`, `cone-turret`, `dome-on-hall`, `church-apse`.
- False alarms: none on 105 random houses, all 25 round towers among them found.
- 251 real buildings of the contest area: one part found, a real cone. In an export of 24 of them only that
  building changes, and the file passes `check.py`. Real buildings are only looked at, not scored.

## Rejected or left out

- **Half-round ends (apses).** With a limit of 7 of 24 directions one of them lost 8 points on walls.
  The limit is 18, which leaves them to the flat roofs. Real towers have 17 to 24 directions, so a tower
  mostly inside a house can be missed.
- **Flat round roofs.** They look too much like other flat roofs: false alarms on real buildings.
- **Ending the part at the first gap only.** One dome took in points of the gable beside it and came out with a
  radius of 4.2 m instead of 2.5 m. The last ring must now be mostly filled.
- **Keeping all walls of `v7-wall-detect`.** It takes the edge where a roof stops at the removed part for an
  eave, and one house lost a corner. Those walls are left out.

Seeds 211, 223, 227, 229, 233, 239, 241, 251, 257, 263, 269 and 271 are used up.
