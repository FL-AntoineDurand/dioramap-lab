# LoD2 benchmark files

Runs `pipelines/smoke/v7.json` on the
[IGN/EuroSDR LoD2 building benchmark](https://sites.google.com/view/lod2-building-benchmark)
and writes what it asks for: one CityJSON file per area, with roofs, walls and floor of
every building.

```bash
pip install -r tools/lod2-benchmark/requirements.txt
python3 tools/lod2-benchmark/lod2_benchmark.py --data lod2-benchmark --bin build/dioramap-processor --out lod2-results --jobs 4
```

This downloads the areas (380 MB) if needed and runs all four. `periurban1`, 316 buildings, takes
2 minutes on 4 cores and is the one to try a pipeline change on (`--area periurban1`). All
four take about an hour and a half. Results are kept per building, so an interrupted run
goes on where it stopped. Add `--redo` after a change to the pipeline. `--limit 25` tries a few
buildings per area.

| Output | Content |
|---|---|
| `<area>.city.json` | the file to submit: CityJSON 2.0, Lambert-93, LoD 2, one `Building` per footprint |
| `<area>.report.json` | per building: where its roofs come from, uncovered area, distance to the LiDAR, share of the LiDAR the roofs do not explain |

## From the pipeline to a benchmark building

The benchmark gives the exact outline of every building, so the model must fill it, no more
and no less. `solid.py` takes the roofs the pipeline found and

1. cuts the footprint into cells along their outlines, one line where two outlines almost agree;
2. gives each cell the roof plane that fits its LiDAR best, with a small cost on borders so
   that roofs stay whole;
3. gives raised parts up to 10 m² (chimneys, dormers, stair housings) the roof they stand on, because the benchmark defines LoD2 as
   "the main roof slopes, but not superstructures as dormers and chimneys"
   ([paper](https://doi.org/10.5194/isprs-archives-XLVIII-1-W6-2025-83-2025)). `--details`
   keeps them;
4. reads roofs, walls and floor off the cells. Neighbours share their corners, so every
   building is closed.

Outlines that stop just short of each other or of the footprint are joined first, or two roofs
would share a cell. The narrow strip between an outline and the footprint follows the roof beside
it: its LiDAR lies on the facade. Pieces under 60 cm wide join the roof next to them.

Only the LiDAR inside the footprint is used, plus the ground around it. Buildings with more than
140,000 points are run in tiles, and the parts of one roof are put back on one plane.

`source` in the report, and in the attributes of each building, says how it was made:

- `pipeline`: roofs found by the pipeline;
- `lidar`: a plain roof fitted to its LiDAR, because the pipeline found none, there is less than one
  building point per m², or the plain roof is much closer to the points;
- `guess`: no building points at all, mostly sheds that IGN classes as vegetation. One level
  roof, at the height of the other points or 2.5 m above ground.

## Check it

Every run ends with a check of the file it wrote (`check.py`), and fails if there is a problem:
the official CityJSON 2.0 schema, one LoD 2 `Building` per footprint in Lambert-93, roofs, walls
and floor on each, flat faces, a closed shape with a volume, roofs and floor that fill the
footprint exactly once, and roof outlines that PyScoring can read. To check a file again:

```bash
python3 tools/lod2-benchmark/check.py lod2-results/periurban1.city.json --footprints lod2-benchmark/footprints/periurban1.gpkg
```

With `--truth` it also compares roof heights with the exact answer of a synthetic area. CI does
all of this on 8 synthetic houses with the engine it has just built.

The answer to the real areas is not public, and nothing here is tuned to them. `synthetic_area.py`
writes an area made of the houses of [tests/roof-truth](../../tests/roof-truth/README.md), with the
same files as a real one plus the exact answer, to compare with IGN's own scorer,
[PyScoring](https://github.com/IGNF/pyscoring):

```bash
python3 tools/lod2-benchmark/synthetic_area.py --data /tmp/syn --random 24 --seed 59
python3 tools/lod2-benchmark/lod2_benchmark.py --data /tmp/syn --bin build/dioramap-processor --out /tmp/syn/out --area synthetic
```

Then set `GT_PATH` to `/tmp/syn/truth/synthetic.city.json` and `P_PATH` to
`/tmp/syn/out/synthetic.city.json` in PyScoring's `example/3D/config.ini`.

PyScoring takes the plane of a roof from the first three corners of its outline, and stops when
they are in line. Outlines therefore start at a corner where that works.

`python3 -m unittest discover tools/lod2-benchmark` tests `solid.py`, the written JSON, and that
`check.py` reports files broken on purpose.
