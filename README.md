# Dioramap Lab: aerial LiDAR to 3D buildings and scenes

[![DOI](https://zenodo.org/badge/DOI/10.5281/zenodo.24443302.svg)](https://doi.org/10.5281/zenodo.24443302)
[![CI](https://github.com/FL-AntoineDurand/dioramap-lab/actions/workflows/ci.yml/badge.svg)](https://github.com/FL-AntoineDurand/dioramap-lab/actions/workflows/ci.yml)
[![License: Apache-2.0](https://img.shields.io/badge/License-Apache_2.0-blue.svg)](LICENSE)

<p align="center">
  <a href="docs/gallery/README.md"><img src="docs/gallery/img/fr-mont-saint-michel.jpg" width="820"
     alt="3D scene of Mont Saint-Michel built from IGN LiDAR HD: the abbey, the village below and the sands around"></a><br>
  <sub>Mont Saint-Michel, built from open data only: IGN LiDAR HD, BD ORTHO and the cadastre, drawn by the embeddable viewer.
  <a href="docs/assets/scene-3d.mp4">Video of Chambord, with the sun moving</a>. <a href="docs/gallery/README.md">Gallery by country</a>.</sub>
</p>

**Dioramap Lab** is a C engine and browser lab that turns **open aerial LiDAR point clouds** into:

- **3D scenes of real places** you can embed in any web page. Give it an address: it downloads the laser tiles, aerial
  photos, terrain and cadastre on demand, fits them together, tells ground, buildings and trees apart, takes the
  shadows out of the photo, and streams the scene to a three.js viewer that can light it for any date and time.
- **3D building models** (LoD2). It finds the roof planes in the laser points, draws the roof outlines, builds the
  walls, and closes everything into one watertight shape, with round towers, domes and chimneys.

> **Status: research release (v0.2).** Maintained on a best-effort basis. APIs and file formats may change. This page
> describes the `main` branch; what is not in a release yet is under *Unreleased* in the [changelog](CHANGELOG.md).

**Contents:** [Gallery](#gallery) · [Coverage](#coverage) · [Quickstart](#quickstart) ·
[3D scenes](#3d-scenes-of-real-places) · [Building models](#building-models) ·
[Embedding the viewer](#embedding-the-viewer) · [The engine](#the-engine) · [The lab](#the-lab) ·
[What's in the repo](#whats-in-the-repo) · [Documentation](docs/README.md) · [Roadmap](#roadmap)

## Gallery

<table>
<tr>
<td width="33%"><a href="docs/gallery/france.md"><img src="docs/gallery/img/fr-carcassonne.jpg" alt="Carcassonne in 3D"></a><br><sub><b>France</b>: Carcassonne</sub></td>
<td width="33%"><a href="docs/gallery/netherlands.md"><img src="docs/gallery/img/nl-muiderslot.jpg" alt="Muiderslot castle in 3D"></a><br><sub><b>The Netherlands</b>: Muiderslot</sub></td>
<td width="33%"><a href="docs/gallery/belgium.md"><img src="docs/gallery/img/be-bruges.jpg" alt="The market and belfry of Bruges in 3D"></a><br><sub><b>Belgium</b>: Bruges</sub></td>
</tr>
<tr>
<td><a href="docs/gallery/germany.md"><img src="docs/gallery/img/de-munich.jpg" alt="The Frauenkirche of Munich in 3D"></a><br><sub><b>Germany</b>: Munich</sub></td>
<td><a href="docs/gallery/estonia.md"><img src="docs/gallery/img/ee-tallinn.jpg" alt="The old town of Tallinn in 3D"></a><br><sub><b>Estonia</b>: Tallinn</sub></td>
<td><a href="docs/gallery/united-states.md"><img src="docs/gallery/img/us-capitol.jpg" alt="The United States Capitol in 3D"></a><br><sub><b>United States</b>: the Capitol</sub></td>
</tr>
<tr>
<td><a href="docs/gallery/switzerland.md"><img src="docs/gallery/img/ch-chillon.jpg" alt="Chillon castle in 3D"></a><br><sub><b>Switzerland</b>: Chillon</sub></td>
<td><a href="docs/gallery/switzerland.md"><img src="docs/gallery/img/li-vaduz.jpg" alt="Vaduz castle in 3D"></a><br><sub><b>Liechtenstein</b>: Vaduz</sub></td>
<td><a href="docs/gallery/germany.md"><img src="docs/gallery/img/de-speyer.jpg" alt="The cathedral of Speyer in 3D"></a><br><sub><b>Germany</b>: Speyer</sub></td>
</tr>
</table>

The buildings are [textured models](#building-models-in-the-viewer), an option of the viewer. More places, by country:
[docs/gallery](docs/gallery/README.md).

## Coverage

| Country | Where | Laser survey |
|---|---|---|
| [France](docs/gallery/france.md) | wherever LiDAR HD is published | IGN LiDAR HD |
| [The Netherlands](docs/gallery/netherlands.md) | all | AHN |
| [Belgium](docs/gallery/belgium.md) | Flanders and Brussels | DHMV II |
| [Germany](docs/gallery/germany.md) | Bavaria, Berlin, North Rhine-Westphalia, Rhineland-Palatinate, Saarland, Saxony, and the published part of Brandenburg | one survey per state |
| [Spain](docs/gallery/spain.md) | all but the Basque Country | PNOA LiDAR |
| Poland | the west, the south and the towns, about half of the country | GUGiK |
| [Switzerland](docs/gallery/switzerland.md) | all, with Liechtenstein | swissSURFACE3D |
| [Estonia](docs/gallery/estonia.md) | all | Maa- ja Ruumiamet |
| [United States](docs/gallery/united-states.md) | where a 3DEP survey is published, without Alaska and Hawaii | USGS 3DEP |
| [Canada](docs/gallery/canada.md) | New Brunswick; Ontario and Quebec (not Montréal yet) where a survey is published; Vancouver, Burnaby, Chilliwack, Edmonton, Red Deer, Winnipeg | provincial surveys, national archive of regional surveys |
| [New Zealand](docs/gallery/new-zealand.md) | almost all, where a survey is published | surveys of the regional councils |

The country is chosen from the location. Each country, or region, is one descriptor behind a common
[provider layer](docs/plan/PLAN-PROVIDERS.md), so scenes and building models work the same everywhere.
[How to add a country](docs/plan/PLAN-PROVIDERS.md#adding-a-country). Point densities, known limits and licences:
[gallery](docs/gallery/README.md#data), [DATA-LICENSE.md](DATA-LICENSE.md).

## Quickstart

Tested on Ubuntu 24.04 and 26.04. The browser apps need **Node.js 20+** (Ubuntu 24.04's `nodejs` package is 18; use NodeSource or `nvm`).

```bash
sudo apt-get install -y build-essential cmake ninja-build pkg-config nodejs npm \
  libwebsockets-dev libcurl4-openssl-dev libproj-dev libjpeg-dev libtiff-dev zlib1g-dev libopenjp2-7-dev libjansson-dev \
  libsqlite3-dev libssl-dev libxxhash-dev libwebp-dev python3-websockets

git clone https://github.com/FL-AntoineDurand/dioramap-lab.git && cd dioramap-lab
./scripts/fetch-third-party.sh                 # copc-lib + laz-perf, pinned
cmake -S core -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
ninja -C build && ctest --test-dir build
```

**Model a building** from the bundled laser extract (a few seconds, no download):

```bash
./build/dioramap-processor batch \
  --pipeline pipelines/smoke/v7.json --input-json '{}' \
  --produce model-score-postwall,closed-roof-graph --output-dir out/
```

**See any covered place in 3D:**

```bash
./build/dioramap-processor serve --pipelines-dir pipelines/smoke   # ws://127.0.0.1:7801, keep it running

for a in protocol scene-base viewer-sdk; do (cd apps/$a && npm ci); done
cd apps/viewer-sdk && npm run dev                                  # http://127.0.0.1:5183
```

Then open <http://127.0.0.1:5183/?lat=52.3343&lon=5.0714&radius=100> (Muiderslot), or put in your own `lat` and `lon`.
Add `&buildings=1` for [textured building models](#building-models-in-the-viewer). The first scene of a place downloads its
data: half a minute in most countries, up to several minutes in France, where whole tiles are fetched. After that it
comes from the cache.

**Run the lab**, to follow every step: `cd apps/lab-ui && npm ci && npm run dev`, then <http://127.0.0.1:5181>.

**Docker:**

```bash
docker build -t dioramap-processor .
docker run --rm -p 127.0.0.1:7801:7801 dioramap-processor
```

**Options.** `--providers fr-ign,nl-ahn` limits the server to some countries (default: all;
[ids](docs/gallery/README.md#data)). The server listens on `127.0.0.1` with no authentication by default. To expose it,
use `--bind <addr>` together with `--token <secret>`; clients then connect with
`?token=…` (or pass `token` to `DioramapViewer.init`). See [SECURITY.md](SECURITY.md).
To run it behind your own accounts (API keys, public-only access for customer
sites, usage metering, viewer add-ons), link a processor extension and use SDK
plugins: [docs/EXTENSIONS.md](docs/EXTENSIONS.md).

## 3D scenes of real places

`pipelines/smoke/viewer-full.json` turns a latitude/longitude and a radius into a
complete 3D scene. The chain, in order:

1. **Locate.** Choose the country's data provider and a local scene origin.
2. **Fetch, on demand and cached.** Laser tiles (COPC, LAZ, LAS or Entwine), cut to a disc; colour
   and infrared orthophotos; terrain, from a service or from the laser points themselves; building outlines
   and parcels where they are open; a lower-resolution surround for the horizon.
3. **Rasterize.** LiDAR rasters, normalized surface model (nDSM), building mask, ortho
   rasters.
4. **Co-register.** Align the orthophoto to the LiDAR, then fit the cadastre outlines
   to the LiDAR buildings.
5. **Classify.** Point normals, NDVI from the infrared photo (or the greenness of the colour one, where there is no infrared), normal scatter and
   near-building masks, then vegetation.
6. **Ground and parcels.** Ground surface from LiDAR, parcel lines draped on it.
7. **Shadows.** Detect shadows in the photo, recover **when the photo was taken** by
   matching them against shadows cast from the LiDAR surface model, then **deshadow**
   the orthophoto, so the scene can be lit for any date and time.

The sun starts where it was when the photo was taken, and can be moved to any date and hour. On 4 cores the computing takes
2 s for a 150 m scene of Paris; the rest of a first visit is downloads.

Pick the place with [`apps/location-picker`](apps/location-picker/README.md), a map with address search on each country's
own photos and maps:

<p align="center"><img src="docs/assets/location-picker.jpg" width="620"
   alt="Location picker: a disc selected on the aerial photo of Delft, with the address search"></p>

Each stage also exists as a smaller pipeline (`viewer-coreg.json`,
`viewer-shadows.json`, `viewer-deshadow.json`, …) so you can run and inspect it alone in
the lab UI.

## Building models

<p align="center"><img src="docs/assets/roof-shapes.png" width="820"
   alt="Four synthetic houses, each as laser points, true shape and computed model: hipped wings, dormers, mansard roof, round tower"></p>
<p align="center"><sub>Laser points in, closed model out. These houses are synthetic, so the true shape is known and the
model can be scored against it.</sub></p>

`pipelines/smoke/v7.json` builds a closed model of a building from its laser points, on the bundled extract of a house in
Brittany (`real-22186-dahouet-502`). For any other building, give `pipelines/smoke/v7-from-address.json` a place in a covered
country; it fetches the points with their scan angles and flight lines, which the steps below need:

```bash
./build/dioramap-processor batch --pipeline pipelines/smoke/v7-from-address.json \
  --input-json '{"lat":52.3343,"lon":5.0714,"radius_m":15}' --produce closed-roof-graph --output-dir out/
```

The steps, in execution order:

| # | Step | What it does |
|---|---|---|
| 1 | `v7-load-real-test-case` | Load a bundled LiDAR extract: positions, classes, scan angles, flight-strip ids and return numbers |
| 2 | `extract-buildings` | Collect the points within a buffer around each cadastre footprint, one record per building |
| 3 | `v7-round-parts` | Find cones and domes (round towers, turrets), and set their points aside until the closed shape is made |
| 4 | `build-building-kd-trees` | Build one k-d tree per building, shared by every later neighbourhood query |
| 5 | `v7-derive-thresholds` | Derive per-building thresholds from point density, so gates adapt to sparse or dense scans |
| 6 | `v7-tile-signals` | Per-point PCA features: normals, planarity, multi-scale curvature, plus Voronoi-area weights that compensate uneven density |
| 7 | `v7-beam-incidence` | Recover each laser beam's direction per flight strip from scan angles; beams that pass through mark "no roof here" |
| 8 | `v7-hemisphere-segment` | Cluster normals on an equal-area hemisphere, then split each orientation group into coplanar segments |
| 9 | `v7-normal-cascade-seed` | Turn the segments into seed planes, skipping ridge and valley transitions by curvature |
| 10 | `v7-density-voids-2` | Find point-density holes (LiDAR dropout, glass, dark roofing) and propose "ghost" plane seeds there |
| 11 | `v7-grow-refit-merge` | Iterate: grow planes, refit them per flight strip, merge coplanar neighbours, until stable |
| 12 | `v7-boundary-topology` | Build the roof graph skeleton: planes, ridges (hips, valleys, eaves) and ridge lines |
| 13 | `v7-roof-outlines` | Draw each roof's outline as whole straight sides around its points; the corners are where the sides meet. Only edges with something seen beyond them count, looked up along the laser beams |
| 14 | `v7-wall-detect` | Build the walls under the roof edges, placed where the LiDAR hit them, and add them to the roof graph |
| 15 | `v7-close-shape` | Join roofs, walls, floor and round parts into one closed shape, without gaps and without walls that cross |
| 16 | `v7-rooftop-objects` | Put a box around each chimney, air conditioning unit and the like, from the laser points above the finished roof |
| 17 | `v7-score-intrinsic` | Score the roof model without ground truth: completeness and point-to-plane residuals |
| 18 | `v7-score-intrinsic-postwall` | The same score over the full model with walls, showing what wall detection added |

The output is a **roof graph** (planes, ridges, corners, outline polygons;
[format](docs/plan/ROOF-GRAPH-FORMAT.md)) that the lab UI draws in 2D and 3D:

<p align="center"><img src="docs/assets/building-model.jpg" width="620"
   alt="Closed model of a real building in the lab UI: roofs in blue, walls in orange, chimneys as purple boxes, laser points around it"></p>
<p align="center"><sub>The bundled building in the lab: roofs (blue), walls (orange), rooftop objects (purple) and the
laser points of each roof plane. The small roofs at the front are not right yet: the scan has a bare place there.</sub></p>

**How good is it?** No survey gives the exact shape of real buildings, so changes are judged on synthetic houses, flown
over by a simulated laser scanner ([tests/roof-truth](tests/roof-truth/README.md)). On the 40 standard cases roofs score 99.7
and walls 99.5 out of 100; on random houses that no change was tuned on, 99.7 and 98.4. With 7.5 points per m² instead of 21
that falls to 97 and 90, and at 3 points per m² to 79 and 52. Real buildings are harder: old, dense blocks
with courtyards are the weakest.

[tools/lod2-benchmark](tools/lod2-benchmark/README.md) runs the same chain on the
[IGN/EuroSDR LoD2 benchmark](https://sites.google.com/view/lod2-building-benchmark) and writes its CityJSON files.

### Building models in the viewer

<p align="center"><img src="docs/assets/buildings-textured.jpg" width="820"
   alt="The same suburb twice: buildings as laser points, and buildings as closed models with the aerial photo on the roofs"></p>
<p align="center"><sub>The same scene with laser points (left) and with building models (right).</sub></p>

The pipeline `viewer-buildings.json` adds a model of each building to the scene, and the viewer draws it with the aerial photo on
its roofs, in place of the laser points. Off by default: `buildings: true` in the SDK. The points show first, and each
model takes over when it is ready. A building is computed once and found again by every scene that
contains it. The first visit to a place takes a minute or more, and a building without a good model stays as points
([design and limits](docs/plan/PLAN-BUILDING-MODELS.md)).

The rationale for every stage is in the research journal
([docs/journal/](docs/journal/)), and internal names are explained in
[docs/GLOSSARY.md](docs/GLOSSARY.md).

## Embedding the viewer

`apps/viewer-sdk` builds to a single script with three.js bundled in. It connects to a
`dioramap-processor serve` instance, runs `viewer-full` for the given place and renders
the result.

```bash
cd apps/viewer-sdk && npm ci && npm run build
# → dist/dioramap-viewer.umd.js, dist/dioramap-viewer.es.js, dist/dioramap-viewer.css
```

```html
<link rel="stylesheet" href="dioramap-viewer.css">
<div id="scene" style="width:100%; height:480px"></div>
<script src="dioramap-viewer.umd.js"></script>
<script>
  DioramapViewer.init({
    container: '#scene',
    backendUrl: 'ws://127.0.0.1:7801/',   // your dioramap-processor
    lat: 48.8530, lon: 2.3499, radius: 75,   // Notre-Dame de Paris
    buildings: false,                        // true: textured building models
    onReady: (viewer) => {
      viewer.setSunTime(new Date('2026-06-21T18:00:00Z'));
      // Let the user drop a 3D model (garden shed, pool, extension…) on the ground:
      viewer.startGhostPlace({ url: '/models/cabin-shed.glb' });   // any GLB you host
    },
  });
</script>
```

The handle also offers `addModel`, `removeModel`, `getModels`, `selectModel`,
`setGizmoMode` and `setModelTransform` to place, move and list models, which is how you
preview a project in its real surroundings. Three sample GLB models ship in
`apps/viewer-sdk/public/models/`. The data credits that the licences ask for
are shown by the viewer and follow the country of the scene. More: [apps/viewer-sdk](apps/viewer-sdk/README.md).

## The engine

Everything is a **step**: a small C function with declared inputs, outputs and
parameters, and a version number. A **pipeline** is a JSON list of steps; the loader
wires them into a DAG by artifact name.

- **Content-addressed cache.** Each output is keyed by a hash of its step version,
  parameters and input hashes. Re-running a pipeline only recomputes what changed;
  bumping one step's version invalidates exactly its downstream
  ([docs/HASH-MODEL.md](docs/HASH-MODEL.md)).
- **Two front ends, one runner.**
  - `dioramap-processor batch` runs a pipeline from the command line and writes
    artifacts to a directory.
  - `dioramap-processor serve` exposes the catalog over WebSocket: clients pick a
    pipeline, send inputs, subscribe to artifacts and receive them as they're
    produced.
- **Typed binary artifacts** (point clouds, rasters, roof graphs, meshes), each with a
  `.doc.json` describing its format, plus a JSON inspector.
- **Parallel.** Steps that don't depend on each other run at the same time, and a long step can use the idle
  cores, with the same result to the byte.
- **Ready for GPU steps.** The runner schedules CUDA steps one at a time on their own thread, with cache entries of
  their own (`-DDIORAMAP_CUDA=ON`). No processing step uses the GPU yet
  ([docs/plan/PLAN-CUDA.md](docs/plan/PLAN-CUDA.md)).
- **Built for correctness:** ASan/UBSan/TSan builds, libFuzzer targets, Frama-C,
  `-Werror`, over 70 CTest suites ([docs/quality/README.md](docs/quality/README.md)).

See [docs/UNIFIED-ARCHITECTURE.md](docs/UNIFIED-ARCHITECTURE.md) for the full design.

## The lab

The lab UI (`apps/lab-ui`) is the workbench used to develop every algorithm in this
repo. It connects to `dioramap-processor serve` and lets you:
- pick a pipeline, override parameters and run it;
- follow each step in the timeline, where cache hits show as `CACHED`;
- open any intermediate artifact as a 2D chart, a JSON inspector or a 3D layer.

<p align="center"><a href="docs/assets/lab-workbench.png"><img src="docs/assets/lab-workbench.png" width="720"
   alt="Lab UI running the v7 roof chain: run panel, step timeline, artifact list, 2D renders and 3D point cloud coloured by plane"></a></p>
<p align="center"><sub>The v7 roof chain on a real building. Left to right: run panel and
step timeline; the artifacts produced; 2D renders (normal-orientation grid, plane-offset
densities, seed-plane statistics); the 3D view, with points coloured by grown plane and
per-step layers.</sub></p>

<p align="center"><a href="docs/assets/lab-dag.png"><img src="docs/assets/lab-dag.png" width="720"
   alt="Lab UI DAG view of the v7 pipeline: step nodes with their input and output artifacts, wired left to right"></a></p>
<p align="center"><sub>The same pipeline as a DAG: each node is a step with its input and
output artifacts. Nodes are coloured as idle, loading, fresh or cached during a run.</sub></p>

## What's in the repo

| Part | What it is |
|---|---|
| **Engine** (`core/`) | `dioramap-processor`: a C11 step-graph runner with a content-addressed cache, a batch CLI and a WebSocket server |
| **Steps** (`steps/`) | the processing algorithms: country providers and data fetchers, COPC/LAZ reading, rasters, co-registration, classification, ground, shadows, and the `v7` roof reconstruction chain |
| **Pipelines** (`pipelines/smoke/`) | JSON graphs that wire steps together, from a single slice (`viewer-pointcloud.json`) to the full scene (`viewer-full.json`), the same with a model of each building (`viewer-buildings.json`), the roof chain (`v7.json`), and the roof chain from an address (`v7-from-address.json`) |
| **Lab UI** (`apps/lab-ui`) | the browser workbench: pick a pipeline, run it, inspect every artifact in 2D or 3D, browse the DAG and the run history |
| **Viewer SDK** (`apps/viewer-sdk`) | an embeddable 3D viewer for one place, with sun, shadows, compass and GLB model placement |
| **Location picker** (`apps/location-picker`) | a MapLibre address search and disc picker on each country's own basemaps |
| **Shared JS** (`apps/scene-base`, `apps/protocol`) | three.js scene composers and the WebSocket protocol client, used by the lab and the SDK |
| **Data** (`data/test-cases/`) | 44 LiDAR extracts of real buildings from IGN LiDAR HD. The two of `real-22186-dahouet` run offline with `v7.json`; the others have no scan angles or return numbers, which that chain needs |
| **Tools** (`tools/`) | gallery pictures, CityJSON files for the LoD2 benchmark, search over the docs |
| **Docs** ([`docs/`](docs/README.md)) | gallery, architecture, hash model, plans, quality, glossary, and a research journal of over 200 entries |

## Repository layout

```
core/        engine: runner, content-addressed store, pipeline loader, WebSocket server
steps/       processing steps (v7 roof reconstruction, providers, copc, registration, shadow, …)
pipelines/   pipeline definitions (JSON)
apps/        lab-ui, viewer-sdk, scene-base, protocol, location-picker (JS, Vite)
data/        real-building LiDAR test cases (IGN LiDAR HD extracts)
tests/       baselines, fixtures, roof shape check on synthetic houses (roof-truth/)
tools/       gallery/, CityJSON files for the IGN LoD2 benchmark (lod2-benchmark/), search over the docs (rag/)
scripts/     third-party fetch, CI tiers, Frama-C harnesses
docs/        gallery, architecture, plans, quality, research journal, glossary
```

New to the codebase? Start with [docs/GLOSSARY.md](docs/GLOSSARY.md). Internal names
like *v7*, *GRM*, *bp2* or *WSD* are explained there.

## Roadmap

- More countries and German states ([what is open where](docs/plan/PLAN-PROVIDERS.md#12-after-the-netherlands-the-archive-germany-and-what-blocks-others))
- Better building models on old, dense blocks and on sparse surveys
- Processing steps on the GPU ([docs/plan/PLAN-CUDA.md](docs/plan/PLAN-CUDA.md))
- Export of reconstructed buildings from any address (CityJSON, glTF)

## Contributing

Issues and pull requests are welcome. See [CONTRIBUTING.md](CONTRIBUTING.md); commits
are signed off under the DCO.

## Licence

Code: **[Apache License 2.0](LICENSE)**, © 2026 Antoine Durand. See [NOTICE](NOTICE)
for third-party components.
Data: IGN LiDAR HD, BD ORTHO, BD TOPO and cadastre extracts, © IGN, under
[Licence Ouverte 2.0](DATA-LICENSE.md). Scenes built at run time, and the gallery pictures, use the open data of the
country they are in, credited in each picture; see the same file.

## Citation

If you use Dioramap Lab in research, please cite it via [CITATION.cff](CITATION.cff)
(GitHub's "Cite this repository" button) or its DOI:
[10.5281/zenodo.24443302](https://doi.org/10.5281/zenodo.24443302). That DOI always
resolves to the latest version; each release also has its own.

---

### 🇫🇷 En bref

**Dioramap Lab** produit des **scènes 3D de lieux réels**, intégrables dans n'importe quelle page web, et des
**modèles 3D de bâtiments (LoD2)** à partir de LiDAR aérien ouvert : LiDAR HD de l'IGN en France, et les données
équivalentes aux Pays-Bas, en Belgique (Flandre et Bruxelles), en Allemagne (six Länder), en Suisse et au Liechtenstein, en Estonie et aux États-Unis. Il recale
ortho, cadastre et LiDAR, supprime les ombres de la photo aérienne, et permet de poser des modèles 3D (abri, piscine,
extension) dans la scène. Pour un bâtiment, il trouve les pans de toiture, trace leurs contours, construit les murs et ferme
le volume. Le moteur est écrit en C et le code est publié sous licence Apache 2.0.
[Galerie par pays](docs/gallery/README.md).
