---
id: "2026-12-31-point-normals-on-a-gpu"
date: 2026-12-31
title: "Point normals on a GPU — what a GeForce RTX 3060 gains"
tags: [performance, cuda, gpu, normals, viewer]
category: experiment
status: concluded
refs: ["2026-12-30-faster-steps-on-the-processor", "2026-12-30-several-cores-in-one-step"]
---

# The first real step on a graphics card

`compute-normals` was chosen because each point asks the same small question: which 16 points are nearest, and which way
do they lie flat. In a build with `DIORAMAP_CUDA` it now runs on the GPU; other builds keep the processor version.

Measured on a PC with an RTX 3060 (12 GB) and an Intel i9-11900F (8 cores, 16 threads), from points in memory to normals
in memory, so with both transfers. `normals-bench` gives these numbers. Three runs of it, medians:

| Scene | Points | 4 threads | 16 threads | GPU |
|---|---:|---:|---:|---:|
| Suburb, 100 m | 582,135 | 496 ms | 250 ms | 57 ms |
| Paris, 150 m | 958,973 | 838 ms | 450 ms | 99 ms |
| Paris, 200 m | 1,657,546 | 1,424 ms | 796 ms | 159 ms |

- **Start-up costs more than the calculation.** The first call of a program takes 0.24 s, 0.14 of it to start the card. A
  server pays that once. The first call for a scene of another size is slower as well, 0.26 to 0.51 s, not looked into.
- **In the program**, the step goes from about 0.95 s to 0.33 s, start-up included, for Paris 150 m.
- **Transfers hardly count**: 9 of the 99 ms. The search takes 72.

## Same result, nearly

All spacings and 99.987 % of the normals are the same to the byte. The others have several points at exactly the same distance for
the last place among 16 (positions are in centimetres), and the two versions pick another one. At most 14 points of a scene
turn by more than 1 degree, one by more than 5, none by more than 30.

Everything is calculated in 64 bits. A GeForce card does that at 1/64 of its speed, which had been a worry. It does not
matter here: there is little to calculate, most of the time goes to reading memory.

## Part of the gain is the method, not the card

A tree suits a GPU badly, so points are sorted into a grid of cubes, and a point looks at the cubes around it. Points that need
to look further (1 in 100) go to a grid of cubes four times as wide. The same method on one thread of a processor takes 1.3 s
for Paris where the tree takes 2.9 s. So a processor version with a grid would be about twice as fast as today's,
and the card would be about 2 to 4 times faster than that one, not 4.5 to 9. This is an estimate: it was not tried with several threads.

## Not explained

In the program on that PC, 20 of 26 runs of the processor version kept one core busy and took 2.2 to 2.7 s. The other 6 took 0.95 s.
On a cloud machine with 4 cores all 12 runs took 0.92 to 0.94 s, and the benchmark never showed it. The PC runs Linux inside
Windows (WSL2). Two of the GPU runs paused for 4 s, once outside the step.
