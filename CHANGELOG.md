# Changelog

## Unreleased

- **First step on a GPU**: a build with `DIORAMAP_CUDA` computes point normals on the graphics card, 9 times faster than 4
  threads on an RTX 3060 (0.1 s for 959,000 points). Other builds are unchanged. `normals-bench` compares both.
- **Roof outlines follow the laser beams** (`v7-roof-outlines` v4): what was seen under a roof counts where its beam came
  down, so a roof scanned from one side no longer runs into the shadow of its walls. Trees over a roof no longer cut
  into it, and all points of a roof stay inside its outline. On 231 new synthetic houses of ten hard kinds walls go from 92.2 to
  95.5 and roofs from 97.7 to 98.1; with trees over the edges walls go from 90 to 95, at 3 points per m2 from 77 to 83.
- **LoD2 benchmark files closer to the LiDAR**: planes of the pipeline were read at a wrong height and never used, two
  roofs could share a cell so that a gable lost a side, and the strip along the eaves could take a roof from
  elsewhere. Buildings above 140,000 points now run in tiles, and a plain roof replaces found roofs that are far
  from the points. With the new outlines, heights on 60 new synthetic houses are off by 0.35 cm, not 2.7. The four areas take
  about an hour and a half instead of five.
- **Cars, hedges and canopies are no roofs** (`v7-boundary-topology` v7): a plane counts as a roof only when a room fits
  under it. It is at least 1.8 m above the ground, and no narrow strip in front of a wall. On 160 new synthetic
  houses with such things beside them false roofs go from 106 to 8, and roofs from 98.1 to 99.4. Other houses stay the
  same. New: `bench.py --clutter`, and the plane type `other` in the roof graph.
- **Two roofs on one plane** (`v7-roof-outlines` v5): a slope that a cross wing cuts in two, or two flat roofs at one
  height, now give two roofs. Before, only the larger one was drawn. Walls of synthetic houses with a cross wing go from
  98.6 to 99.8, and ten real buildings get better. A roof beside a bare place could also get no outline at all,
  because the search ran in circles. New: `bench.py --cross`.
- **A hedge is no wall** (`v7-wall-detect` v9): a hedge or a car under the eaves could be taken for the wall behind it. A
  line of points now counts as a wall only if the view does not go on beside it. On 144 new synthetic houses with such
  things beside them walls go from 96.4 to 96.9. Other houses stay the same. New: `bench.py --windows`, walls with windows
  that the laser goes through.
- **Fewer short sides on roofs** (`v7-close-shape` v12): a corner has to be worth more to stay. On 68 real buildings sides
  under 1 m go from 616 to 521. Synthetic houses keep their scores.
- **One bad roof edge no longer moves all walls** (`v7-wall-detect` v8): where the laser hit no wall, a quarter of the
  eaves has to agree on how deep they are. On 60 synthetic hip houses with bare places walls go from 92.5 to 95.6.
- **No building without walls** (`v7-close-shape` v11): a steep roof near the ground was run on into the ground, and the
  floor of the whole building was lowered to pass under it. The viewer then left out its walls.
- **Small slopes get a plane of their own** (`v7-grow-refit-merge` v16): a flat patch of points counts as a roof when
  its points show its slope to within 2 degrees, no longer from a fixed size on. On new synthetic houses with bare places
  walls go from 93.9 to 94.2, other houses stay the same.
- **Canada: cities of the west**: Vancouver with Burnaby (`ca-vancouver`), Chilliwack, Edmonton, Red Deer and Winnipeg. Laser
  surveys of 2016 to 2024, photos of the cities of 7.5 to 10 cm. The photos have no infrared. Not in the location picker yet.
- New shared driver: photos in PMTiles archives, of which only the tiles of the scene are read. The engine now needs `libwebp`.
- A survey can go on where another one ends (`goes_on`): a scene on the line between them takes the points of both.
- **Poland** (`pl-gugik`): laser points of 2019 to 2023 for the west, the south and the towns, 18 to 100 per m², photos of 10 cm and finer,
  buildings and parcels of the land register. Not in the location picker yet.
