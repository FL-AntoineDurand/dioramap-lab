---
id: "2026-12-30-eaves-that-agree"
date: 2026-12-30
title: "Eaves that agree on where the walls stand"
tags: [walls, overhang, synthetic, v7]
category: development
status: concluded
refs: ["2026-12-30-roofs-over-bare-places"]
pipeline: v7
---

# Eaves that agree on where the walls stand

Found by the study of roof outlines: one bad outline can take the score of all walls of a house to 0.

## Why

Where the laser hit no wall at all, `v7-wall-detect` guesses the overhang of the whole house from the ground it saw
under the eaves: the wall cannot stand where there is ground. It took the deepest such value of any eave. An outline
that lies 0.7 m too far out shows ground 0.7 m deeper than the others do, and then moved every wall of the house in.

## What changed

`v7-wall-detect` v8 takes the value that a quarter of the length of the eaves confirms, counting the eaves with ground
under them. The eave with the wrong outline still keeps its own value: there the wall does stand that far in.

## Results

60 hip houses with bare places (seeds 431, 433, 439, 443 of `random_bare(60, seed)`). In 16 of them no wall was hit.

| Guess for those 16 | Mean error | More than 0.2 m too deep | Too shallow |
|---|---|---|---|
| Deepest (before) | 0.37 m | 7 | 2 |
| Second deepest | 0.20 m | 1 | 6 |
| Half of the eaves | 0.20 m | 0 | 6 |
| 35 % of the eaves | 0.16 m | 0 | 6 |
| A quarter of the eaves (chosen) | 0.14 m | 0 | 6 |
| 15 % of the eaves | 0.29 m | 4 | 5 |

The share was chosen on these houses, so the first two rows below are the independent check.

| Roofs / walls | Before | After |
|---|---|---|
| New houses with bare places, seed 409 | 98.23 / 95.03 | 98.23 / 94.89 |
| New houses with bare places, seed 421 | 97.56 / 91.33 | 97.59 / 93.62 |
| The 60 hip houses | 98.6 / 83.8 | 98.7 / 93.2 |

Six of the 60 hip houses go from hardly any wall in place to 79 points or more higher. Two houses in all lose 4 and 5
points on walls: there the deepest value happened to be nearer. The scores of the standard houses, the contest
buildings and five other sets stay the same. At a real place in the viewer (48.7145, 2.2457) 42 of 44 buildings do not
change, and the other two get 1 to 2 m2 more wall.

All numbers above were measured with the outlines before v4 of `v7-roof-outlines`. With v4, wrong outlines are rarer and
the gain is smaller, but no house gets noticeably worse any more:

| Roofs / walls, with outlines v4 | Before | After |
|---|---|---|
| Seed 409 | 98.36 / 93.10 | 98.42 / 96.53 |
| Seed 421 | 97.94 / 96.09 | 97.94 / 96.15 |
| The 60 hip houses | 99.5 / 92.5 | 99.5 / 95.6 |

## Still open

- Where the laser saw little ground under all eaves, the guess stays too shallow (6 of the 16).
