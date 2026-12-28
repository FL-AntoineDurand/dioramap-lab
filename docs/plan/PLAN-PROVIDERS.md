# PLAN-PROVIDERS.md: LiDAR coverage beyond France

**Status:** proposed (2026-12-28). Nothing here is implemented yet.

**Goal:** one engine that builds a scene from the national open data of many
countries. IGN (France) becomes the first *provider* and keeps its exact current
behaviour. The Netherlands is the second provider (chosen 2026-12-28).

**Out of scope:** the `v7` roof chain. It reads point columns, not web services, and
is being worked on separately.

## 1. Decisions

1. **A provider is a C descriptor compiled into the engine.** It is not a runtime
   plugin and not a separate pipeline per country. `viewer-full.json` stays the one
   scene pipeline.
2. **`canonicalize-location` picks the provider.** Every later step reads the choice
   from `canonical-location`.
3. **French artifacts stay byte-identical.** For IGN, `canonical-location` keeps
   today's exact bytes and no step version is bumped, so every cached French scene
   remains valid.
4. **Each scene is computed in the provider's native projected CRS, in metres.** Points
   are never reprojected. Only the scene centre goes through PROJ.
5. **A provider may lack a layer.** Missing cadastre or infrared degrades the scene
   and does not fail the run.
6. **Credits follow the data actually used,** not the pipeline file.

## 2. What is French today

| Where | Assumption | What changes |
|---|---|---|
| `core/src/coords/coords.c` | one hard-coded EPSG:4326 ↔ EPSG:2154 pair per thread | cache of transformers keyed by EPSG code |
| `steps/coords/canonicalize-location.c` | always Lambert-93; "covers metropolitan France" error | provider selection, provider CRS |
| `steps/coords/compute-scene-origin.c` | only the exact value `-99999` is no-data | providers normalise no-data to `-99999` on fetch |
| `steps/copc/find-copc-tiles.c` | IGN WFS tile index | `find_tiles` hook |
| `steps/copc/fetch-copc-tiles.c`, `laz-extract-disc.c` | IGN wording; whole tile held in memory | neutral wording; range reads (§6) |
| `steps/fetchers/wms-ortho-fetch.c`, `fetch-ortho-surround.c` | IGN WMS, EPSG:2154, JPEG | `ortho_url` hook |
| `steps/fetchers/wms-elevation-fetch.c` | IGN WMS answering raw float32 BIL | `fetch_elevation` hook |
| `steps/fetchers/fetch-cadastre-{buildings,parcels}.c` | IGN WFS typenames, GeoJSON in EPSG:2154 | `buildings` and `parcels` hooks |
| `steps/ortho/build-ortho-irc-rasters.c`, `build-tile-ndvi.c` | near infrared is the JPEG's red channel | provider declares its band order |
| `steps/shadow/find-best-sun-time.c` | searches 09:00–17:30 **UTC**, March to October, year 2024 | window in local solar time (§5) |
| `pipelines/smoke/viewer-*.json` | static IGN and cadastre credits | `scene-credits` artifact (§4) |
| `apps/viewer-sdk/src/error-messages.js` | IGN and France named in both languages | provider name from the error detail |
| `apps/location-picker/src/{map,search,sdk}.js` | IGN basemaps, BAN geocoder, France centre | JS provider table (§7) |

About 25 C files and seven browser modules also read fields named `bbox_l93` or
`center_l93_*`. They only do arithmetic in metres, so the name is French but the code
is not. See §3 for how the name is retired.

These parts already work anywhere: the runner, store, LAZ decoder, rasters, nDSM,
building mask, co-registration, vegetation (NDVI and geometry), sun position, and the
ground step, which uses only ASPRS class 2.

## 3. The provider descriptor

```c
// core/include/v3/provider.h (sketch)
typedef struct provider {
    const char* id;            // "fr-ign", "nl-ahn"
    int         revision;      // bump to invalidate this provider's scenes only
    int         epsg;          // projected, metres: 2154, 28992, ...
    const char* display_name;  // used in error messages
    bool (*covers)(double lon, double lat);   // embedded, simplified outline

    // Required.
    int (*find_tiles)(step_context_t*, const double bbox[4], tile_list_t* out);
    int (*fetch_elevation)(step_context_t*, const double bbox[4], int grid,
                           float* out_north_up);      // no-data = -99999
    int (*ortho_url)(ortho_kind_t, const double bbox[4], int px, char* out, size_t cap);

    // Optional: NULL means "this country has none".
    int (*buildings)(step_context_t*, const double bbox[4], geojson_t* out);
    int (*parcels)(step_context_t*, const double bbox[4], geojson_t* out);

    tile_format_t tile_format;                // COPC; later LAZ and zipped LAS
    band_order_t  infrared_bands;             // channel holding NIR, channel holding red
    const provider_credit_t* credits;
} provider_t;
```

