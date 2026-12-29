---
id: "2026-12-29-harder-synthetic-houses"
date: 2026-12-29
title: "Harder synthetic houses — the standard set had become too easy"
tags: [synthetic, scoring, tower, hip, v7]
category: benchmark
status: concluded
refs: ["2026-12-29-walls-squeezed-into-a-line", "2026-12-29-straight-roof-edges"]
pipeline: v7
---

# Harder synthetic houses

The 27 standard houses score 99.7 for roofs and 98.9 for walls, so they no longer tell a good
change from a bad one. The first random houses with wings and towers scored far lower.

## What was added

- `farmhouse`, `hip-wings`, `round-tower` and `manor` in the standard set.
- `bench.py --random N --wings`: a gable or hip house with two to four flat, shed, gable or
  hip wings, or a round tower (12 sides), each at its own height.
- `jags` no longer stops with an error on a model without any short side.

## Scores today

| Houses | Roofs | Walls | Jags |
|---|---|---|---|
| farmhouse | 100.0 | 99.9 | 6 |
| hip-wings | 98.3 | 81.9 | 8 |
| round-tower | 91.0 | 78.1 | 19 |
| manor | 97.6 | 95.4 | 30 |
| all 31 | 99.4 | 97.6 | 82 |
| 20 random with wings, seed 107 | 96.3 | 90.4 | 169 |

All are closed. Two things go wrong, and the pictures show them clearly:

- **Round towers**: a cone has no flat side. Some of its narrow sides are missing, which
  leaves notches in the cone and in its walls.
- **Corners of small hip wings** are cut off, so a wall is missing at the corner and a slanted
  one is added.
