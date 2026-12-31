---
id: "2026-12-31-two-roofs-on-one-plane"
date: 2026-12-31
title: "Two roofs on one plane, and a wheel that rolled for ever"
tags: [roofs, outlines, synthetic, v7]
category: development
status: concluded
refs: ["2026-12-30-whole-sides", "2026-12-30-roofs-over-bare-places"]
pipeline: v7
---

# Two roofs on one plane, and a wheel that rolled for ever

Houses with bare places in the scan lose most points now. In one of them (`bare-wings-494-09`, scanned from one side) a
slope of 34 m2 with 266 laser points of its own was missing. Its plane was found, its outline was not.

## The wheel

`v7-roof-outlines` finds the contour of a roof with a wheel of 0.75 m radius that rolls around its points. Between two
points exactly 1.5 m apart the wheel touches both from both sides, so the next point is always the other one. It rolled
to and fro until the limit of steps, and the roof got no outline. Laser points hardly ever lie exactly 1.5 m apart, but the
points laid on bare places do: they are 0.3 m apart.

Now the wheel slips through between points that are its own width apart. In 68 contest buildings and 4 places of the
viewer this happened once, so nothing changes there. Of 62 houses with bare places scanned from one side (seeds 417,
493, 499) 3 get better and 1 gets worse by 7 points: roofs 96.6 to 97.6, walls 91.1 to 92.6.

## Two roofs on one plane

On the way another loss showed. A plane got one outline, around its largest area. But a cross wing can cut a slope in
two, and two houses can have flat roofs at one height. The other areas were lost.

Now the points more than 0.75 m outside the outline go through the same steps again, until none are left. A further
outline counts when:

- it has at least 4 m2, and
- at least half of the points of the scan in it are its own. Otherwise something else is there.

`bench.py --cross` is new: long gables cut in two by a cross wing or a taller block.

## Results

Roofs / walls, with windows, on seeds not used before (11 and 12 for `--cross`, 507, 283, 683):

| Check | Before | After |
|---|---|---|
| 36 houses with a cross wing | 99.88 / 99.52 | 99.95 / 99.88 |
| the same, from one side | 99.30 / 97.69 | 99.74 / 99.77 |
| 186 others (plain, winged, patchy, bare, with things beside them), half from one side | | the same |
| Contest buildings, points on a roof, mean | 92.07 % | 92.13 % |
| Viewer, Delft, points explained | 85.51 % | 85.63 % |
| Viewer, Saarbruecken, points explained | 84.02 % | 84.39 % |
| Viewer, suburb and Chenonceau | | the same |

On real buildings 7 in the viewer and 3 in the contest get better, by 0.6 to 7.4 points. None gets worse by more than
0.5. Contest buildings have more sides under 1 m (510 to 561), more than half of them on one building that has more
roofs on one plane (Node_2712).

Two of the 36 houses with a cross wing lose 0.9 and 3.8 points when scanned from one side (`cross-11-00-same`,
`cross-12-00-same`). In the second, the walls at a very short wing are off. Of all 72 scans 5 get better.

## Tried and rejected

- **Every further area**: 95 more short sides on contest buildings, and 7 buildings in the viewer get worse, by up
  to 3.7 points.
- **From 2 or 4 m2, without a look at the other points**: a building in Delft (84252, 447590) gets a strip of roof
  beside the house. 20 points of its own lie there among 600 of other things.
- **From 2 m2, with that look**: about as good, but a turret at Chenonceau loses its model. 19 points of it happen to lie
  on one level.

## Still open

The parts of a plane share one slope. In `bare-wings-494-09` two slopes of 25 and 29 degrees became one plane, because
hardly any points show the place where they meet.
