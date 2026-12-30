# Glossary

Internal names used throughout the code, docs and journal.

## Engine

| Term | Meaning |
|---|---|
| **step** | A versioned processing unit with declared `reads` / `writes` (artifacts). C struct `step_def_t`. One directory per step family under `steps/`. |
| **artifact** | A named, typed output of a step (`lidar-positions`, `grm-owner`, …). Content-addressed in the store. |
| **pipeline** | JSON list of steps + params (`pipelines/smoke/*.json`). The runner resolves it into a DAG. |
| **store / intent map** | The content-addressed cache. The *store* holds artifact bytes by hash. The *intent map* maps "this step, these inputs, these params" to the output hash, so unchanged work is skipped. See `docs/HASH-MODEL.md`, `docs/adr/ADR-001-HASH-MODEL.md`. |
| **batch / serve** | The two processor modes: run a pipeline once to disk, or stream artifacts to WebSocket clients. |
| **visibility (public/debug)** | Per-artifact metadata. Viewer-facing artifacts are `public`; intermediate ones are `debug`. Informational only; the server does not filter by it. |
| **idle cores** | A long step can hand pieces of its work to threads with nothing else to do (`pool_parallel_for`). Same result to the byte. |
| **nested run** | A step that runs other steps itself, with their cache (`step_run_nested`). `model-buildings` does it for each building. |
| **GPU step** | A step marked as CUDA. It runs alone on the card, on a thread of its own. None of the processing steps is one yet. |
| **v3** | Codebase generation: this C engine. **v2** was the earlier JavaScript R&D bench (not published); the journal often compares the two. |

## Roof reconstruction (`steps/v7`)

| Term | Meaning |
|---|---|
| **v7** | Pipeline generation: the current roof-reconstruction chain. Earlier ones (v4–v6x) existed only in the JS prototype. |
| **tile signals** | Per-point local features (normals, curvature, spacing) with density compensation. |
| **beam incidence** | Recovering each laser beam's direction from scan angle and flight strip (point source ID, **PSID**), without the aircraft trajectory. |
| **ts-weight** | Per-point tangential area (m²) used as a sample weight. Roughly 1/density, not 1. |
| **hemisphere segment / normal cascade** | Plane segmentation by clustering normals on the hemisphere, then by offset, then by connectivity. |
| **seed** | Initial plane hypotheses from the cascade (`v7-normal-cascade-seed`). |
| **density voids / ghost planes** | Plane hypotheses inferred from regions where points are missing (dropout), `v7-density-voids-2`. |
| **GRM** | *Grow–refit–merge* (`v7-grow-refit-merge`): region growing, per-strip refit and plane merging. |
| **roof graph** | Planes + shared edges + corners + outline polygons; binary TLV format spec in `docs/plan/ROOF-GRAPH-FORMAT.md`. |
| **roof outlines** | Drawing each roof's outline as whole straight sides (`v7-roof-outlines`). It replaced the signals, corners, polygons, regularize and classify steps below in the bundled pipelines. |
| **boundary topology** | Finding which planes meet, and along which line (`v7-boundary-topology`). |
| **boundary signals / corners** | *Not in the bundled pipelines any more.* Per-point boundary evidence and corner candidates (`v7-boundary-signals`, `-corners`). |
| **bp1 / bp2 / bp3** | *Not in the bundled pipelines any more.* Successive designs of the outline-polygon step. `v7-boundary-polygons-2` implements the *bp3* design: contour arc-length walk + windowed or-opt under a compactness cost. |
| **WSD** | *Wrong-side distance*: polygon cost term, the distance of a plane's own points falling outside its outline. |
| **regularize** | *Not in the bundled pipelines any more.* Outline regularization (`v7-boundary-regularize`): snapping, corner insertion, compactness gate. |
| **D.0 … D.8** | Numbered sub-stages of the boundary/regularize chain, as named in the step docs (`*.doc.json`) and journal entries. |
| **wall detect** | Building the walls under the roof outlines, behind the eave overhang (`v7-wall-detect`). |
| **close shape** | Joining roofs, walls and floor into one closed shape (`v7-close-shape`). Overhangs stay separate faces. |
| **round part** | A cone or dome (round tower, turret): found before the flat roofs, and put back into the closed shape as regular flat sides (`v7-round-parts`). |
| **rooftop object** | A box around something that stands on a roof: chimney, air conditioning unit, vent (`v7-rooftop-objects`). Not part of the closed shape. |
| **intrinsic score** | Ground-truth-free model-quality score (`v7-score-intrinsic*`). |
| **dahouet** | The most-studied real test building (`data/test-cases/real-22186-dahouet-502*`). *bldgonly* = the per-building extract subset. |

## Building models in the viewer (`steps/buildings`)

| Term | Meaning |
|---|---|
| **building model** | The closed shape of one building, drawn with the aerial photo on its roofs in place of its laser points (`model-buildings`, pipeline `viewer-buildings`). |
| **building key** | What identifies a building in the cache: the hash of its own laser points and outlines, not a cadastre id. See `docs/plan/PLAN-BUILDING-MODELS.md`. |
| **square / cell** | The fixed 100 m grid on which buildings are cut out, so that every scene cuts them the same way. |

## Data

| Term | Meaning |
|---|---|
| **provider** | The descriptor of a country or region: its services, projection, classes and credits (`steps/providers/`). See `docs/plan/PLAN-PROVIDERS.md`. |
| **scene CRS** | The projection a scene is computed in: that of its country, in metres. |
| **LiDAR HD** | IGN's national aerial LiDAR programme (~10+ pts/m², classified, COPC). |
| **COPC** | Cloud-Optimized Point Cloud: LAZ with an octree index for HTTP range reads. |
| **BD ORTHO / IRC** | IGN orthophotos (RGB and infrared). Infrared photos are used for NDVI vegetation masks in every country that publishes them; Switzerland uses the greenness of the colour photo. |
| **nDSM** | Normalized digital surface model (surface minus terrain). |
| **L93** | Lambert-93 (EPSG:2154), the French projection. Field names that end in `_l93` date from the France-only engine and mean the scene CRS. |
| **EPT** | Entwine Point Tiles: an octree of small LAZ files, how the US surveys are published. |
| **INSEE code** | 5-digit French commune code, used in test-case names (`real-<insee>-<place>-<id>`). |
