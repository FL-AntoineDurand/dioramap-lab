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

The same place gives roofs and walls for its buildings. Nothing changes in other countries.
