---
id: "2026-12-30-bare-ridges"
date: 2026-12-30
title: "Roofs end at the ridge, also where the laser saw nothing"
tags: [close-shape, ridges, walls, synthetic, v7]
category: development
status: concluded
refs: ["2026-12-30-whole-sides", "2026-12-29-laser-points-choose-the-roof"]
pipeline: v7
---

# Slopes that ran past the ridge

Where the laser saw nothing beside a ridge or hip (wet slates, glass, a tree), one slope could run on
past the ridge, over the space of the other one, and corners nearby went missing.

## Why

`v7-close-shape` gave a spot to the highest roof whose outline covers it. That is right for roofs that lie
over each other. At a ridge it is wrong: a slope carried on past the ridge is above the other one.
Outlines do run past a ridge on a bare place, because nothing there tells them to stop.
Three things came together:

1. **Which roof.** The highest one wins, whatever side of the ridge it belongs to.
2. **No line.** A ridge became a line of the plan only if both outlines come within 0.5 m of it. On a
   bare place they often do not, so there was no edge to end at.
3. **Walls that are not there.** The edge of a bare place looks like the end of a roof, so it got a wall,
   and what lies past a wall counts as overhang.

## What changed

- Where two roof planes meet and the laser points of each keep to their own side of that line (at most one
  in twenty on the other), each roof ends there. An outline that runs past it hands over to the other roof.
  It is one rule for ridges, hips and valleys. A dormer in a slope is left alone: the slope has points all around.
- One of the outlines may end up to 2 m before the line where the laser saw nothing.
- A wall is dropped when the laser saw nothing from it to the next roof (within 4 m), and that roof,
  carried back to the wall, does not lie lower. A wall is where a roof ends above something lower.

## Results

Roofs / walls. New: `bench.py --bare`, houses with bare places of 1.6 to 3.8 m along ridges, hips and
valleys, and `bare-hip` in the standard set.

| Check | Before | After |
|---|---|---|
| 308 new houses with bare places (seeds 31 to 63) | 94.0 / 81.8 | 94.8 / 85.0 |
| `bare-hip` | 87 / 68 | 99.5 / 100 |
| `patchy-roof` | 99.9 / 95.1 | 100 / 98.3 |
| 49 houses in rows | 99.6 / 99.8 | 99.6 / 99.8 |
| 120 other new houses (seeds 317, 331, 353) | 99.64 / 98.30 | 99.68 / 98.36 |
| 68 contest buildings, points on a roof | 92.3 % | 92.2 % |

On the houses with bare places, the roof area more than 25 cm too high goes from 175 to 149 m2. The area
too low goes from 186 to 212 m2, partly where there was no roof at all before.
The step takes 13 % longer on the contest buildings and 1.5 % on a very large one (Node_183724, 148 s).

Seeds 31 to 53 also served to choose the 4 m, seeds 61, 63 and 353 were only looked at afterwards.

## Tried

- Changing only the roof that wins the vote, not the ones that lose: walls at the bare place still made
  overhangs of them. The outline as a whole has to hand over.
- Letting the line of a ridge go on for as long as one roof lies on it: strips along eaves changed roof.
  Now the other roof must be within 3 m.
- One point in ten on the wrong side: three contest buildings lost up to 2 % of their points. One in
  fifty: same scores, but the front of the real building keeps three more small faces.
- Dropping walls without asking for a bare gap: a sliver appeared at an eave of the real building.
- Looking 3 m beyond a wall instead of 4: `bare-hip` lost a corner.

## Still open

- A small wing that lost most of its points still loses roofs. (Corrected later that day: most of them do have a plane, see
  `2026-12-30-roofs-over-bare-places`.)
- The real building's front is only a little cleaner. What is left there is small roofs, not a ridge.
