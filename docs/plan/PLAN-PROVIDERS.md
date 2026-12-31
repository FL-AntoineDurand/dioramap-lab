# PLAN-PROVIDERS.md: LiDAR coverage beyond France

**Status:** France, the Netherlands (2026-12-28), Berlin, Flanders with Brussels, Saxony, Saarland, and Estonia (2026-12-29), and the United States, Brandenburg, Bavaria, Rhineland-Palatinate, Switzerland, New Zealand, and Ontario, Quebec, New Brunswick and six cities of the west in Canada (2026-12-30), Spain, Poland and North Rhine-Westphalia (2026-12-31) implemented.
Milestones in §9.

**Goal:** one engine that builds a scene from the national open data of many
countries. IGN (France) is the first *provider* and keeps its exact behaviour. The
Netherlands (AHN) is the second, then come regions: Berlin, Flanders, Saxony, Saarland, Estonia, Brandenburg, Bavaria, Rhineland-Palatinate, Switzerland, Spain and Poland. The United States are the first country outside Europe, New Zealand the first south of the equator. Canada comes province by province: Ontario, Quebec, New Brunswick, then the cities of the west that publish their photos.

**Scope:** data acquisition only. The viewer pipeline and the `v7` roof chain share the
acquisition steps, so a country added here is available to both.

## 1. Decisions

1. **A provider is a constant C descriptor, almost entirely data.** It is not a runtime
   plugin and not a separate pipeline per country.
2. **Protocols are separate from countries.** The code that talks to a WMS, WCS, WFS or
   OGC API lives in shared *drivers*. A country is a list of sources, each naming a
   driver.
3. **`canonicalize-location` picks the provider.** Every later step reads the choice
   from `canonical-location`. Steps never name a country.
4. **French artifacts stay byte-identical,** so every cached French scene stays valid.
5. **Each scene is computed in the provider's native projected CRS, in metres.** Points
   are never reprojected, except where a survey is only published in Web Mercator (the United States).
   Elsewhere only the scene centre goes through PROJ.
6. **A provider may lack buildings or parcels.** The layer is then an empty collection
   and the run succeeds. An optional infrared photo is not supported yet.
7. **Credits follow the provider of the scene,** not the pipeline file.

## 2. Layout

| Where | What |
|---|---|
| `steps/providers/provider.h` | the descriptor, and what each source must return |
| `steps/providers/fr-ign.c`, `nl-ahn.c`, `de-be.c`, `de-bb.c`, `de-sn.c`, `de-sl.c`, `de-by.c`, `de-rp.c`, `de-nw.c`, `ch-swisstopo.c`, `be-vlg.c` (both Belgian regions), `ee-maa.c`, `us-3dep.c` (ten UTM zones), `nz-linz.c` | one descriptor per country, or per state where states publish the data |
| `steps/providers/registry.c` | the list of countries, selection, `canonical-location` reader |
| `steps/providers/drivers-raster.c` | WMS JPEG, WMS BIL float32, WCS GeoTIFF |
| `steps/providers/drivers-vector.c`, `gml.c` | WFS GeoJSON, WFS GML, OGC API Features |
| `steps/providers/drivers-tiles.c` | LiDAR tile index: WFS, whole GeoJSON files, the shapefiles of the Open LiDAR Data archive (§12), or the tables of OpenTopography |
| `steps/providers/lidar-ground.c` | terrain from the ground points of the LiDAR tiles |
| `steps/providers/copc-range.c` | partial reads of a remote COPC file |
| `steps/providers/ept.c` | surveys published as Entwine Point Tiles, and the choice among them |
| `steps/providers/stac-sheets.c` | point clouds listed by a STAC catalogue, one item per sheet and survey |
| `steps/providers/greenness.c` | a stand-in for infrared photos, made from the colour ones |
| `steps/providers/laz-grid.c` | plain LAZ files on a regular grid of tiles, zipped or not: found by their address, downloaded whole |
| `steps/providers/shapefile.c` | polygons published as zipped shapefiles, one per district, or one file of a larger archive |
| `steps/providers/whole-file.c` | download of a large file over four connections, unpacked and kept in the store |
| `steps/providers/stac-image.c` | photos from a STAC catalogue, joined where a scene lies on several sheets |
| `steps/providers/jp2-tiles.c` | photos published as large JPEG 2000 files, read in part |
| `steps/providers/cog.c`, `cog-sheets.c` | photos and terrain published as large tiled GeoTIFF files, read in part, survey after survey |
| `steps/providers/xyz-tiles.c` | terrain published as tiles: zipped text (`x y z` per line) or GeoTIFF |
| `steps/providers/raster.c` | GeoTIFF decoding, no-data normalisation, hole filling |
| `steps/providers/upstream.c` | shared HTTP client, failure on unexpected bodies |
| `core/src/coords/` | WGS84 to and from any EPSG code |
| `core/src/lazperf/sparse_copc.cpp` | partial COPC reads (§6) |
| `core/src/lazperf/points.cpp` | points of plain LAS and LAZ files, projected, in one container |
| `apps/location-picker/src/countries.js` | basemaps and address search per country |

The steps kept their names, parameters and outputs.

### Adding a country

1. Check that the point cloud is COPC and that RGB and colour-infrared photos
   are available in one projected CRS in metres. Buildings and parcels are optional, and
   so is terrain: `driver_lidar_ground` computes it from the point cloud.
   Plain LAZ on a regular grid of tiles works too (`driver_laz_grid`), more slowly, and so does LAS.
   Without infrared photos, `driver_greenness` may do: measure first, on two or more photo years, how many of
   the survey's tree and roof points it calls green, and set `leaf_green` from that. It worked in Switzerland, and
   failed on trials in Delft, Saarbrücken and Mainz.
2. Write `steps/providers/<cc>-<survey>.c`: EPSG code, outline, sources, class map,
   credits. Add it to `registry.c`, after its neighbours, and to `core/CMakeLists.txt`.
   Look first in the Open LiDAR Data archive (§12): a COPC copy may exist.
3. If a service speaks a protocol no driver covers, add a driver, not a special case.
4. Extend `core/tests/providers_test.c` (selection inside, outside and at the border).
5. Add the country to the picker's `countries.js` and to `DATA-LICENSE.md`.
6. Look at a city centre, a suburb, a farm, a coast and a high-rise in a browser, and run
   `v7-from-address.json` on a few buildings.

## 3. Selection and scene location

1. An explicit `"provider"` in the run input wins.
2. Otherwise the provider whose outline contains the point. France is a rectangle that
   overlaps its neighbours, so it is tried last.
