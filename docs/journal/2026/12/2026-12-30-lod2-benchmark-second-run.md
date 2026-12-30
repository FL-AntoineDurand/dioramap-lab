---
id: "2026-12-30-lod2-benchmark-second-run"
date: 2026-12-30
title: "LoD2 benchmark — the four areas again, and mistakes of the export itself"
tags: [lod2, cityjson, benchmark, export, real-data, synthetic, v7]
category: benchmark
status: concluded
refs: ["2026-12-30-lod2-benchmark-four-areas"]
pipeline: v7
---

# LoD2 benchmark: second run

The four areas again, with outlines drawn as whole sides (`v7-roof-outlines` v1, engine at 76de134).
Comparing the result with exact synthetic houses showed mistakes in the export, which were also in the
first files.

## Results

"Off" is the share of LiDAR building points more than 0.3 m from the roof. The real answer is not public.

| Area | Buildings | Points off, first run | Now | Buildings over 2 points better / worse | Valid in val3dity |
|---|---|---|---|---|---|
| periurban1 | 316 | 7.7 % | 6.7 % | 24 / 0 | 316 |
| periurban2 | 546 | 4.3 % | 3.8 % | 53 / 3 | 546 |
| urban1 | 1,735 | 23.9 % | 22.6 % | 387 / 34 | 1,731 |
| urban2 | 1,458 | 24.6 % | 23.1 % | 339 / 58 | 1,451 |

In the two city areas most of what is left is LiDAR on facades, along the outline (see the first run).

On 60 synthetic houses never used before (seed 293) the mean height error goes from 2.7 to 0.35 cm. In IGN's
own scorer the spread of the height error goes from 10.4 to 1.6 cm, and all 150 roofs are matched, with no extra one.
This is the new outlines and the export together.

## Mistakes of the export

- **Planes at a wrong height.** Roof planes that got no outline are offered to every cell, but they were read in
  the frame of the building instead of the map, so none ever fitted. They are used now.
- **Two roofs in one cell.** Outlines that stop just short of each other, or of the footprint, left a passage, and
  both roofs became one cell with one plane: gables lost a side. Passages under 0.3 m are closed.
- **The strip along the eaves.** Between outline and footprint the LiDAR lies on the facade. The strip took
  whatever roof fitted that; now it follows the roof beside it.
- **Roofs nobody saw.** Steep outlines without a point on their plane are dropped (fewer than 5 points).
- **A roof at street level.** Where nearly all points lie along the edges, a plane at the foot of the facade could win. When
  the median error is over 0.3 m, one plain roof is tried, and taken if it halves that error or fits 10 % more points.
- **Fewer than one building point per m²** gives fictional outlines: one level roof instead.

## Large buildings

A domed cathedral (Node_152161, 5,330 m², 149,578 points) ran out of time as a whole. In 6 tiles it finishes, and 3 %
of its area has no pipeline roof, against 56 % in the first run. Five others of 140,000 to 180,000 points are
slightly better in tiles too, so the limit goes from 300,000 to 140,000 points. Tiles of about 25,000 points were
worse on one of six.

## Tried

- Unclassified points as roof points of sparse canopies: worse. 2 points per m² as the lower limit: worse.
- The ridge fix of `v7-close-shape` v10 on periurban1: 6.71 instead of 6.69 % off, no building changes by 2 points.
  The files were not run again for it.

## Still wrong

- Buildings with points only along the edges (glass or dark roofs) keep a guess.
- Small parapets are lost more often than before.
- 247 footprints without building points get a guessed height, as before.
- Two of six synthetic lean-to houses are 10 cm off, on every engine version tried.

Seeds 283, 293 and 307 are used up.
