---
id: "2026-12-31-overhang-of-near-eaves"
date: 2026-12-31
title: "An overhang guessed from near eaves: better guess, no better models"
tags: [walls, overhang, synthetic, rejected, v7]
category: experiment
status: concluded
refs: ["2026-12-30-a-hedge-ends", "2026-12-30-eaves-that-agree"]
pipeline: v7
---

# An overhang guessed from near eaves: better guess, no better models

Where the laser hits no wall under an eave, `v7-wall-detect` takes the median overhang of the eaves where it did. A
short stub counts there like a whole side. On a building in Delft (84256, 447511) one stub of 2 m gives its 1.25 m to
all others. **No change was made.**

## How good the guess is

The true overhang is known for synthetic houses. 432 houses of five kinds, some scanned from one side, with windows in the walls, 4700 eaves with
a wall behind them:

- Where a wall is seen, the overhang is 0.02 m off on average. 17 of 2278 eaves are more than 0.25 m off, all of
  them beside hedges, cars and the like.
- Where it is guessed, it is 0.10 m off, and more than 0.3 m along 6 % of the length.

## Ways to guess

Mean error in metres, on two groups of houses (1364 and 1313 guessed eaves):

| Guess | First | Second |
|---|---|---|
| Median of the house (now) | 0.097 | 0.099 |
| Nearest eave | 0.073 | 0.087 |
| Median, near eaves count more | 0.074 | 0.087 |
| The same, eaves under 4 m count less | 0.075 | 0.085 |
| Best of the eaves that were seen, if one could know it | 0.045 | 0.055 |

Letting the usual 0.3 m vote too was worse than the near eaves alone. So was weighing by the full length.

## Why it was not kept

"Near eaves count more, eaves under 4 m less" was built and compared, roofs / walls:

| Check | Before | After |
|---|---|---|
| Seven new synthetic sets, walls on average | 96.53 | 96.28 |
| Standard houses | 99.66 / 97.56 | 99.63 / 97.49 |
| Contest buildings, sides under 1 m | 529 | 560 |
| Viewer, points explained, Delft and suburb | 85.4 %, 92.9 % | 85.5 %, 92.8 % |
| The building in Delft, walls (384 m2 before v9 of the step) | 312 m2 | 321 m2 |

Buildings with wings gain a little. Plain houses gain or lose 10 to 40 points at random: their sides have unrelated
overhangs, one wrong wall costs a lot, and the near eave is not always the better one. Each side now
gets a value of its own, and this makes more short steps where roofs meet.

In Delft most sides are themselves short, so weights do not save it.

## Still open

Hedges, cars and ledges still give 17 wrong overhangs of 2278, and each is copied to other walls.