3. Otherwise the run fails with `NO_DATA`, naming the available countries.

`serve` and `batch` take `--providers fr-ign,nl-ahn` (or `DIORAMAP_PROVIDERS`). The
default is all of them. The choice never depends on that list: a place in a disabled
country fails with `NO_DATA` and is not handed to another country. A scene uses one
provider even when its disc crosses a border.

For IGN the bytes of `canonical-location` do not change. For any other provider:

```json
{"lat":52.37,"lon":4.89,"radius_m":75,
 "center_l93_x":121690.0,"center_l93_y":487510.0,
 "bbox_l93":[121615.0,487435.0,121765.0,487585.0],"cell_size_m":20,
 "provider":"nl-ahn","provider_rev":1,"epsg":28992,
 "center":[121690.0,487510.0],"bbox":[121615.0,487435.0,121765.0,487585.0]}
```

(Values are illustrative.) The `_l93` suffix dates from the France-only engine and now
means "scene CRS". Existing readers therefore work unchanged. Renaming the fields can
wait for a major version.

### Cache effects

A step's identity covers its version, parameters and input hashes
([HASH-MODEL.md](../HASH-MODEL.md)). Provider id and revision are inside
`canonical-location`, so they reach every step that reads it. Changing a Dutch source means
bumping `rev` in its descriptor, which recomputes Dutch scenes and nothing else. Bumping
a shared step's version would recompute France too.

## 4. Credits

AHN5, AHN6 and the Dutch aerial photos are CC BY 4.0, so correct credit is a licence
condition. The public artifact `scene-credits` lists the credits of the scene's provider,
and the viewer SDK shows it. Without that artifact the SDK falls back to the catalog's
`attributions`.

**An SDK version released before `scene-credits` shows IGN credits on a Dutch scene.**
An operator whose pages embed older SDK versions should run with
`--providers fr-ign` until they are upgraded.

## 5. Behaviour that breaks silently abroad

These produce, or would produce, a plausible but wrong scene, with no error.

- **Shadow removal in the Americas and Asia (done, but for the south).** The sun search covers
  09:00–17:30 UTC. In California that is roughly 01:00–10:00 local time. More than 30° from
  Greenwich the window now moves with the solar noon. The March–October range still excludes the
  southern summer.
- **Overlap classes (done).** American surveys of about 2013 to 2015 give the points of overlapping
  flight lines classes 17 and 18, which today mean bridge and high noise. When class 18 lies on the
  ground, both are recoded.
- **No-data in elevation (done).** Cells without data hold `-99999`, and drivers normalise to it.
  At a shore the IGN service blends it with the heights next to it: `elevation_is_known` leaves
  these cells out (seen in Étretat, Nice, Saint-Malo and Bastia). The Dutch
  service marks no-data with the float maximum (3.4e38), which would have put the
  scene origin at an absurd height.
- **Terrain holes (done).** The Dutch terrain model is empty under buildings and water: 57% of
  the cells in a 150 m square in the centre of Delft, 25% in a 1.2 km square. A source
  with `fill_holes` gets them interpolated from the surrounding ground.
- **Class codes (done).** Ground is class 2 everywhere we looked, but the rest varies: the
  Netherlands uses 26 for bridges and similar structures, and Wallonia uses 1 for
  above-ground points. Each descriptor has a class map to ASPRS, applied on
  extraction.
- **Noise points (done).** Berlin keeps noise as class 7, up to 70 m above and 120 m below
  the ground; other surveys remove it. `noise_class` leaves it out at extraction.
- **Buildings listed twice (done).** ALKIS lists parts of a building beside the building, and
  underground structures. `drop` rules filter features by property value.
- **Reduced copies of a terrain model (avoided).** Asked for 4.7 m cells, the Flemish terrain service
  returns a plateau of 65 to 252 m in flat land. It was also down for a while on 2026-12-29, and every
  Belgian scene with it. The terrain now comes from the point cloud: in Ghent the two differ by 1 cm in
  the median, 47 cm at the 99th percentile.
- **Photos toned apart (done).** The vegetation index takes red from the colour photo and infrared
  from the infrared photo. In France, the Netherlands and Berlin the red of the two photos
  agrees. In Flanders it does not (mean 114 against 133 in Antwerp), and roofs came out as trees.
  With `red_channel` both bands come from the infrared photo.
- **Computed points (done).** Saxony adds points that no laser measured: class 62 where the ground
  is hidden, mostly under buildings, and class 40 on water. The first would put a floor under every
  roof, so `noise_class` leaves it out of the scene, but the terrain uses both.
- **Units and heights.** US state data can be in feet. A provider must deliver metres.
  Heights stay in the national vertical datum and are never compared across countries.

## 6. Reading tiles by range

`fetch-copc-tiles` downloads each tile whole. IGN tiles are about 100 MB. Dutch COPC
sheets sampled were 117 to 361 MB for 1 km², and a disc on a sheet corner touches
four of them. COPC is designed for reading only the needed octree nodes over HTTP
range requests. Measured on three Dutch sheets of 170 to 361 MB, a 75 m disc needs 28 to
30 MB in 33 to 45 requests, about 10 s without any parallelism.

A tile item marked `"range": true` is read that way: header, hierarchy, then only the
nodes that touch the disc, over parallel requests. They are stored as a "sparse COPC", a
small container that the decoder reads as if it were the whole file. Sparse and whole
reads gave identical points on a synthetic file, an IGN tile and an AHN5 tile.

All 40 AHN5 sheets sampled have leftover bytes after the terminator of a record id in the
COPC hierarchy record, and `copc-lib` then rejects the file. The sparse reader clears
those bytes. AHN4 and AHN6 sheets (40 sampled each) are clean.

IGN keeps whole-tile download. Moving it over is a separate decision.

## 7. Apps

- **Location picker:** `countries: ['fr', 'nl', 'be', 'de', 'ee', 'us']` enables basemaps and address search per
  country. The default remains France.
- **Viewer SDK:** neutral error texts, credits from `scene-credits`.
- **Lab UI:** its map covers all of them.

## 8. Countries compared

Checked on 2026-12-28 from public pages. The Dutch services were also tested with live
requests (§10).

