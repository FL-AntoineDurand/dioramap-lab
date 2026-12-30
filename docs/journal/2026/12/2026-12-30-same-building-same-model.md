---
id: "2026-12-30-same-building-same-model"
date: 2026-12-30
title: "Same building, same model — the outline clean-up shared its random numbers with the whole process"
tags: [regularize, determinism, random, cache, synthetic, v7]
category: bugfix
status: concluded
refs: ["2026-12-30-building-models-in-the-viewer"]
pipeline: v7
---

# The same building came out differently

Computing the same suburb twice gave other models: one house explained 90 % of its points the first time and
48 % the second. Nothing in the input had changed.

`v7-boundary-regularize` tries random moves of two corners. With `jointMoveSeed` 0, which every pipeline uses, it drew
from libc `rand()`. That has one state for the whole process, so a building depended on the buildings
computed before it and next to it. A batch run of one scene repeats, which hid this for months; a server does not.

## The change

Each call has its own numbers. For seed 0 they are those of a fresh `rand()` (compared over a million draws), so a
building computed alone stays the same to the byte. The step goes to v21.

Now one thread and four threads give identical models, and so do a scene computed from an empty cache and
the same scene that finds half its buildings in the cache.

## Effect on the scores

Single synthetic houses are identical. In rows, the second house and later ones get other numbers than before:

| Roof / walls | Before | After |
|---|---|---|
| 39 standard houses | 99.5 / 98.4, 43 jags | 99.4 / 98.7, 47 jags |
| 24 random rows (seed 257) | 95.9 / 86.8, 27 jags | 96.2 / 87.8, 16 jags |

`flat-row-1` loses 5 points of roof, `gable-row-3` gains 16 of walls. Both are luck of the draw, so the baseline was
saved again. The size of the swings is a finding of its own: the clean-up still lands in different places from
different random numbers. Making it settle on one answer is open.

Rejected: a seed per building number, since the number depends on the scene; and picking the seed with the best scores.

Seed 257 is used up.