Implementations live in `steps/providers/<id>.c`, one file per country, with a static
registry. The existing steps keep their names, parameters and outputs. They look up
the provider and call its hook. The IGN code moves into `steps/providers/fr-ign.c`
with its URLs unchanged to the byte, because a URL is also a cache key.

### Selection

1. An explicit `"provider"` in the run input wins.
2. Otherwise the provider whose outline contains the point.
3. Otherwise IGN, so a place nobody covers fails as it does today.

`serve` and `batch` take `--providers fr-ign,nl-ahn`. The default is `fr-ign`
until a second provider is released. A scene uses one provider even when its
disc crosses a border.

### `canonical-location`

For IGN the bytes do not change. For any other provider:

```json
{"lat":52.37,"lon":4.89,"radius_m":75,
 "provider":"nl-ahn","provider_rev":1,"epsg":28992,
 "center":[121690.0,487510.0],"bbox":[121615.0,487435.0,121765.0,487585.0],
 "center_l93_x":121690.0,"center_l93_y":487510.0,
 "bbox_l93":[121615.0,487435.0,121765.0,487585.0],"cell_size_m":20}
```

(Values are illustrative.) The `*_l93` fields are kept as aliases so existing readers
work from the first day. New code reads through one C helper and one JS helper, which
prefer `bbox` and fall back to `bbox_l93`. The aliases can go in a later major version.

### Cache effects

A step's identity covers its version, parameters and input hashes
([HASH-MODEL.md](../HASH-MODEL.md)). Provider id and revision are inside
`canonical-location`, so they reach every step that reads it. Fixing a Dutch URL means
bumping `provider_rev`, which invalidates Dutch scenes and nothing else. Bumping a
shared step's version would recompute France too, so provider changes must not do that.

## 4. Credits

Credits are declared per pipeline today, so a Dutch scene would be credited to IGN.
AHN5, AHN6 and the Dutch aerial photos are CC BY 4.0, so correct credit is a licence
condition and **blocks release**.

A new public step, `scene-credits`, reads `canonical-location` and writes the credits
for the layers the provider supplies. The viewer SDK shows that artifact when present
and otherwise falls back to the catalog's `attributions`. SDK versions released before
this change would show the wrong credit, which is why `--providers` defaults to IGN:
an operator enables a country once their embedded viewers are recent enough.

## 5. Behaviour that breaks silently abroad

These would produce a plausible but wrong scene, with no error.

- **Shadow removal in the Americas and Asia.** The sun search covers 09:00–17:30 UTC.
  In California that is roughly 01:00–10:00 local time, so the true photo time is
  usually outside the window. The search must be centred on solar noon,
  `12 h − lon / 15`. The March–October range also excludes the southern summer.
  The Netherlands is fine as is. The existing window stays for IGN so results do not move.
- **No-data in elevation.** `compute-scene-origin` ignores only `-99999`. The Dutch
  service marks no-data with the float maximum (3.4e38), which would put the scene
  origin at an absurd height.
- **Terrain holes.** The Dutch terrain model is empty under buildings and water: 57% of
  the cells in a 150 m square in the centre of Delft, 25% in a 1.2 km square. The viewer
  fills gaps for the surroundings, but the inner grid needs the same treatment.
- **Class codes.** Ground is class 2 everywhere we looked, but the rest varies: the
  Netherlands uses 26 for bridges and similar structures, and Wallonia uses 1 for
  above-ground points. Providers should map to ASPRS on extraction, starting with the
  classes a step really uses.
- **Units and heights.** US state data can be in feet. A provider must deliver metres.
  Heights stay in the national vertical datum and are never compared across countries.

## 6. Reading tiles by range

`fetch-copc-tiles` downloads each tile whole. IGN tiles are about 100 MB. Dutch COPC
sheets sampled were 117 to 361 MB for 1 km², and a disc on a sheet corner touches
four of them. COPC is designed for reading only the needed octree nodes over HTTP
range requests. Measured on three Dutch sheets of 170 to 361 MB, a 75 m disc needs 28 to
30 MB in 33 to 45 requests, about 10 s without any parallelism.

Plan: add `fetch_get_range` to the fetch layer (a 200 answer instead of 206 is an
error), read the header and hierarchy, merge the needed node ranges, and fetch them.
Each range is cached under `(url, offset, length)`.

