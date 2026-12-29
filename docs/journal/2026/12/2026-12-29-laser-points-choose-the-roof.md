---
id: "2026-12-29-laser-points-choose-the-roof"
date: 2026-12-29
title: "Laser points choose the roof — the closed shape no longer trusts the outlines alone"
tags: [close-shape, votes, outlines, synthetic, real-data, v7]
category: development
status: concluded
refs: ["2026-12-29-which-roof-steps-earn-their-place", "2026-12-29-ways-to-close-a-model"]
pipeline: v7
---

# Laser points choose the roof

Drawing the outlines loses roof that plane detection had found, and `v7-close-shape` could not
bring it back: each plan cell went to the roof whose outline covers it.

## The change (`v7-close-shape` v5)

The outlines still say where edges can run. Which roof a spot belongs to is now read from the
laser points within 0.6 m, each of which knows its roof plane (`grm-owner`). Close points
count more. Without points, or where most are on no roof, the outlines decide as before.

## Tried

On the 31 standard houses:

| Version | Roofs | Walls | Jags |
|---|---|---|---|
| before | 99.35 | 97.6 | 82 |
| nearest point within 0.35 m decides | 99.5 | 97.0 | 113 |
| majority within 0.6 m | 99.6 | 97.4 | 73 |
| the same, but only where an outline covers the spot | 99.4 | 97.7 | 72 |
| the same, but not past a wall outside the outline (**kept**) | 99.55 | 97.9 | 68 |

The first two made walls worse. Points of an eave often lie a little outside its outline, and
the test for "past the wall" did not work there, so the house grew under its own eave.

## Result

80 random houses that nothing was tuned on (seeds 109 and 113):

| | Roofs | Walls | Jags |
|---|---|---|---|
| before | 98.0 | 94.9 | 442 |
| now | 98.5 | 95.6 | 443 |

24 are better, 11 worse, all closed. Most of the gain and most of the losses are at round
towers, which stay wrong either way. Of the 31 standard houses only `mansard` gets worse
(walls 100 to 99.7, four short sides). The real building of `v7.json` keeps its 209 m² and its
main roofs. Its three small dormers change shape, and not for the better.

On the 68 contest buildings the model covers 82.7% of the building points (81.5 before). 18
keep clearly more roof and one slightly less.

A trap met on the way: deleting stored results from a cache folder by hand but keeping its
`intent.log` makes a later version with the same step number reuse an older result. Restore
both, or use a new cache folder.

## Limits

It brings a roof back only where some outline already gives an edge near its real end. On
several contest buildings the recovered roof still ends at a slanted line. The next step is
to propose lines from the points themselves, which should help the dormers too.
