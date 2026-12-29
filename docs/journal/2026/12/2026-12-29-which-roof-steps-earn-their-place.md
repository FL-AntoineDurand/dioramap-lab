---
id: "2026-12-29-which-roof-steps-earn-their-place"
date: 2026-12-29
title: "Which roof steps earn their place — switching them off one by one"
tags: [ablation, regularize, close-shape, classify, synthetic, real-data, v7]
category: experiment
status: concluded
refs: ["2026-12-29-ways-to-close-a-model", "2026-12-29-straight-roof-edges"]
pipeline: v7
---

# Which roof steps earn their place

Should there be a clean-up every few steps, and could steps be merged or moved? The options
of the steps after plane detection were switched off in turn, on 67 synthetic houses: the 27
standard ones, and random ones including 12 with wings and towers (seeds 91, 93, 97).

| What changes | Roofs | Walls | Jags |
|---|---|---|---|
| nothing | 99.3 | 97.6 | 125 |
| no `v7-boundary-regularize` | 98.2 | 89.3 | 268 |
| `v7-boundary-regularize` stops after 40 rounds | 99.3 | 97.5 | 142 |
| no repair at all in `v7-close-shape` | 99.2 | 93.9 | 606 |
| only straightening in `v7-close-shape` | 99.3 | 97.3 | 142 |

## Findings

- **More clean-ups do not help.** One before closing and one straightening after it do nearly
  everything.
- 40 rounds are nearly as good as the full run. On the real building of `v7.json` everything
  from that step on takes 6 s instead of 23 s.
- The settings of `v7-boundary-classify` change nothing in the result.
- **Roofs get lost when outlines are drawn.** On 68 real contest buildings, 89% of the building
  points belong to a detected roof plane. The raw outlines cover 74%, the cleaned ones 82%,
  the closed model 82%. Real buildings are only used to see where something is lost, not for
  scores.
- That gap looks larger than it is. Of all points, 10% are on a detected roof but not in the
  model, and 4.6% lie less than 0.3 m outside it: rough eaves drawn as a straight line. The
  other 5.5% is roof that is really lost. Planes without any outline are only 0.7%.

## Rejected

- A clean-up between every few steps, or a second full one after closing.
- Closing without `v7-boundary-regularize`.

## Next

1. `v7-close-shape` asks the laser points which roof is where
   (2026-12-29-laser-points-choose-the-roof).
2. Not done yet: 40 rounds, `v7-boundary-classify` merged into `v7-wall-detect`, and the two
   score steps out of `v7.json`.
