---
id: "2026-12-29-straight-roof-edges"
date: 2026-12-29
title: "Straight roof edges — the closed shape undid the outline clean-up"
tags: [close-shape, outlines, jags, dormer, overhang, synthetic, v7]
category: bugfix
status: concluded
refs: ["2026-12-29-roof-gaps-nobody-saw", "2026-12-28-closed-building-shape"]
pipeline: v7
---

# Straight roof edges

On the real case of `v7.json` the eaves had steps and notches that were not there before the
closed shape. `v7-boundary-regularize` was not at fault: it takes the outline sides under 1 m
from 94 to 5. `v7-close-shape` runs after it, builds the roofs again from plan cells, and
brought them back to 69. Where two clean outlines disagree by a few decimetres, each cell
went its own way, and only wall area had a cost, not corners.

No score showed it, because a small step hardly changes an area.

## Measuring it

`tests/roof-truth/straight.py` counts *jags*: outline sides under 1 m, seen from above with
the pieces of one roof plane joined, where the true house has no such side.

## The change (`v7-close-shape` v3)

After the cells have their roofs, pieces up to 4 m² cut off by one line, or by two crossing
ones, are tried on the other side. Next to votes and walls, a corner costs 0.15 m² and a metre
of outline that follows no input edge 0.2 m². The overhangs get the same treatment.

Three things were needed besides:

- A small roof has many corners for its size, so a dormer was eaten piece by piece. No roof
  may lose or gain more than a quarter of its area.
- Without the cost for following no edge, a stray line from another wing cut a corner diagonally.
- Joining corners less than 5 cm apart kept an arbitrary one, which bent a long wall by 4 cm.
  Now the one stays that turns the edges least.

## Results

| Houses | Jags before | Jags after | Roofs / walls before | after |
|---|---|---|---|---|
| the 26 earlier houses | 101 | 19 | 99.8 / 98.9 | 99.7 / 99.0 |
| 16 random houses, seed 83 (never tuned on) | 33 | 2 | 100 / 99.8 | the same |
| 10 patchy bent rows, seed 83 (never tuned on) | 44 | 14 | 99.4 / 95.6 | 99.5 / 97.4 |

The largest loss is 0.8 on the roof of `hexagonal-tower`, whose walls gain 0.9. On the real
case the count goes from 75 to 19 and the notch at the dormer is gone. That case has no
known shape, so this only says that it is simpler.

## Not solved

- The outline that reaches this step can still have a notch where a dormer cuts through an eave.
  It is repaired here, not where it starts.
- Outer gable corners without points stay cut off.
