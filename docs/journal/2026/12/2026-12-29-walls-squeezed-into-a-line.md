---
id: "2026-12-29-walls-squeezed-into-a-line"
date: 2026-12-29
title: "Walls squeezed into a line — why two houses were not closed"
tags: [close-shape, watertight, walls, synthetic, v7]
category: bugfix
status: concluded
refs: ["2026-12-28-closed-building-shape", "2026-12-29-straight-roof-edges"]
pipeline: v7
---

# Walls squeezed into a line

Of 36 random houses that nothing was tuned on (`patchy` and harder ones with wings and
towers, seed 101), two came out of `v7-close-shape` with 11 m and 16 m of open edges.

## Cause

Corners less than 5 cm apart are joined at the end. That turns a wall narrower than 5 cm into
a line: a face with its bottom, a middle and its top corner above each other. The three walls
around it still matched it, one along its whole height and two along the lower and the upper
part. As a list of corners the shape was closed, but one of its faces had no surface. Anything
that skips such a face, as the check does, sees a slit from the floor to the roof.

The unit test for random roofs did not show it, because it only looked at the corner lists.

## The change (`v7-close-shape` v4)

- A face whose corners all lie on one line is dropped. Its middle corners are first put on the
  long edge of the wall beside it, so the walls around it match each other.
- Joining corners can also turn a very narrow wall by up to 90°. Its normal is now measured
  again. Before, the plane written for such a wall did not contain its outline.

The random test now asks that every face has a surface on the side of its normal. Four faces
in its 600 cases failed that before.

## Result

Both houses are closed. The scores of the 27 standard houses and of the other 34 random ones
have not changed, and 40 more random houses (seed 103) are all closed.