- **Spain**: building outlines and parcels of the cadastre, except in Navarra.
- **Spain** (`es-pnoa-29`, `es-pnoa-30`, `es-pnoa-31`, `es-navarra`, `es-canarias`), without the Basque Country: laser points of the national
  plan PNOA from the Open LiDAR Data archive, 8 to 10 per m² in Aragon and the east of Extremadura, about 5 in the Canary Islands,
  10 to 70 in Navarra, 0.5 to 4 elsewhere; photos of 15 to 25 cm. In the location picker as `'es'`.
- **Canada: New Brunswick** (`ca-nb`), the whole province: laser surveys of 2015 to 2025, photos, 1 m terrain model, building
  outlines and parcels of GeoNB; roofs too. The photos have no infrared. Not in the location picker yet.
- New shared drivers: laser files listed by an ArcGIS service, and photos from an ArcGIS map service.
- **Canada: Quebec** (`ca-qc-17` to `ca-qc-21`): Québec City, Lévis, Saguenay, Gatineau and other places with a laser survey in
  the national archive, regional photos of 10 to 20 cm. The photos have no infrared, so their greenness stands in for it.
  Montréal has no sharp free photos and is not covered. Not in the location picker yet.
- New shared driver for photos from a WMS with a layer for each survey: it asks for one layer at a time, and the next one
  fills in what the first does not show.
- **Canada: Ontario** (`ca-on-15` to `ca-on-18`): 1 km laser tiles of the national archive, photos of the province (16 to
  20 cm, with near infrared), terrain from the laser points. There are no building outlines or parcels, so
  `viewer-buildings` makes its models from laser points marked as buildings, where the survey has them. Not in the location picker yet.
- New shared drivers: tiles found by their name in a public S3 bucket, and photos in four bands from an ArcGIS image service.
- The border of the United States follows the Rainy River more closely near Fort Frances.
- **New Zealand** (`nz-linz`), almost all of it: the laser surveys of the regional councils, photos of 5 to 40 cm with near
  infrared, the national 1 m terrain, LINZ building outlines and parcels; roofs too. Not in the location picker yet: the official
  background map needs a key.
- New shared reader for very large GeoTIFF files that can be read in pieces (`cog.c`): it downloads the parts that show the
  scene, a few MB, instead of files of 170 MB to several GB.
- The search for the sun of the photos looks at the summer of the southern hemisphere there (`find-best-sun-time` v2). Results
  north of the equator are the same.
- **Roofs go on over places where the laser saw nothing** (`v7-roof-outlines` v2): small wings that lost most of
  their points kept only the part with points, or no roof at all. A roof now ends where the laser saw something
  else, not where its points stop. The shadow of a wall does not count as such a place. On new synthetic houses with
  bare places walls go from 84 to 92 and roofs from 94.7 to 96.5, other houses stay about the same.
- **Roof models compute about four times faster**, with the same result to the byte: 32 buildings of the LoD2 contest take
  42 s instead of 173, and a block in Caen 1.2 s instead of 3.4 (4 cores, downloads not counted). Closing a very
  large building takes 40 s instead of five minutes when idle cores can help.
- **Roofs end at the ridge, also where the laser saw nothing** (`v7-close-shape` v10): a slope beside a bare
  place could run past the ridge or hip, over the other slope, and corners nearby went missing. Each roof
  now keeps to the side of the ridge its laser points are on, and the edge of a bare place gets no wall when another
  roof goes on behind it. On new synthetic houses with bare places walls go from 82 to 85, other houses stay the same.
- **Roof outlines are drawn as whole sides** (new step `v7-roof-outlines`): corners are where two sides
  meet, and are no longer searched for one by one. It takes the place of `v7-boundary-signals`,
  `-corners`, `-polygons-2`, `-regularize` and `-classify` in the bundled pipelines; a pipeline of your
  own that uses `v7-wall-detect` (v6) needs it too. Outer corners are no longer cut off and wings keep
  their width: on 240 new synthetic houses walls go from 97.6 to 98.6, on 49 houses in rows from 95 to
  99.8, and on scans with 7.5 points per m2 from 80 to 90. This part takes 0.3 s instead of 18 s on a
  dense old block.
