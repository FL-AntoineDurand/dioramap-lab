---
id: "2026-12-29-roof-gaps-nobody-saw"
date: 2026-12-29
title: "Roof gaps nobody saw — an empty spot without ground points is not open air"
tags: [close-shape, votes, valley, sparse-points, dormer, synthetic, v7]
category: bugfix
status: concluded
refs: ["2026-12-28-missing-roof-sides", "2026-12-28-closed-building-shape"]
pipeline: v7
---

# Roof gaps nobody saw

After the missing roof sides were fixed, the real case of `v7.json` showed a jagged notch next
to its front gable. The roof side there has few laser points, in patches, and a dormer cuts
through its eave.

## Finding the trigger

Tried on synthetic houses, one ingredient at a time: a row of wings bent by 45° (roofs 100,
walls 99), with a dormer through the inner eave (100 / 99), then with most points of the inner
roof sides removed in 0.7 m patches (99 / 90). Only the missing points matter, and the version
before the missing roof sides fix had the same weakness (99 / 89).

Two outlines that meet in a valley both stop where their points stop. The wedge between them
got the vote "nothing", so `v7-close-shape` built walls down to the ground on both sides.

## The change (`v7-close-shape` v2)

The step now reads the laser points. A spot is an *unseen gap* when a roof is found at both ends
in at least 3 of 8 directions, at most 4 m apart, and no point within about 0.4 m lies more than
1 m below those roofs. There the vote for "nothing" counts for a tenth. Connected cells of
such a gap are filled as a whole with the roofs around it, if that costs less than the walls
the gap needs. One by one they would never be filled, because each step adds walls.

A real gap shows ground points and stays open.

## Results

| Houses | Before | After |
|---|---|---|
| 12 patchy bent rows, seed 61 (never tuned on) | 99.1 / 91.3 | 99.5 / 96.4 |
| 16 random houses, seed 59 | 100 / 97.2 | the same |
| the 24 earlier houses of the check | 99.7 / 99.1 | the same |

None of the 12 lost points. `bent-row` and `patchy-roof` are new in the check, which now has 26
houses, and `bench.py --random N --patchy` makes more of them.

## Not solved

- An outer corner of a gable end without points stays cut off: a roof is on one side only, so
  nothing says how far it goes. That is most of what is still missing (`patchy-roof` walls 94).
- On the real case the strip next to the front gable is back, and a small notch is left.
