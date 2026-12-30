---
id: "2026-12-30-original-and-new-outlines"
date: 2026-12-30
title: "The best of the original outline steps, inside the new one"
tags: [outlines, laser-beams, shadows, trees, regularize, synthetic, literature, v7]
category: experiment
status: concluded
refs: ["2026-12-30-whole-sides", "2026-12-30-roofs-over-bare-places", "2026-05-10-regularization-cost-architecture"]
pipeline: v7
---

# The best of the original outline steps, inside the new one

`v7-roof-outlines` took the place of five steps. Did they know anything that it does not? Every idea of
the five was put into the new step as a switch, the original steps were run after it, and both were compared on kinds of houses that
are hard for one or the other.

## What changed

`v7-roof-outlines` v4 takes over three things:

1. **The scan is looked at along the laser beams**, as `v7-boundary-signals` did. Each roof looks at the scan in its own plane.
   A point under the plane goes to where its beam crossed the plane. Beside a wall the ground is only seen some way out,
   but the beams that reach it came down close to the eave: no roof there. A place that no beam crossed is really unknown.
2. **Trees over a roof do not end it.** Plants above the plane are left out.
3. **All points of a roof are inside its outline**, also where its end is hidden between two parallel sides: a side
   across closes it beyond the last points.

The first is the cause that the entry on bare places asked for ("telling a shadow from the direction of the laser beam").
It makes the rule of v2 for straight edges (2 m, 0.08 m) unnecessary: that rule is gone, with the extra drawing it needed.

## Results

Roofs / walls. "Original" is the five steps in place of the new one, "v2" is main before this change.
Seeds 1101 to 1106 and 1201 to 1206 chose the mix, 1301 to 1306 were only looked at afterwards; 694 houses in all.

| Houses | Original | v2 | v3 |
|---|---|---|---|
| Plain, 21 points per m2 | 99.7 / 98.6 | 99.8 / 99.5 | 99.9 / 99.8 |
| In rows | 98.2 / 96.4 | 99.6 / 99.9 | 99.6 / 99.9 |
| Bent, with bare patches | 99.4 / 96.8 | 99.5 / 97.2 | 99.5 / 97.7 |
| Bare places along ridges | 95.3 / 86.1 | 97.1 / 94.8 | 97.4 / 95.1 |
| Scanned from one side | 99.3 / 95.8 | 98.8 / 92.8 | 99.5 / 97.8 |
| Bare places, from one side | 95.9 / 84.1 | 96.1 / 84.2 | 97.0 / 93.3 |
| 8 points per m2 | 98.0 / 89.2 | 98.9 / 95.8 | 98.9 / 96.4 |
| 8 points per m2, from one side | 97.1 / 88.7 | 96.3 / 80.7 | 98.4 / 93.7 |
| 3 points per m2 | 85.7 / 61.9 | 91.6 / 73.1 | 92.6 / 79.0 |
| Trees over the edges | 98.7 / 91.9 | 98.2 / 88.5 | 99.1 / 96.0 |
| **Mean** | **96.7 / 88.9** | **97.6 / 90.6** | **98.2 / 94.9** |

These were measured with the prototype. The code as merged, on seeds 1301 to 1306 and on top of `v7-grow-refit-merge` v15:
97.7 / 92.2 before, 98.1 / 95.5 after, jags 448 to 373. Of the 694 houses 210 gain more than 2 points (roof and
walls together), 29 lose more than 2. Standard houses: 99.7 / 99.5 before and after, but `hip-wings` gets 3 more
short sides (walls 97.9 to 98.9) and `mansard` 2.

77 contest buildings, only to see whether something gets lost: 95.6 % (suburb) and 80.7 % (old town) of the points on a roof,
before and after. Short sides 1090 to 1137 and 2867 to 2929, same time.

New: `bench.py --trees` and `--pulses`.

## Tried

