---
id: "2026-12-29-rooftop-objects"
date: 2026-12-29
title: "Boxes around chimneys and other rooftop objects"
tags: [rooftop-objects, chimneys, clustering, synthetic, close-shape, v7]
category: development
status: concluded
refs: ["2026-12-28-closed-building-shape", "2026-12-29-lod2-benchmark-files"]
pipeline: v7
---

# Boxes around chimneys and other rooftop objects

The roof chain models roofs, and drops what stands on them. The new step `v7-rooftop-objects`
runs after `v7-close-shape`: it takes the laser points above the finished shape that no face
explains, groups those that are close together, and puts an upright box around each group. It
only reads the shape.

## What the leftover points are

On the 252 buildings of the `periurban1` benchmark area that get a model, most points left above
the roof are vegetation (class 5), about 38,800 of 62,700. Groups the size of a chimney are
classed as building, or as unclassified (about a quarter of their points). So vegetation is left
out by class and unclassified points are kept. The Dutch data have no vegetation class, so the
step must also tell a branch from a chimney by shape.

## Object, branch or roof

A solid thing stops the laser at its top. From that follow the tests:

- the roof below it is not hit. Half the usual number of hits or more: see-through;
- the points well inside the box lie on one surface. Mixed heights: see-through;
- most points lie within 0.3 m of the top. Points spread over the height are a wall;
- a sloping top, or points in the plane of the roof beside them, are roof that the model missed.

All boxes are written, with their kind, so that nothing is lost silently.

## Synthetic check

`tests/roof-truth/rooftop.py` puts chimneys and air conditioning units of known size on random
houses, with trees over some roofs (half of them without a vegetation class) and dormers, which
are not objects.

| Houses | Found | False boxes |
|---|---|---|
| seed 1, 24 houses, used for tuning | 70 of 71 | 1 |
| seeds 201 and 202, 48 houses, never tuned on | 154 of 159 | 2 |

With `v7-close-shape` v5, merged the same day, the last row becomes 155 of 159 with 3 false boxes.

Tops are 2 cm off (median, worst 5 cm). Boxes are about 10 cm too wide, and overlap the
true outline by 62%.

## What the real roofs corrected

The first version found 70 of 71 as well, but on real roofs it took dozens of chimneys for
branches. Their points were clear, with several roof hits inside the box. A real pulse is 20 to 50 cm
wide and flight strips do not match exactly, so roof points beside a chimney land inside it. The
synthetic scan was too exact to show it. With that blur added (`House.blur`), the same version fell to
61 of 71. The see-through test now leaves out a 30 cm border and asks for more hits, and
the score is back to 70. Real buildings were only looked at, not scored: nobody knows
what stands on them.

On those 252 buildings the step gives 367 objects, 132 pieces of roof and 90 see-through
groups.

## Left open

- Level of detail 2 has no chimneys. The boxes stay apart from the closed shape, so an LoD2 export
  leaves them out.
- The box does not say what the object is.
- Objects outside the roof outline are not looked for.
- Where the model is wrong beside a higher wall, a piece of roof can still pass for an object.
