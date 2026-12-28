---
id: "2026-12-28-ground-out-of-roof-cleanup"
date: 2026-12-28
title: "Ground out of the roof clean-up — eaves are eaves again (type-aware plan, step 2)"
tags: [boundary-regularize, boundary-classify, wall-detect, plane-type, ground, wall, eave, v7]
category: development
status: concluded
refs: ["2026-07-03-type-aware-regularization-plan", "2026-07-02-ground-plane-classification-design"]
pipeline: v7
---

# Ground out of the roof clean-up

Resumes the [type-aware regularization plan](../07/2026-07-03-type-aware-regularization-plan.md).
Step 1 (types on the wire) and step 3 (roof/wall/ground corners stay separate) were
done. This entry covers step 2 (skip ground), and step 4 (skip walls), which is
implemented but stays off for the reason given below.

## What changed

- `v7-boundary-regularize` v20: `skipGroundPlanes` and `skipWallPlanes` hold the ring of
  those planes untouched (no moves, merges, insertions or drops). Default off.
- `v7-boundary-classify` v3: `ignoreGroundPlanes`. Ground was neither a wall nor excluded,
  so it counted as a roof lying under everything. Every eave above terrain was tagged
  `OVERHANG_TOP`, and the terrain outline was tagged `PERIMETER`. Default off.
- `v7.json` turns on `skipGroundPlanes` and `ignoreGroundPlanes`.

The two belong together. Skipping ground in regularize alone made mansard-default
slightly worse: a degenerate ground ring that regularize used to collapse survived and
polluted the edge tags.

## Results

42 of the bundled test cases (19 real IGN, 23 synthetic) ran with the old pipeline. 13 of them contain a ground plane, and those were
re-run with the new pipeline. Regularize time is wall-clock on a
shared 4-core machine, so read it as a trend.

| Building | Regularize, s | Eaves tagged overhang | Terrain outline treated as eave, m | Roof corners > 1 m from data | Worst roof corner, m | Raw walls left |
|---|---|---|---|---|---|---|
| flat-default | 61.0 → 16.6 | 4 → 0 | 163 → 0 | 0 → 0 | 0.1 → 0.1 | 2 → 2 |
| mansard-default | 73.1 → 50.5 | 0 → 0 | 0 → 0 | 0 → 0 | 0.4 → 0.4 | 0 → 0 |
| hex_tower | 50.6 → 21.1 | 17 → 0 | 73 → 0 | 0 → 0 | 0.7 → 0.8 | 3 → 3 |
| dahouet-502 | 132.7 → 47.9 | 38 → 15 | 86 → 0 | 2 → 1 | 2.8 → 1.7 | 9 → 5 |
| dahouet-502-bldgonly | 92.1 → 66.1 | 42 → 10 | 86 → 0 | 1 → 1 | 1.3 → 1.7 | 8 → 5 |
| lyon-presquile-520 | 1.1 → 0.1 | 0 → 0 | 45 → 0 | no roof plane | no roof plane | 2 → 2 |
| building-500 | 25.7 → 12.7 | 6 → 3 | 44 → 0 | 2 → 3 | 1.2 → 2.7 | 4 → 4 |
| paris-mansard-505 | 14.6 → 9.1 | 13 → 2 | 39 → 0 | 1 → 1 | 1.3 → 1.3 | 6 → 4 |
| colombes-515 | 22.9 → 23.9 | 6 → 2 | 32 → 0 | 1 → 2 | 4.3 → 5.9 | 4 → 3 |
| avignon-536 | 72.0 → 29.7 | 14 → 10 | 29 → 0 | 5 → 5 | 13.8 → 14.0 | 5 → 5 |
| amiens-537 | 214.4 → 206.8 | 16 → 0 | 78 → 0 | 3 → 2 | 2.0 → 2.1 | 42 → 41 |
| tours-533 | 125.9 → 95.2 | 53 → 13 | 93 → 0 | 7 → 7 | 24.5 → 20.0 | 11 → 7 |
| sawtooth-default | 324.9 → 240.9 | 4 → 4 | 0 → 0 | 0 → 0 | 0.3 → 0.4 | 4 → 4 |
| **All 13** | **1211 → 821** | **213 → 59** | | **22 → 22** | | **100 → 85** |

- On flat-default the old pipeline extruded five walls around the terrain and none under
  the roof. It now extrudes four walls under the four eaves.
- With the options off, output is byte-identical to the previous version on four
  buildings without ground (butterfly, gambrel, saltbox, caen-colombage-501).
- Intrinsic completeness moves by at most 0.003, except amiens-537 (0.664 → 0.675)
  and tours-533 (0.861 → 0.866), which improve.

## What it did not fix

**Roof corner drift is unchanged overall** (22 corners beyond 1 m before and after; two
buildings gained one, two lost one). The plan (§6) asked whether roof drift survives once
other plane types leave the optimization. It does, so the compactness gate stays.

On the two buildings inspected (colombes, building-500) the cause is upstream: `boundary-polygons-2` hands over a collapsed
ring and regularize inflates it. On colombes, plane 10 owns 190 points but arrives with a
0.9 m² ring, which grows to 32 m² (48 m² now). On building-500, plane 4 owns 294 points
and arrives with a zero-area ring. The fix belongs in the initial polygon, not in another
cost term.

## Why walls still go through regularize

The plan assumed `v7-wall-detect` cleans wall shapes. It only does so for a detected wall
that it merges with an eave. The others keep the ring they came in with ("raw walls
left" above), so skipping them in regularize would ship the raw polygon: on flat-default
428 of the 460 wall points fall outside it. Regularized rings are not good either (up to
14 m beyond the data), but they cover the wall.

Both walls of flat-default fail to merge because they stand 0.3 m *outside* the eave and
the outward search tolerance is 0.10 m. A second, invented wall is then placed 1.5 m
inside. Fixing that match, and shaping unmatched walls in wall-detect, is what unlocks
`skipWallPlanes`.

## Next

1. `boundary-polygons-2`: no collapsed rings for planes that own enough points.
2. `v7-wall-detect`: match walls slightly outside the eave, reshape unmatched ones, then
   enable `skipWallPlanes`.

Aside: 42 of the 44 bundled `.bin` test cases are in the old TCBD v1 format, which
`v7-load-real-test-case` rejects. They were converted to v2 for this comparison; the
files in the repository are unchanged. `BR_CHECK` reports two corner/plane
membership mismatches on tours-533, before and after this change.
