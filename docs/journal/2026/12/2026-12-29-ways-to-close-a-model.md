---
id: "2026-12-29-ways-to-close-a-model"
date: 2026-12-29
title: "Five ways to close a roof model — compared before going on with one"
tags: [close-shape, watertight, outlines, synthetic, v7]
category: experiment
status: concluded
refs: ["2026-12-28-closed-building-shape", "2026-12-29-straight-roof-edges"]
pipeline: v7
---

# Five ways to close a roof model

`v7-close-shape` cuts the plan into cells and builds the model again from them. That had
brought zigzag edges back, so the question was whether this is the right way at all, or
whether closing should come before the clean-up, or keep the cleaned outlines whole.

| Way | Roofs | Walls | Jags |
|---|---|---|---|
| A. cells, then straighten (`v7-close-shape` v3) | 99.7 | 98.9 | 19 |
| B. close the cleaned outlines as they are | 99.1 | 97.4 | 131 |
| C. close the raw outlines first, then clean while keeping it closed | 98.5 | 95.9 | 76 |
| D. a mix of B and C | 98.9 | 95.7 | 68 |
| E. A, then clean the shared edges together | 99.7 | 97.6 | 50 |

27 standard houses, all closed in every way. B to E were Python prototypes.

## Decision: keep A

- B keeps every small disagreement between two outlines as a step.
- C and E lose large roofs on the real building of `v7.json`: its 209 m² become 39 and 83,
  because they redraw all edges at once.
- E repairs some cut gable corners (one house: walls 91.0 to 99.6). The idea worth keeping is
  one straight line per whole wall, as small moves on the closed model that cannot open it.