- **A step can use the processor's idle cores**: finding the sun, normals and reading COPC laser files do, with the
  same result to the byte. A 150 m scene of Paris computes in 2.0 s instead of 4.6 on 4 cores, downloads not
  counted. Other steps and scenes come first, so four scenes at once take as long as before.
- **Viewer scenes compute about three times faster**, with the same result to the byte: finding the sun in a
  150 m scene of Paris takes 1.9 s instead of 16, normals 2.9 s instead of 5.5 and the fit of the cadastre 0.07 s
  instead of 0.7 (one core each, downloads not counted). Existing caches stay valid.
- **The processor is ready to schedule GPU steps**: a step marked as GPU runs alone on the card, on a thread
  of its own, and its results are kept apart from those of a CPU build in the cache. No step uses the
  GPU yet, and existing caches stay valid. CI checks that the CUDA build compiles (`-DDIORAMAP_CUDA=ON`, RTX 30 series and later).
- **Buildings as textured models** (new pipeline `viewer-buildings`, new step `model-buildings`): the
  scene of `viewer-full` plus a closed model of each building, which the viewer
  draws with the aerial photo in place of the laser points (`buildings: true`, off by default). Each building is
  cached by its own laser points, so scenes that overlap share the work, with or without a cadastre.
  Each building is sent when it is ready, nearest to the middle first. A step can run other steps of its own
  (`step_run_nested`) and show pieces of its output early (`step_send_preview`). See `docs/plan/PLAN-BUILDING-MODELS.md`.
- **The same building always gets the same model** (`v7-boundary-regularize` v21): its random moves
  no longer depend on what else the processor computes. A building computed alone stays the same to the byte.
- **Very large buildings no longer stop the processor** (`v7-boundary-regularize`): a building that
  needed more than 64 new corners aborted the whole program. The room now grows with the number of
  roofs. Closing such a building (`v7-close-shape`) takes minutes instead of tens of minutes, with the
  same result.
- **Old, dense blocks no longer take minutes** (`v7-boundary-regularize`): the clean-up of the outlines
  skips work that cannot change its answer, and gives the same result to the byte. A block in Roeselare
  goes from 53 to 10 seconds.
- **Houses in a row no longer run over their neighbours** (`extract-buildings` v6): a laser point
  outside a footprint goes to the nearest building only. On 48 new synthetic houses in rows, roofs go
  from 52 to 97 and walls from 34 to 90. The wall that two houses share has no overhang
  (`v7-wall-detect` v5), which brings walls to 94. The roof shape check has two rows of houses, and
  `--random N --rows` makes more.
- **Large roofs with too few known corners keep their outline** (`v7-boundary-polygons-2` v7): when
  the outline covers less than half of a roof's points, it is taken from the contour of the points, if the points fill it.
  The middle house of a terraced row in Berlin gets its roof. Synthetic houses keep their scores.
- **Buildings in Berlin get their roofs** (`de-be`, revision 2): the survey marks buildings as high
  vegetation, which the roof pipeline drops. These points are now unclassified.
- **Round towers and domes** (new step `v7-round-parts`): cones and domes are found before the
  flat roofs, and the closed shape gets them back as 12 to 24 regular flat sides
  (`v7-close-shape` v7). Buildings without one stay the same to the byte. On untuned synthetic
  buildings with a cone or dome, roofs go from 92.9 to 99.5 and walls from 76.6 to 98.6.
  `extract-buildings` now writes `extracted-buildings`, and `v7-round-parts` turns it into
  `per-building-records`: a pipeline of your own that uses the v7 steps needs the new step after
  `extract-buildings`. The roof shape check has four more houses.
- **Roof sides that a larger roof crosses are found** (`v7-grow-refit-merge` v14): such a side got
  no plane of its own, and the corners and walls around it went wrong, mostly on small hipped
  wings. On 80 new random synthetic houses roofs go from 98.4 to 98.9 and walls from 93.8 to 94.8.
