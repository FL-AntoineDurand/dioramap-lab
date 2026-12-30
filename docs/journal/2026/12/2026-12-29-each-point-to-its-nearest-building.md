---
id: "2026-12-29-each-point-to-its-nearest-building"
date: 2026-12-29
title: "Houses in a row — each laser point goes to its nearest building"
tags: [roof, footprint, terraced-houses, synthetic, v7]
category: bugfix
status: concluded
refs: ["2026-12-29-outline-from-the-contour", "2026-02-26-row-houses-v6-breakthrough"]
pipeline: v7
---

# Houses in a row

In a terraced row, every house was modelled a few metres too long on both sides, over the roofs next
door.

## Why nobody saw it

Every synthetic house stood alone, and the recorded test cases have one footprint each. The check now
has rows of houses: each house has its own footprint and its own model, and is scored on its own.
Before the change, 48 new ones scored 52.4 for roofs and 34.4 for walls, and a roof was twice as large
as it should be.

## Cause

`extract-buildings` gives a building all points up to 5 m around its footprint, because footprints can
be off by up to a metre. In a row, those points are the roof next door.

## The change

A point outside a footprint is left out when another footprint is nearer.

| Check | Before | After |
|---|---|---|
| 48 new houses in rows (seed 197), roofs / walls | 52.3 / 34.3 | 97.1 / 90.4 |
| Berlin (52.44886, 13.44903, 40 m), roofs that lie over each other | 542 m² | 9 m² |
| Berlin, points in the footprints that lie on a roof | | four houses 1.2 to 1.6 points lower, one 1.6 higher, two about 5 higher |
| Buildings that stand alone | | the same: they have no other footprint near them |

A Berlin building at the edge of the scene, with 23 points above the ground, had a piece of roof before and
now has none: that piece lay on the roof of the house next to it.

## Rejected

- Leaving out only the points inside another footprint: roofs 51. The street front and the ground next
  door stay, and the façade carries the outline along with it.
- Letting a house keep points up to 0.5 m or 1 m into the next one, for footprints that are off: roofs
  91 and walls 71 at 0.5 m, worse at 1 m. The synthetic footprints are off by up to 0.4 m already.

## Still open

- A shared wall ends up about half a metre inside: no laser point hits it, so it takes the overhang
  of the other walls. This is why gabled houses in a row have walls between 50 and 80. The wall
  between two houses has no overhang, and the footprints say where it is.
- Footprints that are off by more than 0.4 m have not been tried.
