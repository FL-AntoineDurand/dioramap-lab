---
id: "2026-12-30-faster-steps-on-the-processor"
date: 2026-12-30
title: "Faster steps on the processor — what the profile says, and what did not help"
tags: [performance, profiling, shadow, normals, kd-tree, simd, viewer, v7]
category: benchmark
status: concluded
refs: ["2026-12-29-old-dense-blocks-finish"]
pipeline: viewer-full
---

# Where the time goes

GPU steps are being prepared, but most steps will stay on the processor. Each was timed and profiled (`perf`,
`strace`) on three scenes, from a cache that held the downloads only. Times are for one core of a 4-core Xeon.

| Step | Paris, 150 m, before | after | suburb, 100 m, before | after |
|---|---:|---:|---:|---:|
| find-best-sun-time | 16.3 s | 1.9 s | 4.7 s | 0.56 s |
| compute-normals | 5.5 s | 2.9 s | 3.0 s | 1.7 s |
| laz-extract-disc | 1.6 s | 1.6 s | 1.6 s | 1.6 s |
| fit-cadastre-to-lidar | 0.72 s | 0.07 s | 0.29 s | 0.01 s |
| all steps | 24.3 s | 6.7 s | 9.7 s | 4.0 s |

Every output compared is the same to the byte, so no step changes version.

## What helped

- **Sun search.** A cast sends one ray per cell, and each ray worked out its own column and row at every step, with
  two divisions. In one direction the column depends only on the starting column, and the row only on the
  starting row: they are now computed once per cast. Rays then go 16 at a time, in four vectors of four lanes. The
  additions are the same, in the same order, so rounding is too.
- **Normals.** Points were visited in file order, all over the tree. They are now copied and visited in the order of
  the tree. Building the tree sorted every level completely to take its median; the order of a stable sort is
  known (this axis, then the two above, then the index), so the median is selected directly: four times faster,
  same tree. The searches keep their own stack instead of recursing.
- **Fit of the cadastre.** It multiplied two rasters for 3,721 offsets, and one of them is nearly all zeros. Only the cells
  of the outlines are visited now.

## What did not help

- **Compiling everything for AVX2.** No gain on normals, on reading the laser files or on the roof steps. Their time goes
  to branches, memory and sequential decoding.
- **AVX2 for the sun search only.** The compiler would not vectorise the search for the lowest of 16 rays, because of
  the rules for NaN. With explicit vectors of 4 lanes, available everywhere, the step is faster than AVX2 made
  it. One vector of 16 lanes was much slower: GCC takes it apart.
- **System calls and memory allocation.** About 0.1 s of a scene, mostly `mprotect` when a thread's heap grows. Page
  clearing is about 1 % of the roof run.
- **The large graphs copied between roof steps** (74 MB each in Caen). They looked expensive; all copies together
  are 2 % of the run.

## What is left

- **Roofs** (Caen, 25 m, 13 s) hardly change: `v7-boundary-regularize` alone is 8 s, and `v7-boundary-signals` 1.5 s, where
  every cell looks at every point. Another way to draw outlines is being tried, so they were left alone.
- **Reading the laser files** is sequential inside a chunk. Only several chunks at once would help.
- **Several cores per step.** Every step still uses one core.
