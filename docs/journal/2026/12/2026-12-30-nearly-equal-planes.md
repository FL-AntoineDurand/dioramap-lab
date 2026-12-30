---
id: "2026-12-30-nearly-equal-planes"
date: 2026-12-30
title: "Nearly equal planes on one roof: left apart"
tags: [roofs, planes, grow-refit-merge, rejected]
category: experiment
status: concluded
refs: ["2026-12-30-price-of-a-corner"]
---

# Nearly equal planes on one roof: left apart

On 68 contest buildings, 236 pairs of touching planes differ by less than
8 degrees and 0.35 m. The question was whether v7-grow-refit-merge should have
joined them, and whether that would remove short roof sides. **No change was
made.**

## What was looked at

- One plane fits both sets of points with an error of at most 0.075 m in 115 of
  the 236 pairs.
- 38 of those 115 could be matched to a pair in the last merge round. In all of
  them the smaller or later plane fails the test "the joined plane also fits
  the points this plane owns"; in 26 it is the only test that fails. The other
  77 could not be matched to a pair in that round, so what kept them apart is
  not known.
- Misaligned scan passes are not the reason. In a pair, both planes hold nearly
  the same mix of passes (median difference 4 %), and within a plane the passes
  agree to about 4 mm (median).
- In the pairs looked at one by one, two finer planes fit their own area to
  about 3 cm, while one plane over both gives 5 to 9 cm. That points to small
  real differences in height or slope, not to one flat roof split by mistake.

## Tried and rejected

Test a plane on all the points it claims, not only on those it owns. The owned
points of a small plane are the ones the large plane fits worst, so the test
looked too strict.

| | before | tried |
|---|---|---|
| nearly equal pairs, contest | 236 | 222 |
| short sides, contest | 521 | 541 |
| points explained, contest | 92.2 % | 92.1 % |
| three new synthetic sets, roofs / walls | the same | the same |

It joins few pairs, gives more short sides, and brings nothing on synthetic
houses.

Only 95 of the 521 short sides lie where such planes touch, so even a perfect
answer here would change little.