| | Point cloud | Photos | Buildings and parcels | Licence | Fit |
|---|---|---|---|---|---|
| **Netherlands** (AHN) | National. COPC confirmed for AHN4, AHN5 and AHN6, reported for AHN2–3 [1]. 19 to 36 pts/m² measured in three discs; ≥ 10 specified [2] | National WMS, RGB and infrared, 8 cm and 25 cm [3][4] | National, open: BAG buildings [5], cadastral map [6] | AHN1–4 CC0, AHN5/6 CC BY 4.0 [7]; photos and parcels CC BY 4.0; BAG public domain | **Best** |
| **Switzerland** (swissSURFACE3D) | National. COPC only for areas flown since 2024, in stages to 2029; older data is zipped LAS. Mean 15–20, then 25–40 pts/m² [8] | RGB open. The 4-band product is on request with a quote; infrared is announced in SWISSIMAGE from 2026 [9] | Building outlines and parcels, open | Open, credit required [10] | Done, see §12 |
| **New Zealand** | Region by region, almost all of the country, LAZ, mostly 7 to 25 pts/m² | RGB and infrared, 5 to 40 cm, open | National, open | CC BY 4.0 | Done, see §12 |
| **Canada** | National archive of regional surveys, 1 km COPC tiles, 7 to 100 pts/m² | By province. Ontario: RGB and infrared, 16 to 20 cm, open. Quebec: RGB, 10 to 20 cm, open. New Brunswick: RGB, 15 cm and coarser, open. Cities of the west: RGB, 7.5 to 10 cm, open | National outlines in one 7 GB file; New Brunswick has its own, and parcels | Open Government Licences | Ontario, Quebec, New Brunswick and six cities done, see §12 |
| **USA** (USGS 3DEP) | Large but project by project. COPC in UTM on Planetary Computer, listed for 2012–2022 [11]; EPT on AWS [12] | NAIP, RGB and infrared, 0.6 m | USA Structures; no national parcel map | 3DEP on AWS: US public domain [12] | Done, see §12 |
| **Denmark** | National, LAZ, 8 pts/m², open with registration [13] | Not verified | Not verified | Not verified | Needs LAZ reader and key |
| **Luxembourg** | National, zipped LAS, 15 pts/m² [13] | Not verified | Not verified | Not verified | Small, dense, needs LAS reader |

Spain (0.5 to 10 pts/m²) is done, see §12. Sweden (0.5–2), England (1–16) and Latvia (4) [13] are open
or partly open but thinner than LiDAR HD. Test the scene quality on one place
before planning any of them.

### Why the Netherlands first

It is the only candidate where we found a national, open source for every layer that
`viewer-full` uses. It offers COPC, which the engine already decodes, and its density matches
LiDAR HD. The shadow search works unchanged. So the first new country tests the
provider layer itself, not a new file format, a missing layer or a patchwork
of projects at the same time.

Switzerland then adds zipped LAS and optional layers, which also opens Luxembourg and
Denmark. The USA adds projects, UTM zones, mixed density and the solar-time fix. If
reaching the US audience matters more than speed, it can move up, at a higher cost.

## 9. Milestones

| # | Content | Status |
|---|---|---|
| P0 | Baseline of five varied French places, hash of every `viewer-full` artifact | done by hand; not yet an automated offline replay |
| P1 | Provider seam, IGN behind it | done: 28 of 30 artifacts identical, the two cadastre files differ only by the server's timestamp |
| P2 | `scene-credits`, neutral SDK texts, picker country table | done |
| P3 | `nl-ahn` | done: canal houses, suburb, farm, dunes and high-rise viewed in a browser |
| P4 | Range reads, used by `nl-ahn` | done |
| P5 | Roof chain from an address (`v7-from-address.json`) | done: nine Dutch buildings run through, see below |
| P6 | `de-be` (Berlin), archive tile index, text terrain tiles, noise class | done: seven places viewed or inspected, 15 of 17 buildings modelled |
| P7 | `be-vlg` (Flanders, Brussels), vegetation index from the infrared photo alone | done: eight places inspected, four viewed; roofs at seven of eight addresses |
| P8 | `de-sn` (Saxony), terrain from the point cloud, GML | done: eight places inspected, four viewed; roofs at seven of nine addresses |
| P9 | `ee-maa` (Estonia), high noise left out | done: eight places inspected, four viewed; roofs at ten addresses, four small buildings without a model |
| P10 | `de-sl` (Saarland) | done: eight places inspected, four viewed; roofs at all nine addresses |
| P11 | `be-bru` (Brussels: UrbIS buildings, parcels, addresses) | done: three places inspected; roofs at three of six addresses, see below |
| P12 | United States: `us-3dep-10` to `-19`, Entwine Point Tiles, STAC photos, solar time | done: 15 places inspected, three viewed; roofs of all 23 buildings at eleven addresses |
| P13 | `de-bb` (Brandenburg), plain LAZ tiles | done: eight places inspected, two viewed; roofs of all 28 buildings at eight addresses |
| P14 | `de-by` (Bavaria), building outlines from whole shapefiles | done: twelve places inspected, two viewed; roofs of all 44 buildings at eight addresses |
| P15 | `de-rp` (Rhineland-Palatinate), photos from partial reads of JPEG 2000 files | done: eleven places inspected, two viewed; roofs of all 35 buildings at seven addresses |
| P16 | `ch-swisstopo` (Switzerland, Liechtenstein), LAS files, greenness instead of infrared | done: twelve places inspected, two viewed; roofs of all 43 buildings at nine addresses |
| P17 | `nz-linz` (New Zealand), photos and terrain from partial reads of GeoTIFF files, southern summer | done: 13 places inspected, six viewed; roofs of all 31 buildings at eleven addresses. Picker entry missing |
| P18 | `ca-on-15` to `ca-on-18` (Ontario), tiles found by name in a bucket, photos from an ArcGIS image service | done: twelve places inspected, seven viewed; models of buildings seen at three addresses. Outlines and picker entry missing |
| P19 | `ca-qc-17` to `ca-qc-21` (Quebec), tiles named in a local grid, photos from a WMS with a layer for each survey | done: ten places inspected, four viewed. Montréal and picker entry missing |
| P20 | `ca-nb` (New Brunswick), laser files listed by an ArcGIS service, terrain from partial reads of GeoTIFF files | done: eight places inspected, roofs at seven addresses. Picker entry missing |
| P21 | `ca-vancouver`, `ca-chilliwack`, `ca-edmonton`, `ca-red-deer`, `ca-winnipeg`, photos from PMTiles archives | done: 19 places inspected, building models at three. Picker entry missing |
| P22 | `es-pnoa-29`, `es-pnoa-30`, `es-pnoa-31`, `es-canarias` | done, with `es-navarra`: 47 places run, the pictures of 28 inspected; building models at the gallery places |
| P23 | `pl-gugik`, and the cadastre of Spain | done: 10 places in Poland, 7 in Spain |
| P24 | `de-nw` (North Rhine-Westphalia) | done: nine places |
| P25 | Next countries, from the archive where possible (§12) | open |

