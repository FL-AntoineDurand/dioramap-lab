---
id: "2026-12-29-very-large-buildings"
date: 2026-12-29
title: "Very large buildings — no abort, and a faster closing step"
tags: [regularize, close-shape, performance, lod2-contest, v7]
category: bugfix
status: concluded
refs: ["2026-12-29-old-dense-blocks-finish"]
pipeline: v7
---

# City blocks of 50,000 points

The largest blocks of the contest area urban2 showed two faults.

## The program stopped

`v7-boundary-regularize` had room for 64 new corners per building, and called `abort()` beyond that. In
the processor this would end every scene in progress, not only the one with the large building.
`Node_152161` needs more than 64.

Each roof may get 24 new corners, so the room is now 24 per roof and cannot run out. A unit test with 72
roofs aborted before. With 33 rounds the block itself aborted before and now takes 96 s. Its full 200
rounds were stopped after 30 minutes, still running.

## Closing took more than 25 minutes

`v7-close-shape` cuts the plan along the lines of all roof edges: 51 roofs give 125,600 cells.

1. `merge_small` went through all edges and cells again for every sliver. It now looks up the edges of
   the sliver.
2. `straighten` tested every small piece of the plan again, for each roof and each pass. It now remembers
   the box each test looked at, and repeats a test only when something in that box changed. For the
   overhang of a roof, that means only near that roof.

| `v7-close-shape`, 5 rounds of clean-up before it | Before | After |
|---|---|---|
| Node_183724 | over 25 min (stopped) | 198 s |
| Node_127887 | over 25 min (stopped) | 234 s |

The order of the tests and of the sums is the same, so the result should be too. 23 contest buildings and
80 synthetic houses (standard set, seed 227) give identical closed models. The two blocks in the table
could not be compared, because the old version never finished.

## Rejected

Marking what a change can reach by walking from cell to cell, up to the largest piece that may move. Thin
slivers have almost no area, so the walk reached most of the plan and was slower.

## Still open

Most of the time left in closing is the first full pass of `straighten` and the tests per roof. Fewer cells
would help more than faster tests: each roof edge cuts the whole plan, also far from its roof.
