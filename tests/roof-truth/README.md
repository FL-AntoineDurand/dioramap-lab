# Roof shape check

Scores the 3D model that `pipelines/smoke/v7.json` delivers against synthetic houses
whose exact shape is known. This is the reference for judging roof and wall changes.

Real LiDAR extracts are not used for scoring: nobody knows the exact shape of those
buildings, so a score on them cannot be trusted.

## Run it

```bash
pip install -r tests/roof-truth/requirements.txt
python3 tests/roof-truth/bench.py --self-test                                      # checks the scorer, ~10 s
python3 tests/roof-truth/bench.py --bin build/dioramap-processor --out /tmp/roof --jobs 4   # ~2 min
```

The second command prints one line per house, compares it with `baseline.json`, exits
with 1 if a house lost more than one point, is no longer closed, or has more surfaces that
cross or more jags, and writes to `--out`:

- `models.png`: laser points, true shape and model side by side. Look at it: it is the
  quickest way to see what a score means.
- `scores.json`: every number.

Use `--only gable,hip` for a few houses, and `--random 24 --seed 7` for houses that no change
was tuned on. With `--random`, add `--patchy` for bent rows whose roof lost most of its points,
`--wings` for houses with two to four wings or round towers at several heights, `--bare` for
houses with places along ridges, hips and valleys where the laser saw nothing, `--rows` for houses side by
side, `--cross` for long roofs that a cross wing or a taller block cuts in two, or `--clutter` for trees, hedges, cars and ledges at the walls, which must not become roofs. Any of them can be scanned with `--one-side`: walls then cast a shadow, which
is bare like a place where a roof reflects nothing. `--trees` hangs trees over the edges of the roofs, `--windows`
gives every wall windows and glass doors that the laser partly goes through, and
`--pulses 1` scans with 3 points per m² instead of 21. When a
change is an improvement, run once more with `--save-baseline` and commit `baseline.json`
with it.

## What is measured

| Number | Meaning |
|---|---|
| roof, walls | 100 × matched area / (matched + missing + extra). 100 is the exact shape, 0 is nothing in the right place. |
| missing | true surface with no model surface near it |
| extra | model surface with no true surface near it, or doubled |
| worst corner | largest distance from a model roof corner to a true roof edge |
| open | length of edges that do not join exactly two faces. 0 means the model is watertight |
| crossing | length along which two surfaces cut through each other |
| jags | short sides (under 1 m) of the roof outlines, seen from above, where the house has none, round parts left out. Areas hardly notice a jagged edge |
| false | roofs of the model that lie for the most part on no true roof, overhangs left out |
| volume | model volume against the true volume, for closed models |

"Near" is 0.30 m for roofs and 0.50 m for walls, with normals within 25°. Every part of
the delivered outline counts, unlike in the `model-score` artifacts, which only look at
the fitted planes and the points they own: with every outline deleted, `model-score`
still gives 87.5.

`--self-test` proves the numbers react: the exact shape must score 100, and halved,
enlarged, shifted, missing or doubled surfaces must all lose points on every house.

Overhangs stick out of the closed shape: they count as roof area and for crossings, not for
open edges or volume. An overhang the laser gives no clue about changes the volume a lot and
the scores very little (`gable-wide-eaves`).

## The houses

`houses.py` builds 40 of them: common roofs (flat, shed, gable, hip, mansard and so on),
combined volumes (L, T, cross, row houses, lean-to, church, wings at several heights), and
difficult cases (wide eaves, sloping ground, dormers, courtyard, small tall blocks, round towers, a dormer cutting
through an eave, a roof with bare patches in the scan, a hip the laser did not see, a silo, a turret, a dome, a half-round end),
and two rows of houses side by side. `scan.py` flies a simulated laser over each one, with three
overlapping strips, oblique beams, noise, outliers and some wrongly classed points.
Walls are only hit where a real scanner would hit them.

In `flat-row` and `gable-row` every house has a footprint and a model of its own, and is scored
on its own, walls it shares with the next house included.

Limits: curved roofs only as cones and domes, made of so many flat
sides that they are within a few centimetres of round. Trees and chimneys are in a check of their own:

## Chimneys and other rooftop objects

```bash
python3 tests/roof-truth/rooftop.py --bin build/dioramap-processor --out /tmp/rooftop --random 24 --seed 1 --jobs 4
```

puts boxes of known size (chimneys, air conditioning units) on random houses, with trees over some
roofs, and checks the boxes of `v7-rooftop-objects`: found, missed, false, size and height. The scan is
blurred like a real one, which matters for things this small. `models.png` shows the
objects in purple. Seeds 1, 201 and 202 are used up: take new ones for an untuned check.

## Add a house

To add a house, add an entry to `catalogue()`, run `--self-test`, look at its image, then
save the baseline.
