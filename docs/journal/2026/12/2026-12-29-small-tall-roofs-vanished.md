---
id: "2026-12-29-small-tall-roofs-vanished"
date: 2026-12-29
title: "Small tall roofs vanished — their walls cost more than the roof"
tags: [close-shape, walls, synthetic, v7]
category: bugfix
status: concluded
refs: ["2026-12-28-closed-building-shape", "2026-12-29-laser-points-choose-the-roof"]
pipeline: v7
---

# Small tall roofs vanished

A block of 5.4 x 5.4 m and 9 m high came out of `v7-close-shape` as nothing at all, although
its roof and its four walls had been found.

## Cause

The clean-up of the cells weighs 1 m² of wall as 0.2 m² of roof in the wrong place. This block
has 194 m² of walls for 29 m² of roof, so having no building was cheaper. The same took small
tall parts away from larger houses. A sloped roof mostly escaped, because its cells go one by
one and the first one costs too much.

## The change (`v7-close-shape` v6)

After the clean-up, each connected piece of a roof of 4 m² or more that changed hands gets
back what the votes said.

The random unit test then found 4 open shapes in 600: a roof that reached the border of the
cut plan got no wall there. The border now counts as a line like the others.

Rejected: counting at most 3 m of wall height. It keeps the block too, but brings back wrong
corners elsewhere (`hip-wings` walls lose 12 points, `church` 5).

## Result

24 random flat blocks, 2.5 to 7 m wide and 5 to 14 m high (seed 131):

| | Lost before | Lost now | Roofs now | Walls now |
|---|---|---|---|---|
| 8 alone | 8 | 0 | 99.9 | 100.0 |
| 8 on a larger house | 4 | 0 | 99.8 | 99.3 |
| 8 beside one | 2 | 0 | 99.9 | 99.9 |

The 31 standard houses do not change. The check gets two houses for this, `tall-flat` and
`turret`. No building of the contest sample of 68 had this fault.