`v7-from-address.json` feeds the roof chain with scan angles, flight lines and return
numbers read from the tiles. The bundled Dahouet test case was found point for point in
the live IGN tiles this way. Use a small radius (15 m): a 50 m disc in a dense old town
did not finish within five minutes.

## 10. Live checks

Run on 2026-12-28, mostly on the centre of Delft.

**Confirmed for the Netherlands**

- **Tile index.** The download portal's JSON files (`AHN6_KM_PC_COPC.json`,
  `AHN5_KM_PC.json`, `AHN4_KM_PC.json`) list every 1 km sheet with its outline in
  EPSG:28992, URL, size, date and SHA-256. File names are irregular
  (`AHN6_2026_C_84000_…` but `AHN5_C_084000_…`), so URLs must come from the index and
  never be built.
- **Coverage.** The AHN6 index has 27,030 COPC sheets and AHN5 has 25,071. AHN4 has 37,883.
  AHN6 already covers four of five sampled places (Delft, Amsterdam, Groningen, Texel);
  Maastricht is on AHN5.
- **Range requests** work (HTTP 206), and an independent COPC reader decoded the points.
- **Classes** seen in three discs: 1, 2, 6, 9 and 26. Trees are in class 1, which suits
  the engine because it finds vegetation from NDVI and geometry.
- **Photos.** RGB and infrared return JPEG in EPSG:28992, up to 2500 px. Near infrared is
  the red channel and red is the green channel, as at IGN.
- **Elevation.** WCS `dtm_05m` returns deflate-compressed float32 GeoTIFF at the requested
  size, so a TIFF decoder is needed. Licence CC0.
- **Buildings and parcels.** The OGC APIs return GeoJSON in EPSG:28992 (102 buildings and
  121 parcels in a 150 m square).
- **Geocoder.** The PDOK Locatieserver answers without a key.

**Consequences, as implemented**

- The index is about 12 MB and changes as AHN6 grows, while the URL cache never
  expires. It is cached for one day.
- Use the photo set named `Actueel_orthoHR` with `Actueel_orthoHRIR`. In Delft the two match
  pixel for pixel, while the 25 cm infrared is from another flight.
- Use the newest edition available at the place, one edition per scene. Density can go
  down with a newer edition: 19 pts/m² in AHN6 against 36 in AHN5 in Delft.
  Preferring density over freshness is worth a comparison for roof modelling.

**Still open**

- The portal says it has no formal API and that file locations may change [14]. A missing
  file fails the run with the service's answer. Nothing monitors it yet.
- Rate limits.
- PROJ reports 1 m accuracy for the scene centre without the Dutch grid file. That only
  shifts the disc, because all layers share the native CRS.

**Switzerland.** The STAC API works. All sheets listed in Bern, and the 2017 and 2018 sheets
in St. Gallen, are zipped LAS. The 2024 sheets in St. Gallen are COPC. More in §12.

## 11. Sources

