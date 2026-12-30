---
id: "2026-12-29-old-dense-blocks-finish"
date: 2026-12-29
title: "Old, dense blocks — the outline clean-up finishes, with the same result"
tags: [regularize, performance, dense-blocks, belgium, v7]
category: development
status: concluded
refs: ["2026-12-29-each-point-to-its-nearest-building"]
pipeline: v7
---

# Why old town centres took minutes

In blocks of touching old houses in Roeselare and Brussels, `v7-boundary-regularize` ran for minutes.
It moves outline corners in small steps and scores each try. One building there can have several hundred
corners.

## What took the time

1. Each try measured every laser point of the roof against every side of its outline, although only one
   or two corners had moved.
2. Each round scored all the single moves again, although a round keeps only one of them.
3. The test that protects compact shapes ran for tries that had already lost.
4. Each pair of roof edges got its exact alignment cost (an `acos` and an `exp`), although most pairs are
   far too far apart to count.
5. After each move, the search for corners to merge asked which roofs a corner belongs to, by scanning
   every outline, before it looked at the distance.

## The change

The same questions are asked in a cheaper order, and answers that cannot have changed are kept
(`wsd_eval`). The result is the same to the byte, so the step keeps its version and cached results stay
valid.

| Clean-up step alone | Before | After |
|---|---|---|
| Roeselare (50.942246, 3.124184, 25 m) | 53 s | 10 s |
| Brussels (50.82852, 4.36189, 15 m) | not measured | 66 s |

- With only shortcuts 1 to 4, the Brussels block took 161 s.
- On the main branch Roeselare took 513 s. Most of that went away when each point was given to its nearest
  building only: touching houses no longer carry each other's points.
- 40 new random houses (seed 223): all closed models identical. Standard houses: same scores.
- A unit test compares the shortcuts with the plain calculation, bit for bit.

## Rejected: 40 rounds instead of 200

An earlier study found the same scores with 40 rounds. With the houses of today, that no longer holds:
`hip-wings` loses 2.9 points on walls, and on 40 new houses (seed 211) 8 get worse and 4 better. In the
Brussels block the total cost after 40 rounds is still 3.3 times what it is after 200.

## Still open

The Brussels block needs a minute. What is left is mostly the alignment of each edge with all others,
which grows with the square of the number of edges.
