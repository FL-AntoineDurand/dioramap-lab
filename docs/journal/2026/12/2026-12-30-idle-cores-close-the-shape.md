---
id: "2026-12-30-idle-cores-close-the-shape"
date: 2026-12-30
title: "Idle cores help close the shape, and fewer steps across gaps nobody saw"
tags: [performance, close-shape, threads, lod2-contest, v7]
category: benchmark
status: concluded
refs: ["2026-12-30-roof-steps-that-ask-once", "2026-12-30-several-cores-in-one-step", "2026-12-30-bare-ridges"]
pipeline: v7
---

Follows `2026-12-30-roof-steps-that-ask-once`, which left labelling the cells of the plan as a third of
`v7-close-shape` on large buildings.

| `v7-close-shape` | Before | After, 1 core | After, 3 more cores |
|---|---:|---:|---:|
| Node_183724 (81 roofs) | 14.3 s | 10.9 s | 8.7 s |
| Node_127887 (101 roofs) | 48.2 s | 43.9 s | 38.4 s |
| Node_152161, the largest of urban2 | 394 s | not run | 316 s |

On 32 buildings of urban2, three at a time on 4 cores, closing takes 20.4 s in place of 29.0. All 26 results per
building are the same to the byte, so the step keeps its version.

- **Cells do not depend on each other**, so idle cores of the processor take 64 at a time. With several buildings at once
  there are few idle cores and little to gain.
- **Gaps nobody saw.** Half of the labelling time was `in_unseen_gap`. Around a spot without a roof it walks up to 4 m in 16
  directions and asked every roof of the building at every 20 cm. It now asks only the roofs within reach, and stops when
  the directions that are left cannot make up the three it needs.

Node_152161 does finish, which the entry before this one left open. Collecting small pieces is 43 % of what is left there,
and is one long chain of decisions: each move changes the next question. Cutting the plan only near each roof is still
the best next step.