1. [AHN Streamer for QGIS](https://www.qwast-gis.com/l/ahn-streamer-plugin-for-qgis/) (third party): COPC editions, tile sizes
2. [When will my home be measured?](https://schaduwplan.nl/en/blog/wat-is-ahn-wanneer-wordt-mijn-woning-ingemeten/) (third party, quoting the tender)
3. [PDOK aerial photo, RGB](https://www.pdok.nl/introductie/-/article/pdok-luchtfoto-rgb-open-)
4. [PDOK aerial photo, infrared](https://www.pdok.nl/introductie/-/article/pdok-luchtfoto-infrarood-open-)
5. [BAG OGC API](https://api.pdok.nl/kadaster/bag/ogc/v2/)
6. [Cadastral map OGC API](https://api.pdok.nl/kadaster/brk-kadastrale-kaart/ogc/v1)
7. [AHN sheet index page](https://basisdata.nl/hwh-ahn/AUX/bladwijzer/index.html): licence per edition
8. [swissSURFACE3D](https://www.swisstopo.admin.ch/en/height-model-swisssurface3d)
9. [SWISSIMAGE RS](https://www.swisstopo.admin.ch/en/orthoimage-swissimage-rs)
10. [swissSURFACE3D metadata](https://www.geocat.ch/geonetwork/srv/api/records/5cb73a88-887c-432d-b3a4-f4ea2b508a51?language=eng)
11. [3DEP COPC collection](https://planetarycomputer.microsoft.com/api/stac/v1/collections/3dep-lidar-copc)
12. [USGS LiDAR on AWS](https://registry.opendata.aws/usgs-lidar/)
13. [EuroSDR publication 78, February 2026](https://www.eurosdr.net/sites/default/files/uploaded_files/pub78_pointclouddialects_2026-02.pdf): survey of national point clouds
14. [AHN and Beeldmateriaal download portal](https://basisdata.nl/hwh-portal/download/index.html)
15. [First part of AHN6 available](https://www.ahn.nl/eerste-deel-ahn-6-beschikbaar)

## 12. After the Netherlands: the archive, Germany, and what blocks others

**Open LiDAR Data** ([registry](https://registry.opendata.aws/open-lidar-data/)) is a public
bucket run by Flai with COPC copies of many national surveys, each with a shapefile that
indexes its tiles. It removes the need for a LAZ or LAS reader, for countries whose copy
is complete. `driver_archive_tile_index` reads that index: the shapes whole, cached for a day, and
from the attribute table only the rows it needs. Coverage measured on 2026-12-29 from the
index files:

| Survey | Share of the territory | Density | What else is missing |
|---|---|---|---|
| Berlin 2025 | all | about 22 pts/m² | nothing: done |
| Flanders and Brussels 2013–2015 | all | 19–65 pts/m² | a street map of Brussels: otherwise done |
| Saxony 2015–2023 | all | 4–24 pts/m² | a terrain service, not needed: done |
| Estonia 2020–2023 | all | about 27 pts/m² in towns, 3 elsewhere | a terrain service, not needed: done |
| Saarland 2025 | all | about 4 pts/m² | a terrain service, not needed: done |
| Switzerland 2022–2023 | 39,514 of 41,285 km², Basel missing | about 14 pts/m² | read from swisstopo instead, which is newer and complete: done |
| Slovenia | all | 22–49 pts/m² | its map services did not answer from our test machine |
| Poland 2019–2023 | about half of the area: the west, the south and the towns | 18 to 100 pts/m² | done, see below |
| Denmark | all | not measured | photos need a token |
| Wallonia | about half, Liège and Namur missing | not measured | the other half |
| Luxembourg 2019 | all | not measured | its map services cut the connection from our test machine |
| Spain 2015–2021 and 2022–2025 | all but the Basque Country; 2022 on: Aragon, the east of Extremadura, the Canary Islands | 0.5 to 4 pts/m², Navarra 10 to 70, 2022 on 5 to 10 | infrared photos, buildings: done without |

The archive is a third party. If it lags behind the source, an official COPC index can be
listed first in the same descriptor.

**Germany has no national source.** Each state publishes its own data, formats and licence, so each
is its own provider (`de-be`, `de-sn`…). Berlin came first because every layer the engine uses is
open and answered: RGB and infrared true orthophotos (WMS), 1 m terrain, ALKIS buildings and
parcels (WFS), addresses. All in EPSG:25833.

**Checked in Berlin** (2026-12-29): the cathedral, the towers of Potsdamer Platz, a villa suburb,
a lake, Tempelhof field, Karl-Marx-Allee and a forest at the state border. A first scene takes 20 to
40 s. The terrain comes in 2 km tiles of about 17 MB, which is most of that time; the decoded tile is
cached.

**Known limits in France**

- Tiles are downloaded whole. When that takes more than five minutes the viewer says that the server stopped
  responding, although it is still working; trying again later finds the tiles in the cache.

**Known limits in Berlin**

- The photos stop at the state border, so the surroundings of a scene near it are white there.
- The survey marks everything above ground as class 5, buildings included. The class map makes it
  class 1, because the roof pipeline drops planes that are mostly vegetation.
- In a terraced row a middle house can still get no roof (seen at 52.44886, 13.44903): its flat roof
  runs on into the neighbours, and too few corners are found to draw an outline.
- The survey was flown in late 2025 and the photos in summer 2025.

**Belgium has no national source either.** Digitaal Vlaanderen covers Flanders, and its survey and
photos include Brussels. Wallonia publishes its own data; the archive holds about half of it.

**Checked in Flanders** (2026-12-29): Ghent, Bruges, Antwerp, Brussels, Ostend, a village, a canal lock
and Voeren. A first scene takes 25 to 50 s.

**Known limits in Flanders**

- The survey is from 2013-2015. The photos of summer 2015 are used on purpose, although newer ones
  exist, so that both show the same buildings and trees.
- A scene on the border of Brussels shows the buildings of one side only. UrbIS has no street map for
  the picker, and its search takes 3 to 5 s.
- Class 1 holds buildings and trees alike.
- In dense old towns the roof chain is slow: one block in Roeselare did not finish
  in 15 minutes with a radius of 25 m, nor in 2 minutes with 15 m. In Brussels three addresses of six
  did not finish in 150 s (radius 15 m).

**Saxony** publishes its 1 m terrain model as single downloads only, on a host our test machine does not
reach. The terrain therefore comes from the laser points: the ground points of the tiles, averaged per
cell. A COPC file holds a thinned copy of the cloud in its first levels, so the 1.2 km surroundings
need only a few megabytes. This removes the need for a terrain service for any country whose ground is
classified.

**Checked in Saxony** (2026-12-29): the Frauenkirche and the Elbe in Dresden, a housing estate, the centre
of Leipzig, Görlitz, the rocks of Rathen, a farm and the state border. A first scene takes 23 to 31 s.

**Known limits in Saxony**

- The survey runs from 2015 to 2023 depending on the place, the photos are newer, and some were taken
  before the trees had leaves: their crowns are then partly missing from the vegetation.
- With 4 to 10 points per m² the roof chain splits roofs into many small faces. Two addresses
  in the old town of Görlitz did not finish in 150 s.
- Everything above ground is one class (20).

**Brandenburg** is not in the archive. The state publishes one zipped LAZ file per square kilometre, with
the kilometres in its name, so no list of tiles is needed: the engine asks for the first bytes of the
file. The points are in the order of the flight and the file has no index, so the whole file is read, over
four connections, and kept in the store. The terrain comes from a service, which spares the four or more files
that the 1.2 km surroundings would need.

**Checked in Brandenburg** (2026-12-30): the old market of Potsdam, Sanssouci, a corner where four files meet,
Cottbus, Eberswalde, Brandenburg an der Havel, Frankfurt (Oder), Senftenberg and Rüdersdorf. A first scene takes
12 to 56 s, 81 s with four files.

**Known limits in Brandenburg**

- The state flies and publishes its survey lot by lot. On 2026-12-30, 118 of 290 tiles sampled over the state
  existed: the south-west, the north and parts of the west are missing (Prenzlau, Schwedt, Lübbenau, Bad Belzig).
- Everything above ground is one class (20), or class 0 for all echoes of a pulse but the last.
- The years differ between lots (2018 to 2023 in the three files looked at), and the photos are newer.

**Bavaria** is not in the archive either. Its LAZ files are named by their kilometres too, so
`driver_laz_grid` reads them as in Brandenburg. The building outlines come as one shapefile for each
of the seven districts: `driver_shapefiles` downloads the one whose outline holds the scene, 66 to 174 MB zipped, keeps it
unpacked in the store (up to 500 MB) and reads the few polygons it needs. The parcels are only open as a picture.
The agency has no open address search; the picker asks the one of Saarland, which knows all of Germany.

**Checked in Bavaria** (2026-12-30): Munich, Nuremberg, Würzburg, Regensburg, Passau, Bayreuth, Aschaffenburg,
the harbour of Lindau, Neuschwanstein, Mittenwald, a farm and the forest on the Czech border. A first scene takes 11 to 98 s,
mostly the download of the laser file; the next ones in the same square kilometre take 1 to 4 s.

**Known limits in Bavaria**

- A laser file takes 0.1 to 0.9 GB for a square kilometre and stays in the store: size the cache for it.
- Class 6 holds the points inside the building outlines. Class 20 holds all the rest above ground: trees, cars, walls, new
  buildings and some towers. It is read as "not sorted" (1), or the roof chain would drop those buildings as trees.
- One in 20 to 30 requests to the terrain server is refused with HTTP 403, for files that it serves a second later. The driver
  asks again, twice at most.

**Rhineland-Palatinate** publishes LAZ files like Bavaria, and one shapefile of building outlines for the whole state
(334 MB zipped, 600 MB in the store). Its web service has no infrared photo: that is only in JPEG 2000
files of 2 km by 2 km and about 220 MB. Inside, each one is made of 100 tiles of 205 m that can be decoded
alone, but the file has no list of them. Each tile gives its length, so `driver_jp2_tiles` steps from one to
the next once per file (100 requests of 12 bytes), keeps the list in the store, and then reads one to four tiles
of 3 MB per scene. The names of photo and terrain files end with the year of the survey, so the driver tries the years from
the present one backwards.

**Checked in Rhineland-Palatinate** (2026-12-30): the cathedrals of Mainz, Speyer and Worms, Trier, the Deutsches
Eck in Koblenz, Bernkastel, Kaiserslautern, Monreal, a vineyard, a forest where two photo flights meet, and a corner where files meet.
A first scene takes 20 to 73 s.

**Known limits in Rhineland-Palatinate**

- Everything above ground is one class (20).
- The agency tones its infrared photos flight by flight. In Bernkastel roofs look as bright as leaves, so
  the edges of some roofs are marked as trees.

**North Rhine-Westphalia** publishes one LAZ file per square kilometre, 35,860 of them, up to 550 MB, whose names have no year. Photos
of 10 cm, infrared, buildings and parcels come from its web services, and terrain from the ground points. The survey sorts
out the ground, bridges (17) and masts. 20 is the last echo above the ground: roofs, but also cars. 21, 24 and 26 are points computed
under buildings, cellar entrances and points computed under bridges and trees.

The buildings of the cadastre are kept but for parts of a building listed as well, those under the ground and historic walls.

**Checked in North Rhine-Westphalia** (2026-12-31): Cologne, Münster, Aachen, Bielefeld, Winterberg, Essen, Siegen, the harbour of Duisburg
and a farm near the Rhine: 6 to 15 points per m², outlines within 0.25 m of the points.

**Known limits in North Rhine-Westphalia**

- The server is slow: a first scene took 1.7 to 3.5 minutes, nearly all for the laser file, which has to be downloaded whole.
- 0.4 to 15% of the high points on buildings are taken for trees: in the middle of wide roofs (Münster, Essen), and on small steep ones,
  many in the shade (Aachen).
- The server refuses the address of some cloud machines.

**Switzerland** lists its survey in a STAC catalogue, one item per square kilometre and year. `driver_stac_sheets` takes the
newest: a COPC file since 2024, read in part, or a zipped LAS file before, downloaded whole. The survey tells
ground, vegetation, buildings, water and bridges apart; since 2024 walls are class 26, mapped to building.
The outlines of buildings are two files inside an archive of 3.6 GB. The engine reads the directory at the end of the archive, then
downloads the one file that covers the scene (about 400 MB, kept in the store), and keeps the shapes of the 5 km around for the next scenes.

There are no open infrared photos, so `driver_greenness` makes a picture whose vegetation index is the greenness of the
colour photo, averaged over 1 m. Lakes and rivers are green as well, but bluish: what blue has over red counts against a place.
Measured on 1 m cells whose laser points are nearly all of one class, in the twelve places: 2% of the roofs, 3% of the water and 99% of green
lawns count as green. Trees are the weak side: about a third do, because many photos are taken before the leaves are out or show forests in the shade. That
matters little, since the engine tells tall trees from the scatter of their points.

**Checked in Switzerland** (2026-12-30): Bern, Zurich, Geneva, Basel, Lucerne, St. Gallen, Lugano, Zermatt, Vaduz, a farm in the
Emmental, a wood in the Jura and a field where the two outline files meet. A scene takes 4 to 12 s, the first one
in each half of the country some 10 s more for the outlines.

**Known limits in Switzerland**

- Low bushes and hedges without leaves on the photo are not marked as vegetation.
- Artificial lawns are green, and marked as grass.
- The outlines are of one edition of the map (February 2026), named in the descriptor: move it when a newer one is out.
- Heights are those of the national levelling network (LN02).

**New Zealand** has one national grid (EPSG:2193), but its laser surveys and photos are flown region by region. Two tables in
`nz-linz.c` list them, 77 laser surveys and the photo surveys in four bands, each with its bounds. `tools/providers/nz-surveys.py`
writes the tables again when new surveys are out.

- `driver_opentopo_index`: the laser surveys are on OpenTopography, each with a zipped table of its files. The newest one that covers
  the most of the scene is used. The files are plain LAZ, mostly 5 to 50 MB, downloaded whole.
- `driver_cog_photos`: photos are GeoTIFF files of 170 MB and more, named after the sheets of the Topo50 map. A file holds smaller copies
  of itself and is cut into tiles, so only the tiles under the scene are read, at the size needed. The newest survey comes first, but
  photos of 12.5 cm or finer go before others up to four years newer. Older surveys fill what the first does not show. Colour and infrared come
  from the same tiles, which are kept in the store.
- `driver_cog_terrain`: the same for the national 1 m terrain model, one file per map sheet.

**Checked in New Zealand** (2026-12-30): Auckland and its port, Wellington, Christchurch, Queenstown, Nelson, Dunedin, Napier, Rotorua,
Invercargill, Russell, Milford Sound, and Geraldine between river and fields. A first scene takes about 20 s.

**Known limits in New Zealand**

- The location picker has no entry for it: the official background map (LINZ Basemaps) needs a key.
- Some old surveys tell only ground from the rest.
- Six photo surveys of 2025 and 2026 have raw 16-bit tones and are left out. Older ones cover all but 0.4% of the photographed area.
- Where no survey shows the open sea, the surroundings are white.
- At the edge of a survey a scene shows only the part that this survey covers.

**Canada** has one archive of laser surveys, CanElevation, kept by Natural Resources Canada, but each province has its own photos. So
there is one descriptor per province and UTM zone; Ontario spans zones 15 to 18. Tables in `ca-on.c` list the surveys, newest
first, each with its bounds and the pattern of its file names. `tools/providers/ca-surveys.py` writes the tables again.

- `driver_s3_tiles`: tiles are 1 km COPC files named after their south-west corner. The driver lists the bucket for the columns of
  tiles under the scene, so it needs no index file. The files of Ottawa are named in the local grid (MTM zone 9) while their points are in
  UTM: `name_epsg` says so.
- `driver_arcgis_image`: one request returns the four bands, for colour and infrared at once. The province has a catalogue per
  period of flights: the newest that covers the place comes first, older ones fill what it does not show.

**Checked in Ontario** (2026-12-30): Ottawa, Toronto, Hamilton, Kingston, London, Sudbury, Thunder Bay, Niagara Falls, Stratford,
Peterborough, Bracebridge and Kenora, and the classes of the laser points in 22 more towns. A first scene takes 28 to 173 s, most of
it waiting for the photos.

**Known limits in Ontario**

- The photo service is slow and uneven: the same request takes 2 to 60 s, and sometimes fails and is tried again.
- No building outlines and no parcels. Models of buildings (`viewer-buildings`) need laser points marked as buildings, which
  surveys such as those of Ottawa, London, Windsor, Barrie, Sarnia and Bracebridge do not have. `v7-from-address` finds nothing without outlines.
- The photos are taken in spring, before the leaves: trees are brown, and some have few leaves to tell them from other things.
- At the edge of a survey a scene shows only the part that this survey covers.
- The location picker has no entry for it.

**Quebec** (`ca-qc.c`) takes its laser points from the same archive. The points are in UTM, but most files are named after their corner
in the province's own grid (MTM zones 7 to 10), and those of Lévis with only the last two digits of the kilometre: `{X2}{Y2}` in a name
is completed to the value nearest to the scene.

- `driver_wms_mosaic`: the province's map service has one layer for each region and year. The driver asks for the layers that touch the
  scene one at a time, regional surveys first, then shores and patches made for the inventory of forests, the newest of each first, until
  the picture is full. It asks for a bright background colour, so that places without a photo can be told from white roofs. One request with all
  layers would be quicker, but the server may leave out a layer that it fails to read, and says nothing about it.
- There is no infrared, so `driver_greenness` stands in. On summer photos (Québec City, Montmorency) it tells trees well. On spring
  photos most trees are bare and few are found by colour.
- Class 8 holds chosen points of the ground here, not water, and counts as ground.

**Checked in Quebec** (2026-12-30): Québec City, Lévis, Montmorency Falls, Saguenay, Alma, Baie-Saint-Paul, Thetford Mines, Magog, Gatineau
and Buckingham, and the classes of the laser points in 48 surveys. A first scene takes 7 to 13 s.

**Known limits in Quebec**

- Montréal, Laval and Longueuil have laser surveys, but their free photos show only 5 m per pixel. A scene there fails with
  "no picture of this place".
- No laser survey yet in Trois-Rivières, Sherbrooke, Victoriaville, Shawinigan and Rouyn-Noranda. Surveys of river beds are left
  out, as most of their points have no class (Saint-Jérôme, Joliette).
- The layer of Québec City from 2021 is left out: in December 2026 the server answered most requests for it with an empty,
  blurred or scrambled picture. The photos used instead are bluish.
- No building outlines and no parcels. Models of buildings need a survey with class 6, as in Québec City, Lévis and Saguenay.
- The location picker has no entry for it.

**New Brunswick** (`ca-nb.c`) publishes everything itself, in its own grid (EPSG:2953), so one descriptor covers the province. The national
archive has copies of most of its surveys, but not all (Moncton, Edmundston), in two UTM zones, and with class numbers as here.

- `driver_arcgis_tile_index`: a map service of the province lists the laser files, one layer per survey. The driver asks each layer,
  newest first, until the scene is covered. Files are plain LAZ of 20 to 200 MB, downloaded whole.
- `driver_arcgis_map`: photos from an ordinary ArcGIS map service, one picture per request.
- The terrain model comes in files of 10 km by 10 km, up to 400 MB, that `driver_cog_terrain` reads in pieces. Each file is in the folder
  of the survey it was made from: `tools/providers/ca-nb-terrain.py` writes the map of them.
- There is no infrared, so `driver_greenness` stands in. Many photos have a blue tint that hides the green of trees, but all surveys mark
  trees and buildings among their points.

**Checked in New Brunswick** (2026-12-30): Fredericton, Saint John, Moncton, Edmundston, Bathurst, Miramichi, Hopewell Rocks and
Saint Andrews. The roof pipeline ran at seven addresses, 24 buildings, in 8 to 29 s each. A first scene takes 9 to 48 s.

**Known limits in New Brunswick**

- The server refuses too many requests at once (HTTP 429). One scene at a time works; many first scenes side by side may fail.
- Surveys older than 2015 have 1 point per m² and another height system, and are left out.
- The photos have no date or survey in their answer, and may be some years older than the laser points.
- The location picker has no entry for it.

**Cities of the west** (`ca-west.c`): Vancouver with Burnaby, Chilliwack, Edmonton, Red Deer and Winnipeg. British Columbia, Alberta and
Manitoba have no free photos of the whole province, but these cities publish theirs, so each city is a descriptor and its outline is where
the photos are.

- The cities publish whole files of many gigabytes. The project Data for Canada made map tiles of them, in one PMTiles archive per city
  and year. `driver_pmtiles` reads the directory of the archive and the tiles of the scene, and turns the picture from web mercator to
  the CRS of the scene.
- Names of laser tiles: `{bcgs}` and `{nts}` stand for map sheets of British Columbia and of Canada, whose numbers give the place.
- Edmonton and Winnipeg have two surveys each, cut along a common line. A tile named after a square kilometre may hold only a corner of
  it there. `goes_on` marks the second survey: when the first one has tiles for the scene, those of the second are added.
- In the surveys of Alberta the vegetation classes hold every tall object, as in the United States, so they become class 1.
- Building models only where a survey marks class 6: Chilliwack in part, and Winnipeg.

**Checked in the west** (2026-12-30): 19 places, among them the centre of each city, forest, houses, and the lines between two surveys. A
first scene takes 5 to 15 s.

**Known limits in the west**

- Laser points of Vancouver and Burnaby are from 2016, photos from 2022 and 2020: newer buildings are flat pictures on the ground.
- Under large roofs the terrain is guessed from the ground around them.
- Most of Winnipeg has 3 to 4 points per m².
- Around the cities (Richmond, Surrey, St. Albert) there are laser points but no free photos.
- The location picker has no entry for these cities.

**Saarland** publishes its survey thinned to one point per half metre, with buildings (class 6) and
vegetation (class 20) told apart. Like Saxony it adds computed points: class 30 where the ground is
hidden and class 8 on water. A few of class 30 are wrong by up to 170 m (seen at the Völklingen
steelworks), so the terrain uses only measured ground and water.

**Checked in Saarland** (2026-12-29): the centre and the castle of Saarbrücken, Saarlouis, Homburg, Perl,
a hall in Völklingen, a forest and the bend of the Saar at Mettlach. A first scene takes 17 to 52 s.

**Known limits in Saarland**

- 4 points per m²: roofs are found, small roof parts are not.
- The outline follows the border itself, so that places in France keep their French data.
- The photos stop at the border.

**Estonia** has two kinds of survey: towns are flown low every spring, a quarter of the country higher
every summer. The descriptor lists the town surveys first, newest first, then the country ones. Its
services want the northing before the easting (`northing_first`), and its infrared photo holds near
infrared, green and red, so the vegetation index reads the red from the blue channel.

**Checked in Estonia** (2026-12-29): the old town of Tallinn, its harbour, Nõmme, Tartu, Narva, a forest,
Saaremaa and the island of Ruhnu. A first scene takes 32 to 44 s.

**Known limits in Estonia**

- The agency writes its name, small, on the photos it serves.
- Colour and infrared photos come from different flights, so tall buildings and trees lean differently.
- Outside towns there are about 3 points per m²: enough for a scene, not for fine roofs.

**The United States** publish 3DEP survey by survey, each with its own year, density and classes. The
bucket `usgs-lidar-public` holds them as Entwine Point Tiles: one octree of small LAZ files per
survey, in Web Mercator. The scene is computed in the UTM zone of the place, so there is one
descriptor per zone, all alike but for the CRS. Among the surveys whose outline holds the scene, the
one that covers most of it is taken, then the newest, if its index shows at least 1 point per m²
there. A scene stops at the octree level that gives it 60 points per m² or 2.5 million points.

The photos are those of NAIP, 0.6 m, one flight every two or three years. The image service of the
USGS took 12 to 60 s per picture and often failed, so they come from Microsoft's Planetary Computer.
Sheets overlap by a few hundred metres: a scene that lies on two is joined from both.

**Checked in the United States** (2026-12-30): New York, Brooklyn, Washington, Miami Beach, Chicago
(Evanston), Houston, Denver, Phoenix, Los Angeles, San Francisco, Seattle, Boston, Omaha, a wood in
Iowa and a field in Ohio. A first scene takes 18 to 35 s; one of 200 m in San Francisco 82 s.

**Known limits in the United States**

- No parcels: there is no national map of them.
- No Alaska, no Hawaii, and no scene where no survey is published (seen in Aspen).
- The border is drawn by hand, to about 20 km along coasts and closer along rivers.
- The photos are coarser than in Europe, and can be some years away from the survey.
- The list of surveys and the photo service are run by third parties, Hobu and Microsoft.
- Heights are trusted to be metres. They were in the 14 cities checked.
- The address search of the picker is a list of buildings, without any address in California.

### Spain

`es-pnoa.c` reads the laser surveys of the national plan PNOA from the archive and its photos from the WMS of IGN Spain. The
survey is cut into UTM zones at 6° west and at the meridian of Greenwich, and so are the descriptors; the Canary Islands have
their own, and so has Navarra. Buildings are the points the survey marks as such, the terrain comes from the ground points.

- The archive has no index of the third survey on the mainland. Its files are named after their north-west corner (`name_at_north`),
  so `driver_archive_tile_index` lists the names when an index entry has a pattern of names.
- East of about 0.2° west, the files of Aragon are in the coordinates of zone 31, though their names are in zone 30. They are left
  out: the older survey serves this strip.
- No infrared photo service: the greenness of the colour photos stands in. At 15 places a threshold of 0.02 finds 42% of the points of
  high vegetation, most others being in the shade, and 5% of the points on roofs.
- In some regions half of the points have class 0, never classified. They count as class 1. In the Canary Islands, vegetation holds
  many roofs, as in Alberta, so it becomes class 1 too.
- Navarra flew its own survey in 2017, with a single-photon scanner and its own classes. Up to a third of its points are false echoes, some
  70 m up in the air: classes 10, 11, 17, 18, 27 and 28 are left out (`more_noise`). Elsewhere class 17 is a bridge, hence
  a descriptor of its own, `es-navarra`, whose outline is the area of these tiles.
- The outline is the area of the tiles, and the French border is the one of IGN France, kept 300 m on the Spanish side: all places in France keep
  their provider.

**Checked in Spain** (2026-12-31): 47 places, in every region but the Basque Country, on the islands, in Ceuta and Melilla, on both sides of the French border and
at the edges of the zones. A first scene takes 4 to 23 s, in Navarra up to 40 s.

The cadastre (`ovc.catastro.meh.es`, INSPIRE) gives the outlines of buildings and parcels as GML. Where it has nothing it answers with an error
and code 200, which `nothing_here` names. It refuses the address of some cloud machines.

**Known limits in Spain**

- No points in the Basque Country, in Llívia and in Andorra.
- Most of the country has 1 to 2 points per m²: walls and small things are thin there, and photos can be years newer than the points.
- A scene on the line of a zone shows the points of its own zone only.
- No parcels and no building outlines in Navarra, which has a cadastre of its own.
- Few trees are recognised where the photo shows them in the shade.
- Building models: few buildings of Navarra get one, the points of its scanner scatter more. In the gallery scene of Roncesvalles
  none did, and the search took 4 minutes.

### Poland

`pl-gugik.c` reads the laser surveys of GUGiK from the archive, one index per year from 2019 on (the files of 2018 are in another projection), and photos,
buildings and parcels from the services of geoportal.gov.pl. Terrain comes from the ground points.

- The services define EPSG:2180 with the northing first (`northing_first`), also for the boxes of the WFS. Asked the other way round, the photo
  service answers with a white picture and code 200.
- Overlapping flight lines have class 12, up to 60% of the points, and are not sorted into ground, trees and roofs. They count as class 1.
- `HighResolution` has the photos of 10 cm and finer. It covers most of the country. Where it has nothing the scene stops with `NO_DATA`. `StandardResolution`
  covers everything, but its terms forbid programs that collect pictures, so it is not used.
- Infrared photos exist as files only, and not everywhere: the greenness of the colour photos stands in.

**Known limits in Poland**

- The archive has about half of the country: not most of the north-east, the centre and the east, except the towns.
- Some places have no photo of 10 cm (seen in Łeba, which fails with `NO_DATA`). Where the photos stop inside a scene, the rest is white.
- Up to 60% of the points have no class of their own: those of overlapping flight lines.
- Trees photographed without leaves are not recognised by colour.
- Towns right at the German border can be served by the German survey, whose outline goes a little over the border (seen in Słubice).
- The servers refuse the address of some cloud machines.

**Set aside on 2026-12-30.** The photo server of Catalonia resets connections from our test machine,
though ordinary ones reach it; the national survey of Spain covers the region. The server of
Wallonia does not send its intermediate certificate, so a client that checks certificates cannot
connect. Slovakia is in the archive for twelve areas only. The open survey of Finland has 0.5 points
per m², too few for a scene.