- **Chimneys and other rooftop objects** (new step `v7-rooftop-objects`, artifact `rooftop-objects`):
  laser points above the finished roof are grouped, and each group gets a box, purple in the lab
  UI. Branches and pieces of roof that the model missed are told apart and kept in layers of their
  own. On 48 synthetic houses it was not tuned on, it finds 155 of 159 objects, with 4 false boxes
  (`tests/roof-truth/rooftop.py`).
- **Small tall buildings no longer vanish** (`v7-close-shape` v6): a flat roof on tall walls could
  be dropped from the closed building shape, alone or as part of a larger house. The roof shape
  check has two houses for this.
- **Fewer lost roofs in the closed building shape** (`v7-close-shape` v5): the laser points now
  decide which roof goes where, and the outlines only where an edge can run. On 80 new random
  synthetic houses roofs go from 98.0 to 98.5 and walls from 94.9 to 95.6.
- **Harder houses in the roof shape check**: four with wings at several heights or a round tower,
  and `--random N --wings` makes more. They show what the first 27 hid: round towers and the
  corners of small hipped wings are still wrong.
- **No more slits in the closed building shape** (`v7-close-shape` v4): a wall narrower than 5 cm
  could end up as a line without surface, and left an edge open from the floor to the roof. It
  happened on 2 of 36 random synthetic houses.
- **Straight roof edges** (`v7-close-shape` v3): the small steps and notches that building the
  closed shape put back into the cleaned outlines are gone. The roof shape check now counts
  them as `jags`: 101 before on its 26 houses, 19 now, with the same scores. New house
  `eave-dormer`, and its pictures are drawn finer.
- **CityJSON files for the IGN/EuroSDR LoD2 benchmark** ([tools/lod2-benchmark](tools/lod2-benchmark/README.md)):
  runs the roof pipeline on every footprint of the four areas and writes closed LoD2 buildings
  that fill the footprint exactly. It also makes areas of synthetic houses with their exact
  answer, to try the benchmark's own scorer. Every file is checked after it is written (official
  schema, closed and flat shapes, footprints), and CI does this on synthetic houses. Chimneys and
  dormers are left out, as the benchmark defines LoD2, and very large halls are run in tiles.
- **Roofs with bare patches in the scan** (`v7-close-shape` v2): an empty spot between two roof
  outlines is filled when the laser saw nothing below it, instead of being walled off. Real
  gaps, where the ground was seen, stay open. The roof shape check has two houses for this, and
  `--random N --patchy` makes more.
- **Missing roof sides found again**: a steep mansard side is no longer mixed with the wall on
  the opposite side of the house (`v7-hemisphere-segment` v4), an outline that crosses itself
  is untangled instead of dropped (`v7-boundary-polygons-2` v6), and a wall the LiDAR did not
  hit is no longer pushed in next to a hip (`v7-wall-detect` v4). On the 24 synthetic houses
  roofs score 99.7 (98.9 before) and walls 99.1 (95.9 before).
- **Closed building shape (`v7-close-shape`, artifact `closed-roof-graph`)**: roofs, walls
  and floor now form one watertight solid with shared corners, and walls no longer cut
  through each other. Overhangs are kept as separate faces. The roof graph format gains the
  section `POLYGON_HOLES` (0x13) and the plane flag `overhang` (0x0020). The lab UI draws
  the solid faces. The roof shape check now scores this artifact, and also measures open
  edges, crossing surfaces and volume.
- **Roof shape check** ([tests/roof-truth](tests/roof-truth/README.md)): scores roofs and
  walls against 24 synthetic houses whose exact shape is known, with side by side images.
- **Walls (`v7-wall-detect` v3) are now built from the roof outlines**: placed where the
  LiDAR hit them behind the eave, ending where the walls meet, and standing on the ground or on
  the lower roof below. Wall score on the synthetic houses: 29 before, 96 now. New option
  `defaultOverhangM`; `searchWidthM`, `searchLengthBufferM`, `minBeamDownness`,
  `yTopBufferM` and `upAxis` are gone and ignored. `v7.json` now sets `skipWallPlanes`.
