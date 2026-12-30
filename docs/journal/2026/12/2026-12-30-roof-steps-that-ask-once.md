---
id: "2026-12-30-roof-steps-that-ask-once"
date: 2026-12-30
title: "Roof steps that ask each question once — four times faster, same models"
tags: [performance, profiling, close-shape, grow-refit-merge, tile-signals, hemisphere-segment, lod2-contest, v7]
category: benchmark
status: concluded
refs: ["2026-12-29-very-large-buildings", "2026-12-30-faster-steps-on-the-processor", "2026-12-30-several-cores-in-one-step", "2026-12-30-whole-sides"]
pipeline: v7
---

# Where the time goes, now that the outlines are cheap

With `v7-roof-outlines` in place of the old chain, closing the shape is the slowest roof step again. Measured on 34
buildings of the contest area urban2, from 12 to 5,330 m2, up to 50,000 points each, and on a block of Caen (25 m).

| Step, 32 buildings together | Before | After |
|---|---:|---:|
| v7-close-shape | 134.2 s | 28.9 s |
| v7-grow-refit-merge | 13.4 s | 2.2 s |
| v7-tile-signals | 12.5 s | 3.3 s |
| v7-hemisphere-segment | 6.6 s | 1.5 s |
| v7-round-parts | 3.0 s | 2.4 s |
| all roof steps | 173 s | 42 s |

Three buildings at a time on 4 cores, both versions run one after the other: earlier in the day the same machine was a
third slower. All 26 results compared per building, final models included, are the same to the byte, so no step
changes version. The block in Caen goes from 3.4 to 1.2 s, downloads not counted.

| `v7-close-shape` alone | Before | After |
|---|---:|---:|
| Node_183724 (81 roofs, 87,000 cells) | 63 s | 15 s |
| Node_127887 (101 roofs, 209,000 cells) | 289 s | 55 s |
| Node_152161 | over 35 min (stopped) | over 8 min (stopped) |

## Closing: most questions were asked before

`straighten` looks for small pieces that a line cuts off an outline. For every two edges at a corner of the plan it
collects the cells between their lines, until that is more than 4 m2. On Node_183724 that made 4.2 million searches,
and 90 % of them, with more than 95 % of the cells visited, ended in "too large".

1. **The same piece from another edge.** All edges of one line that border a piece give the same answer. A search now
   leaves its answer at every such edge it meets. At a corner, two pairs of edges with the same two lines give the
   same piece as well.
2. **Stop as soon as the answer is known.** A piece cannot join an overhang when one of its cells cannot hang there, and
   cannot leave a roof that has less area left to lose.
3. **Skip a whole corner** when nothing has changed around any of its tests.
4. **Cutting a round tower into the plan** compared every edge of every cell with every cut. Each corner now knows its
   cuts. Only Node_152161 has enough cells for this to show: it was still cutting after 8 minutes, and is past it now.
5. Neighbours, areas and boxes lie next to each other in memory.

One trap: the first version of 1 changed one building in 33. The area a roof can still lose is counted for the roof of the
cell where the search *starts*, and a piece can hold cells that came from two roofs. In that case the answer is not shared.

## The other steps

- **Growing planes** searched the neighbours of a point again in every round, for every plane. The radius never changes,
  so the lists are now made once, by all idle cores.
- **Point signals** weigh the neighbours of a point by how crowded their direction is, for 8, 16 and 32 neighbours. The
  short sums are the beginning of the long one, and each pair counts for both: 496 calls of `exp` in place of 1,344. Idle
  cores take part.
- **Grouping by direction** looked up every neighbour by going through the list of the whole group. It now has a table.
- **Round parts** sorted the heights of each ring to take the median, which is now selected directly.

## What did not help much

- Packing the state and the box of a cell in one place: 5 % on Node_183724, nothing on Node_127887.

## Next

- `label_cells` is now a third of closing on large buildings. Its cells are independent, so idle cores could share
  them. Left alone for now, because how it decides is being worked on.
- Fewer cells would still help most: each roof edge cuts the whole plan, also far from its roof.
- The votes take one number per cell and roof, over 2 GB on Node_152161. Most are zero.
