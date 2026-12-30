---
id: "2026-12-30-walls-that-cut-corners"
date: 2026-12-30
title: "Pinched wings — a guessed wall no longer cuts through the roof's points"
tags: [walls, wings, closed-shape, v7]
category: bugfix
status: concluded
refs: ["2026-12-29-roof-sides-without-a-plane", "2026-12-29-laser-points-choose-the-roof"]
pipeline: v7
---

# Pinched corners where a wing meets the main roof

The south wing of `hip-wings` was narrow in the middle, although the laser points of its roof fill the
whole rectangle.

## Cause

The outline of a roof side can cut a corner off. `v7-wall-detect` then puts a wall along the cut, and
`v7-close-shape` lets a roof run past its wall only as an overhang. So one guessed wall outweighed all
the points behind it.

## The change

`v7-close-shape` leaves out a wall when both hold:

- The points of its roof reach 0.6 m further beyond one part of the wall than beyond another (parts of
  0.5 m). Beyond a real wall they end along a line parallel to it.
- It is more than 20 degrees off the direction of every longer wall, and off the square to it.

| Check, roofs / walls | Before | After |
|---|---|---|
| Standard houses (39) | 99.5 / 98.4, 43 jags | 99.5 / 98.6, 42 jags |
| `hip-wings` | 99.5 / 89.9 | 99.6 / 97.0 |
| 160 new houses (seeds 229, 233, 241, 251) | 99.51 / 97.26 | 99.52 / 97.34 |
| Of these: `wings-251-09`, walls | | +12.8 |
| Of these: `wings-233-09` | | -0.8 / -1.4, the worst |
| 49 new houses in rows (seed 239) | 98.0 / 97.4 | the same |

Most houses do not have such a wall and stay the same. On 68 real contest buildings, used only to see
where things go wrong, the points covered go from 85.2 to 85.3 %.

## Rejected

- Only the test on the points, without the angle: it removed a real wall.
- An angle of 10 degrees instead of 20: `garage` lost 5 points of walls. A real wall there is seen
  unevenly and comes out 16 degrees off. The cuts that were looked at in detail are 26 to 35 degrees off.

## Still open

The outer corners of some hipped wings are still cut off, as before. This change does not touch them.
