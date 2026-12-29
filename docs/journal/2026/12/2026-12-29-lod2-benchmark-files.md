---
id: "2026-12-29-lod2-benchmark-files"
date: 2026-12-29
title: "LoD2 benchmark files — the pipeline on 316 real footprints"
tags: [lod2, cityjson, benchmark, footprint, export, real-data, v7]
category: benchmark
status: concluded
refs: ["2026-12-28-closed-building-shape", "2026-12-28-roof-truth-synthetic-shape-check"]
pipeline: v7
---

# LoD2 benchmark files

`tools/lod2-benchmark` writes what the IGN/EuroSDR LoD2 benchmark asks for: one CityJSON file
per area. Only `periurban1` has been run in full. The other three wait for the pipeline to
settle, since each change to it means running them again. Nothing has been sent to IGN.

## The closed shape is not enough by itself

The benchmark gives the exact outline of each building, taken from its hidden answer. The
closed shape has its own outline and leaves out roofs it is unsure of. So the tool cuts the
footprint along the roof outlines and gives each piece the roof plane that fits its LiDAR,
including planes the pipeline found but gave no outline.

Two traps on the way:

- Two outlines of one edge a few centimetres apart leave a sliver. A steep roof carried along
  that sliver was more than 10 m too high. Lines closer than 0.1 m are now one line.
- PyScoring takes the plane of a roof from its first three corners and stops when they are in
  line. Outlines now start at a corner where that works.

## Results

Synthetic houses, scored with PyScoring against the exact answer (24 random houses, seed 59):
60 of 60 roofs matched, over- and under-segmentation 1.0, height RMSE 0.05 m. Seeds 53 and 59
are used up. These houses are much simpler than real ones, so this checks the export more than
the pipeline.

`periurban1`: 316 of 316 footprints, all closed, 315 valid for val3dity. 251 come from the
pipeline, 1 has a level roof only, and 64 (2 % of the area) have no building points and get a
guessed height. There is no score, because the answer is not public. Against the LiDAR itself,
the median height difference is 0.02 m and 8.5 % of the building points are more than 0.3 m from the roof
(chimneys and other small objects count too).

## What the pipeline does badly on real buildings

- **Round parts** (towers, bay ends): cut into a few arbitrary facets, or a wrong one.
  Node_3585, Node_2916, Node_3254.
- **Clear roof sides left out of the closed shape**, although the LiDAR covers them. 8 % of the
  area had no roof there; 17 buildings miss over a quarter. Node_3013, Node_3585, Node_2411.
  In a test on dense central Marseille, some buildings with one clear plane lost it altogether,
  either without an outline (v7-boundary-polygons-2) or in v7-close-shape.
- **Ragged borders where several roofs meet at different heights**. Node_3618, Node_3140.
- **Sheds IGN classes as vegetation**: no building points, so nothing is found.
- **Large halls are slow**: the 63 largest buildings tried in `periurban2` took 62 s each on
  average, and 6 passed the limit of 150 s. Most of it is v7-boundary-regularize and
  v7-boundary-signals.