IGN keeps whole-tile download until a test proves the range path returns the same
points in the same order. Moving IGN over is a separate, later decision.

## 7. Apps

- **Location picker:** a JS provider table with basemap, geocoder and start view, chosen
  by a `country` option. The default remains France. The Netherlands can use PDOK for
  all three.
- **Viewer SDK:** neutral error texts, `scene-credits`, the `bbox` helper. An absent
  parcel or infrared artifact hides its control.
- **Lab UI:** shows the provider next to the location.

## 8. Countries compared

Checked on 2026-12-28 from public pages. The Dutch services were also tested with live
requests (§10).

| | Point cloud | Photos | Buildings and parcels | Licence | Fit |
|---|---|---|---|---|---|
| **Netherlands** (AHN) | National. COPC confirmed for AHN4, AHN5 and AHN6, reported for AHN2–3 [1]. 19 to 36 pts/m² measured in three discs; ≥ 10 specified [2] | National WMS, RGB and infrared, 8 cm and 25 cm [3][4] | National, open: BAG buildings [5], cadastral map [6] | AHN1–4 CC0, AHN5/6 CC BY 4.0 [7]; photos and parcels CC BY 4.0; BAG public domain | **Best** |
| **Switzerland** (swissSURFACE3D) | National. COPC only for areas flown since 2024, in stages to 2029; older data is zipped LAS. Mean 15–20, then 25–40 pts/m² [8] | RGB open. The 4-band product is on request with a quote; infrared is announced in SWISSIMAGE from 2026 [9] | Not verified | Open, credit required [10] | Second; needs a LAS reader |
| **USA** (USGS 3DEP) | Large but project by project. COPC in UTM on Planetary Computer, listed for 2012–2022 [11]; EPT on AWS [12] | Not verified | No national parcel map known; not verified | 3DEP on AWS: US public domain [12] | Large audience, most work |
| **Denmark** | National, LAZ, 8 pts/m², open with registration [13] | Not verified | Not verified | Not verified | Needs LAZ reader and key |
| **Luxembourg** | National, zipped LAS, 15 pts/m² [13] | Not verified | Not verified | Not verified | Small, dense, needs LAS reader |

Spain (about 0.5–5 pts/m²), Sweden (0.5–2), England (1–16) and Latvia (4) [13] are open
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

Each is one or more reviewable pull requests.

| # | Content | Done when |
|---|---|---|
| P0 | Golden record of IGN: about five varied places, with the hash of every `viewer-full` artifact and recorded upstream responses for offline replay | the replay passes on unmodified `main` |
| P1 | Provider seam, IGN only: registry, `coords` by EPSG, hooks, helpers | the P0 replay gives identical hashes and a warm cache gives only hits |
| P2 | `scene-credits`, neutral SDK texts, picker provider table | French scenes look the same in a browser |
| P3 | `nl-ahn`, behind `--providers` | five Dutch places (canal houses, suburb, farm, dunes, high-rise) reviewed in a browser |
| P4 | Range reads, used by `nl-ahn` | same points as whole-tile reads, with download size measured |
| P5 | Release with the Netherlands | README, DATA-LICENSE and changelogs updated |
| P6 | Next country, with plain LAZ and zipped LAS support | separate plan update |

P0 comes first because it is the only proof that IGN did not change. P4 comes
before release because whole Dutch tiles are too heavy for a public service.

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

**Consequences for P3**

- The index is about 12 MB and changes as AHN6 grows, while the URL cache never
  expires. It needs a dated cache key, refreshed daily.
- Use the photo set named `Actueel_orthoHR` with `Actueel_orthoHRIR`. In Delft the two match
  pixel for pixel, while the 25 cm infrared is from another flight.
- Use the newest edition available at the place, one edition per scene. Density can go
  down with a newer edition: 19 pts/m² in AHN6 against 36 in AHN5 in Delft.
  Compare both in the P3 review.

**Still open**

- The portal says it has no formal API and that file locations may change [14]. The provider
  needs a clear failure message and a daily check.
- Rate limits, and paging above 1,000 features.
- The engine's own reader (`copc-lib`) on a Dutch sheet.
- PROJ reports 1 m accuracy for the scene centre without the Dutch grid file. That only
  shifts the disc, because all layers share the native CRS.

**Switzerland.** The STAC API works. All sheets listed in Bern, and the 2017 and 2018 sheets
in St. Gallen, are zipped LAS. The 2024 sheets in St. Gallen are COPC.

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