- **Roof reconstruction (`v7.json`): the ground is no longer treated as a building
  surface.** Eaves above terrain are tagged as eaves instead of overhangs, no wall is
  extruded around the terrain, and the outline clean-up is faster on buildings with
  terrain around them. New options `skipGroundPlanes`, `skipWallPlanes` (off)
  on `v7-boundary-regularize` and `ignoreGroundPlanes` on `v7-boundary-classify`.
- **The Netherlands is the second country.** Scenes and roof modelling work from any Dutch
  address, with AHN point clouds, PDOK photos and terrain, BAG buildings and cadastral
  parcels. The country is chosen from the location.
- **Country provider layer** ([docs/plan/PLAN-PROVIDERS.md](docs/plan/PLAN-PROVIDERS.md)): one
  descriptor per country over shared protocol drivers. French scenes and caches are
  unchanged. `--providers` / `DIORAMAP_PROVIDERS` limits the countries served.
- **Roof reconstruction from an address** (`v7-from-address.json`), with scan angles, flight
  lines and return numbers read from the tiles (new step `laz-extract-attributes`).
- **Credits per scene** (`scene-credits` artifact). Viewer SDK versions older than this
  release show IGN credits on Dutch scenes: serve those pages with `--providers fr-ign`.
- Location picker: `countries` option, default `['fr']`.
- New build dependency: libtiff.
- **Berlin is the first place covered in Germany** (`de-be`), where every state publishes its own
  data: 2025 point cloud from the Open LiDAR Data archive, 2025 true orthophotos, terrain, ALKIS
  buildings and parcels. Scenes, roof modelling and the location picker (`'de'`) work there.
- New shared drivers for the next countries: the tile index of the Open LiDAR Data archive (COPC
  copies of many national surveys) and terrain published as zipped text tiles. A provider can name
  the class of its noise points, which are then left out of the scene.
- **Flanders and Brussels are covered** (`be-vlg`, `be-bru`): the 2013-2015 survey (20 to 60 points
  per m²), from which the terrain is computed too, photos of 2015, and the buildings and parcels of
  each region (GRB, UrbIS). The location picker has them as `'be'`; Brussels has no street map there.
- A provider can say that its colour and infrared photos are toned differently (`red_channel`): the
  vegetation index then reads both bands from the infrared photo. Other countries are unchanged.
- **Saxony is the second German state** (`de-sn`): the 2015-2023 survey (4 to 24 points per m²
  where measured), 20 cm photos, ALKIS buildings and parcels. The picker's `'de'` now stands for Berlin and
  Saxony; `'de-be'` and `'de-sn'` select one.
- **Estonia is covered** (`ee-maa`): surveys of 2020-2023 (about 27 points per m² in towns, 3 in
  the country), photos of the Land and Spatial Development Board, ETAK buildings, cadastral units.
  The location picker has it as `'ee'`.
- **Saarland is the third German state** (`de-sl`): the 2025 survey, thinned by the state to
  4 points per m², photos of 2026, ALKIS buildings and parcels. The picker's `'de'` includes it.
- **Brandenburg is the fourth German state** (`de-bb`), where the state has published its laser
  survey: about 40% of its area so far, Potsdam, Cottbus and Frankfurt (Oder) included. Elsewhere a scene
  fails with `NO_DATA`. About 17 points per m², 20 cm photos, terrain model, ALKIS buildings and
  parcels. The picker's `'de'` includes it.
- **Bavaria is the fifth German state** (`de-by`), and the largest: about 20 points per m² with buildings marked, 20 cm
  photos, terrain model and building outlines, but no parcels, which the state publishes as a picture only.
  The picker's `'de'` includes it. A first scene downloads much: the laser file of the
  square kilometre (0.1 to 0.9 GB) and the building outlines of the district (up to 170 MB, kept for the next ones).
- **Gallery by country** ([docs/gallery](docs/gallery/README.md)): real places in every covered country, with pictures taken from
  the viewer. One list of places makes the pages and the pictures (`tools/gallery`), so a new country is one entry. The README is
  rewritten around what the engine does today, `docs/README.md` lists the documents, and the location picker has a page of
  its own.
- **Rhineland-Palatinate is the sixth German state** (`de-rp`): its survey tells ground from the rest, with 10 to 30
  points per m²; 20 cm photos, terrain model and building outlines, but no parcels. The picker's `'de'` includes it.
