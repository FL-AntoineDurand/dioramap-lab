---
id: "2026-12-29-berlin-buildings-marked-as-trees"
date: 2026-12-29
title: "Berlin buildings had no roof — the survey marks them as trees"
tags: [providers, berlin, classification, cache, v7]
category: bugfix
status: concluded
refs: ["2026-12-29-roof-sides-without-a-plane"]
pipeline: v7-from-address
---

# Berlin buildings had no roof

At 52.44886, 13.44903 (radius 40 m) the run succeeded, but none of its 10 buildings had a roof.

## Cause

The Berlin survey gives class 5 (high vegetation) to everything above the ground, buildings
included. `v7-boundary-topology` rejects a plane when more than half of its points are ground,
vegetation or water, so every roof plane was found and then thrown away.

## The change

The `de-be` descriptor maps class 5 to 1 (unclassified). The filter stays as it is: it is right
where a survey really knows its trees, as in France.

Raising the revision of the provider did not bring new results at first. The revision travels in
the output of `canonicalize-location`, and that output is cached under the version of the step. So
a new revision needs a new version of that step too (now 4).

## Result

8 of the 10 buildings now have a roof. One of the other two has nearly no points above the ground.
Other countries keep their class maps.

## Still open

The last one is a middle house of a terraced row, with 2835 points on one flat roof that runs on
into its neighbours. `v7-boundary-polygons-2` joins known corners, and finds only three here, all on
one side: a sliver of 3 m² that `v7-boundary-regularize` then removes. The outline of the points
themselves (the contour) is complete, so it could supply the missing corners.
