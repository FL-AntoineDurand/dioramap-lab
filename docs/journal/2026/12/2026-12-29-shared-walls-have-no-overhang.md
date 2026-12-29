---
id: "2026-12-29-shared-walls-have-no-overhang"
date: 2026-12-29
title: "Houses in a row — the wall they share has no overhang"
tags: [walls, overhang, footprint, terraced-houses, v7]
category: bugfix
status: concluded
refs: ["2026-12-29-each-point-to-its-nearest-building"]
pipeline: v7
---

# The wall between two houses

In a row of gabled houses, the shared walls stood about half a metre too far in, which left a gap
between the houses.

## Cause

No laser point hits a shared wall. `v7-wall-detect` gives an unseen wall the overhang of the walls it
does see, and those are under the eaves.

## The change

Where the footprints of two buildings run along each other (within 0.3 m), the wall between them gets
no overhang, unless laser points show where it stands.

| Check | Before | After |
|---|---|---|
| 51 new houses in rows (seed 199), roofs / walls | 97.1 / 88.8 | 97.2 / 94.5 |
| `gable-row`, walls of the four houses | 53, 65, 64, 84 | 100, 100, 100, 84 |
| Standard houses that stand alone | | the same |
| Berlin (52.44886, 13.44903, 40 m) | | plan areas the same: its flat roofs have no overhang |

## Still open

- A narrow strip of points at the shared wall can still pull a roof piece several metres out over the
  next house (one of the 51).
- Where the footprints are 0.4 m off, the shared wall is too, and its score drops.