- New shared driver for photos published as large JPEG 2000 files: it reads the pieces of 3 MB that
  show the scene instead of the 220 MB file. New build dependency: OpenJPEG (`libopenjp2-7-dev`).
- Terrain tiles can also be GeoTIFF files, and tiles can have the year of the survey in their name.
- **Switzerland** and Liechtenstein (`ch-swisstopo`): swisstopo's survey, 10 cm photos, terrain model, building outlines and
  parcels; roofs too. Picker entry `'ch'`. The first scene downloads the building outlines of half the country (about 400 MB, kept for the next ones).
- Countries that publish no infrared photos can use the greenness of the colour ones to find leaves and grass (`driver_greenness`).
- Laser files can also be plain or zipped LAS, and building outlines one file inside a zip archive of several GB,
  of which only that file is downloaded.
- New shared driver for polygons published as whole shapefiles, one per district.
- **Empty scenes on some French coasts** (Étretat, Nice, Saint-Malo, Bastia) are fixed: at the shore the terrain service blends its
  no-data value with real heights, which put the scene up to 50 km underground.
- Terrain files that write -9999 for "no height" no longer pull the ground down at the edge of lakes
  and borders.
- New shared driver for plain LAZ files on a regular grid, zipped or not. Such a file has no index: a
  first scene downloads it whole, up to 140 MB, and the next ones around it find it in the cache.
- **The United States are covered** (`us-3dep-10` to `us-3dep-19`, one per UTM zone; `us` in
  `--providers` for all), without Alaska and Hawaii, where a USGS 3DEP survey is published. Photos
  come from NAIP (0.6 m), buildings from USA Structures; there is no national map of parcels. The
  location picker has it as `'us'`.
- **Scenes appear sooner, in every country**: the search for the sun position, which took about half
  of the time of a first scene, skips work that cannot change its answer. It is 2 to 6 times faster,
  with the same result to the byte.
- The search for the sun position works at American hours. In Europe nothing changes.
- New shared drivers: Entwine Point Tiles (surveys as an octree of small LAZ files), photos from a
  STAC catalogue, buildings from an ArcGIS feature service. Plain LAZ files can now be read and
  projected.
- Berlin and Estonia also leave out class 18, high noise, where a survey marks it.
- **Terrain from the point cloud**, for places without a terrain service: the engine averages the
  ground points, and reads the tiles only as deep as that needs.
- Buildings and parcels can come from services that only write GML.

## 0.2.0 (2026-11-25)

Processor 0.3.0, viewer SDK and location picker 0.10.0.

- **Failure reports end to end** ([docs/ERRORS.md](docs/ERRORS.md)). A failed
  run ends with a `RUN_FAILED` message naming the code (`NO_DATA`,
  `UPSTREAM_HTTP`, …), the step, the upstream URL / HTTP status / response
  excerpt, the input and the processor version. The viewer SDK shows an error
  card with the technical details and a "Report on GitHub" button that
  pre-fills a [run-failure issue](.github/ISSUE_TEMPLATE/run-failure.yml).
- **Tile discovery follows IGN's new LiDAR HD WFS layer**
  (`IGNF_LIDAR-HD_METADONNEE:metadata`).
- An IGN tile index that lists no tile yet is no longer cached, so a retry
  picks up newly published tiles.
- Location picker shows geocoder failures instead of an empty list.
- **Extension seams for hosted deployments** ([docs/EXTENSIONS.md](docs/EXTENSIONS.md)):
  a processor extension linked with `-DDIORAMAP_EXTENSION_DIR` can authenticate
  connections (credential + Origin), restrict them to public artifacts
  (`FORBIDDEN_ARTIFACT` otherwise) and receive a report for every finished
  run, successful or not. The viewer SDK takes `auth: { param, value }` and
  `plugins`, and now forwards `locale`, `issueRepo` and `reportIssues`.

## 0.1.0 (2026-11-22, research release)

First public release of the Dioramap Lab engine, steps, pipelines and browser apps.
Development history before this release is not included in the public repository.
