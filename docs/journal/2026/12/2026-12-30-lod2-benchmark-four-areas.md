---
id: "2026-12-30-lod2-benchmark-four-areas"
date: 2026-12-30
title: "LoD2 benchmark — all four areas, and what 4,055 real buildings broke"
tags: [lod2, cityjson, benchmark, export, real-data, large-buildings, v7]
category: benchmark
status: concluded
refs: ["2026-12-29-lod2-benchmark-files"]
pipeline: v7
---

# LoD2 benchmark: all four areas

All four areas of the IGN/EuroSDR benchmark are done with one version: the engine at 38bde62,
plus two speed patches for v7-boundary-regularize and v7-close-shape that gave the same bytes on
every building compared (7 and 5 of them). There is no score, because the answer is not public.

| Area | Buildings | From the pipeline | Area without a pipeline roof | Points over 0.3 m off | Valid in val3dity |
|---|---|---|---|---|---|
| periurban1 | 316 | 252 | 8.0 % | 7.7 % | 316 |
| periurban2 | 546 | 415 | 6.9 % | 4.3 % | 542 |
| urban1 | 1,735 | 1,705 | 12.5 % | 23.9 % | 1,727 |
| urban2 | 1,458 | 1,415 | 14.9 % | 24.6 % | 1,452 |

In the two city areas half or more of the points that are off lie within 0.7 m of the outline, mostly
below the roof: the LiDAR hits the facade. Further inside, 11 % (urban1) and 17 % (urban2) are off,
on every second and every sixth building.

## What broke on the way

- **Halls over 10,000 m²**: thinned to 50,000 points they have about one per m², and the outlines
  are lost. In periurban2 the four above 300,000 points had 28, 9, 32 and 5 % of the points off. Run in
  tiles of about 100,000 points, with the parts of a roof put back on one plane: 2 to 3 %.
- **An invalid outline made the union fail**, and the building silently fell back to a level roof.
  Three halls of periurban2 with a perfect pipeline result were lost that way.
- **Clear slopes for which the pipeline found no plane** got a level roof. They now get the slope
  most of their points lie on. In urban1 87 buildings improve by over 2 points, 2 get worse.
- **The export itself took hours on dense blocks**: up to 15,000 candidate lines through one
  building. The 400 with the most points are kept, and only lines close by are compared.
- **Disk**: the roof graph of a large hall is over 600 MB, nearly all of it per-point data. Only
  the planes and outlines are kept.

## Chimneys and dormers

The benchmark's paper defines LoD2 as the main roof slopes "but not superstructures as dormers and
chimneys". PyScoring matches a small roof to the large one under it, so each one counts as
over-segmentation. Raised parts up to 10 m² inside one roof are now left out (`--details` keeps
them). In periurban1 that is about 9 roofs of 1,164: most chimneys never became a roof.

## Still wrong

- Old blocks with inner courtyards and many small roofs: Node_152161 has no pipeline roof on 56 %
  of its area, and 41 % of its points are off.
- Long wavy borders between two nearly level roof sides on large halls.
- 247 footprints without building points get a guessed height (nearly all sheds).
- Touching buildings do as well as free-standing ones: each is run alone, with the points inside its
  own outline.
