---
id: "2026-12-30-several-cores-in-one-step"
date: 2026-12-30
title: "Several cores in one step — faster alone, no slower when the server is busy"
tags: [performance, concurrency, thread-pool, shadow, normals, copc, viewer]
category: benchmark
status: concluded
refs: ["2026-12-30-faster-steps-on-the-processor"]
pipeline: viewer-full
---

The runner computes independent steps at the same time, but a viewer scene is mostly a chain: laser file, then
normals and sun. Three of four threads had nothing to do for most of it.

`pool_parallel_for` lets idle threads take parts of a running step. Steps that are ready always go first, so the help
stops by itself when other scenes need the threads (`docs/CONCURRENCY.md` §6.2).

## Measures

A real server on 4 cores, 150 m scenes of Paris that differ in the settings of the normals and of the sun search,
downloads not counted. Time until the last scene is complete, two runs:

| Scenes at once | one core per step | idle cores help |
|---|---:|---:|
| 1 | 4.6 s, 4.6 s | 1.9 s, 2.0 s |
| 2 | 4.6 s, 4.6 s | 3.3 s, 3.3 s |
| 4 | 6.6 s, 7.4 s | 6.6 s, 6.5 s |

Outputs are the same to the byte.

## Choices

- **Parts of a few milliseconds at most**: 2,048 points for normals, 32 rows for the sun, one node of the laser file. A
  step that becomes ready waits for one part at most.
- **The sun search shares the rows of each cast**, not the candidate directions. The fine pass moves its centre whenever it
  finds something better, so its candidates depend on each other.
- **Laser file nodes go 32 at a time**, because a decompressed point takes far more room than what is kept of it.
- **Extra threads for each step** were not tried: with several scenes they would compete with the steps of the others.

The roof steps do not use it yet.
