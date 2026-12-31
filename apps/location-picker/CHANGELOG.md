# @dioramap/location-picker changelog

Versioning: SDK semver, in lockstep with `@dioramap/viewer-sdk` for
embedder-visible breaking changes.

## Unreleased

- **`countries` option** (default `['fr']`, unchanged behaviour). With
  `['fr', 'nl']` the picker shows the Dutch basemaps (PDOK) as well, searches
  Dutch addresses (PDOK Locatieserver), marks each result with its country and
  starts on a view of both. Pages with a strict CSP must allow
  `service.pdok.nl` and `api.pdok.nl`. Countries live in `src/countries.js`.
- **Berlin** (`'de'`): city map, 2025 photos and address search from
  `gdi.berlin.de` (add it to a strict CSP). The search knows streets and house
  numbers, not place names.
- **Belgium** (`'be'`): photos of Flanders and Brussels, street map of Flanders, from
  `geo.api.vlaanderen.be`; address search of both, the one of Brussels from
  `geoservices-vector.irisnet.be` (add both to a strict CSP). `'be-vlg'` and `'be-bru'` select one.
- **Saxony**: `'de'` now stands for Berlin and Saxony (`'de-be'`, `'de-sn'`). Map, photos and
  search come from `geodienste.sachsen.de` (add it to a strict CSP). The search is the land
  register: it needs a street and a house number, and answers in one to four seconds.
- **Estonia** (`'ee'`): map and photos from `tiles.maaamet.ee`, address search from
  `gsavalik.envir.ee` (add both to a strict CSP).
- **Saarland** (`'de-sl'`, part of `'de'`): map, photos and address search from
  `geoportal.saarland.de` (add it to a strict CSP). A street needs its town.
- **Brandenburg** (`'de-bb'`, part of `'de'`): map, photos and address search from
  `isk.geobasis-bb.de` (add it to a strict CSP). It answers in one to two seconds.
- **Bavaria** (`'de-by'`, part of `'de'`): map from `wmtsod1.bayernwolke.de`, photos from
  `geoservices.bayern.de` (add both to a strict CSP). The state has no open address search: the one of
  Saarland, `geoportal.saarland.de`, knows its addresses. There, whole towns are found too ("Saarbrücken").
- **Rhineland-Palatinate** (`'de-rp'`, part of `'de'`): map and photos from
  `geo4.service24.rlp.de` (add it to a strict CSP), addresses from `geoportal.saarland.de`.
- **North Rhine-Westphalia** (`'de-nw'`, part of `'de'`): map and photos from `www.wms.nrw.de` (add it to a strict CSP),
  addresses from `geoportal.saarland.de`.
- **Switzerland** and Liechtenstein (`'ch'`): map and photos from `wms.geo.admin.ch`, addresses and towns from
  `api3.geo.admin.ch` (add both to a strict CSP).
- **United States** (`'us'`): map and photos from `basemap.nationalmap.gov`, address search in the
  list of buildings of `services2.arcgis.com` (add both to a strict CSP). The search needs a house
  number, and a ZIP code or a town. Many places have no address there, California none at all:
  use the map.
- **Spain** (`'es'`): map and photos from `www.ign.es`, addresses, streets and towns from
  `www.cartociudad.es` (add both to a strict CSP). The place of a street or town is asked when it is chosen.
- **Poland** (`'pl'`): photos from `mapy.geoportal.gov.pl`, also in place of a street map, addresses and towns from
  `services.gugik.gov.pl` (add both to a strict CSP). Many towns share a name: the results show the county.
- With several countries, a result that also has the house number of the search comes first of all,
  then the one that holds more of its words.
- The start view fits the chosen countries, and is no longer empty with `'be'` or `'de'` alone.
  With countries on two continents it is that of the first one.
- A search service that takes more than 8 s is left out of the results.
- With several countries, results that contain the longest word of the search
  come first.

## 0.10.0 — 2026-11-25

Version aligned with `@dioramap/viewer-sdk` (both bundles are published
together under `sdk/v<version>/`).

- **MapLibre GL JS 4.7 → 6** (security: `DOM.sanitize` XSS bypass advisory,
  MapLibre ≤ 6.4.0). MapLibre ≥ 5 loads its web worker from a separate file,
  which cannot work for a single cross-origin bundle; the worker is now
  embedded and handed to MapLibre as a `blob:` URL (`src/maplibre-worker.js`),
  as MapLibre 4 did internally. Embedding pages still need `worker-src blob:`
  in a strict CSP. Bundle size: ~460 kB gzip (was ~220 kB).
- **Build:** Vite 6. The stylesheet is now emitted as
  `dist/dioramap-location-picker.css` (was `dist/style.css`).
- **Address search failures are visible.** A failed BAN geocoder request
  (HTTP error or network) used to be silently ignored; the dropdown now says
  the search is unavailable (French or English, from the page language) and
  "No address found" on empty results.
- **New `init({ onError })`**: called with an `Error` whose `code` is
  `GEOCODER_FAILED` and `detail` holds the request URL and query.

## 0.9.0 — not released (folded into 0.10.0)

**Additive.**

- **Address search failures are visible.** A failed BAN geocoder request
  (HTTP error or network) used to be silently ignored; the dropdown now says
  the search is unavailable (French or English, from the page language) and
  "No address found" on empty results.
- **New `init({ onError })`**: called with an `Error` whose `code` is
  `GEOCODER_FAILED` and `detail` holds the request URL and query.

## 0.8.0 — 2026-05-06

**Breaking** in lockstep with viewer-sdk 0.8.0 (CSP / theming).

- **Externalised CSS.** All 9 `el.style.cssText = '…'` strings (in `map.js`,
  `search.js`, `circle.js`) and the 5 JS-set hover/disabled colours (in
  `circle.js`, `search.js`) lifted into a single `dioramap-location-picker.css`
  Vite-extracted from `src/styles.css`. Embedders' `<link>` for the CSS was
  already required since 0.7.x, so no NEW `<link>` is needed — but the
  bundle is now loaded from `src/styles.css` instead of being implicit
  in the JS.
- **`'unsafe-inline'` no longer required** in embedders' Content Security
  Policy. Bundle has zero `el.style.cssText`, zero `setAttribute('style', …)`,
  zero `<style>` injection. CSS-property assignments (`el.style.display = …`,
  `el.style.cursor = …`) are CSP-safe per CSP3 (style property, not
  attribute) and are kept where dynamic toggling is needed.
- **`--dioramap-picker-*` theming variables** (public API, stable within
  0.8.x). 13 CSS custom properties exposed at `:root` — confirm-button
  bg/hover/disabled, surface bg/shadow, dropdown shadow, divider, hover
  bg, hint banner colours, banner bg/text, radius, font. Picker uses its
  own variable namespace so it can coexist with the viewer's
  `--dioramap-*` on the same page without collision.
- **`<button :disabled>` selector** replaces the JS background swap on
  the confirm button. The `.dioramap-picker-confirm-btn:disabled` and
  `:hover:not(:disabled)` rules in the bundled CSS own the visual state;
  JS only sets `confirmBtn.disabled = !zoomOk`. Embedders can theme the
  disabled state via `--dioramap-picker-disabled-bg` instead of
  monkey-patching JS.
- **`.dioramap-picker-*` class names** (public API). Scoped to avoid
  embedder-style clashes; classes from `maplibregl-*` are NOT part of the
  surface (MapLibre owns those). Documented in
  `landing/docs/api/location-picker/#styling`.
