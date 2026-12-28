---
id: "2026-12-28-roof-truth-synthetic-shape-check"
date: 2026-12-28
title: "Roof shape check — synthetic houses with a known shape replace the self-referential scores"
tags: [scoring, ground-truth, synthetic, wall-detect, benchmark, v7]
category: benchmark
status: concluded
refs: ["2026-12-28-ground-out-of-roof-cleanup"]
pipeline: v7
---

# Roof shape check

## Why

`model-score` and `model-score-postwall` read the fitted planes and the points each plane
owns. They never read the outlines, which are what a viewer shows. Deleting every outline
from a model left the score at 87.5. On 23 synthetic houses the rank correlation between
that score and the true roof error was -0.02.

Real extracts cannot settle it either, because their exact shape is unknown. Only
synthetic houses count from now on.

## What

[`tests/roof-truth/`](../../../../tests/roof-truth/README.md): 24 houses with an exact
shape, a simulated airborne scan, and a score per house for roofs and for walls:
matched / (matched + missing + extra) area. A self-test applies deliberate defects to
every house and requires the score to drop.

## Engine at this date (`v7.json`, after the ground change)

| House | Roof | Walls |
|---|---:|---:|
| flat | 100.0 | 97.6 |
| flat-steps | 99.3 | 47.0 |
| shed | 100.0 | 37.8 |
| gable | 100.0 | 0.0 |
| gable-no-overhang | 99.5 | 98.2 |
| gable-wide-eaves | 100.0 | 0.0 |
| gable-on-slope | 100.0 | 30.4 |
| saltbox | 100.0 | 0.0 |
| hip | 99.9 | 0.0 |
| pyramid | 99.9 | 0.0 |
| gambrel | 100.0 | 11.4 |
| mansard | 82.4 | 25.8 |
| butterfly | 100.0 | 42.1 |
| l-shape | 92.3 | 24.7 |
| t-shape-hip | 100.0 | 12.9 |
| cross | 87.2 | 23.5 |
| split-level | 99.8 | 41.2 |
| row-houses | 98.6 | 44.1 |
| dormers | 87.2 | 27.6 |
| church | 99.6 | 44.3 |
| hexagonal-tower | 98.1 | 31.3 |
| courtyard | 99.9 | 22.1 |
| lean-to | 100.0 | 17.1 |
| garage | 99.3 | 21.1 |
| **mean** | **97.6** | **29.2** |

- Roofs are good. The weak ones are mansard, cross, dormers and l-shape.
- Walls are the main defect. Without an overhang they are right (gable-no-overhang: 98).
  With one, `v7-wall-detect` puts new walls at its 1.5 m overhang cap instead of at the
  real wall, 0.2 to 0.9 m behind the eave, and leaves raw detected walls in the model.