Walls, mean over the kinds of houses. "Alone" is on seeds 1001 to 1006, "missing" is what a mix of all ideas loses without it on 1101 and 1201.

| Idea from the original steps | Alone | Missing | |
|---|---|---|---|
| Beams | one side 97.0 to 99.5, 8 points per m2 from one side 77.6 to 96.2 | 2.7 to 3.9 | kept |
| Trees do not count | with the beams, trees 86.4 to 97.0 | 0.7 to 0.9 | kept |
| All points inside | 88.1 to 89.0 | 0.4 | kept |
| Directions of the neighbour roofs | patches 96.8 to 98.3 | 0.1 to 0.4 | small, more short sides on real buildings |
| Lengths that follow the point spacing | only at 3 points per m2 | 0.1 to 0.4 | the same |
| Edge halfway to the first thing beyond it | roofs lose 0.8; only gaps over 0.1 m: 3 points per m2 gain a little | 0.1 to 0.4 | more short sides |
| Corners of `v7-boundary-corners` as cheaper places to turn | 1.4 lower, 264 jags instead of 179 | | rejected |
| Lines of the walls, lines of the neighbour roofs | no change | | rejected |
| Lines where two roofs meet (ridges, hips) | no change | 1.0 higher without | rejected, see below |
| `v7-boundary-regularize` and `-classify` after the new step | 88.1 to 92.2 | | rejected, see below |

- **Cleaning up afterwards.** Alone it is the best single addition, because it repairs the same faults: with the three ideas
  in, it adds 0 to 0.7 on average. It only stays ahead at 3 points per m2 (87 against 82).
  It costs rows of houses 1 to 2 points, contest buildings lose 0.5 and 2.5 % of their points, and the
  77 of them take 1400 s instead of about 100. Its rules for sides in line with the neighbour's do most of the work.
- **Ridges.** Single outlines do get exact there. But `v7-close-shape` already ends roofs at the ridge, and where one roof of
  a house fails, `v7-wall-detect` guesses a wrong overhang for all of it. Worth another look once that guess is safer.
- Ignoring everything above the roof, not only plants: higher walls and roofs then no longer end it. Worse.
- On houses where the strips are 8 cm off and points spread by 10 cm nothing helps (70 / 65): the planes are already lost before.

## In the literature

- Whole sides: a contour, then the cheapest chain of lines by distance, angle and length
  ([Albers, Kada, Wichmann 2016](https://isprs-archives.copernicus.org/articles/XLI-B3/555/2016/isprs-archives-XLI-B3-555-2016.pdf)).
- Moving corners until a cost is lowest, as in `v7-boundary-regularize`
  ([He, Zhang, Fraser 2014](https://isprs-annals.copernicus.org/articles/II-3/65/2014/isprsannals-II-3-65-2014.pdf),
  [Jung, Jwa, Sohn 2017](https://pmc.ncbi.nlm.nih.gov/articles/PMC5375907)).
- What the beams went through, used on cells of the plan
  ([Yan, Jiang, Shan 2016](https://isprs-annals.copernicus.org/articles/III-3/379/2016/isprs-annals-III-3-379-2016.pdf)).
- Lines shared by all roofs of a building cut the plan into cells
  ([Peters et al. 2022](https://arxiv.org/pdf/2201.01191), [Bauchet et al. 2024](https://arxiv.org/pdf/2404.08104)).
- Which sides are parallel or in line is found first, then all are solved together
  ([Meidow 2026](https://isprs-annals.copernicus.org/articles/XI-2-2026/313/2026/isprs-annals-XI-2-2026-313-2026.pdf)).

## Still open

- 3 points per m2: sides in line across neighbouring roofs would help, solved together instead of by random moves.
- A house can fall from 100 to 0 for its walls when the overhang is guessed just past the 0.5 m tolerance
  (`bare-random-1101-09-hip`). One bad outline is enough.
- The code of the five original steps can go: nothing in it is still needed.
