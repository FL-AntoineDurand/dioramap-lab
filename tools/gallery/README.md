# Gallery

Makes [docs/gallery](../../docs/gallery/README.md): one page per country, with pictures taken from the real viewer.

[`docs/gallery/places.json`](../../docs/gallery/places.json) is the only file to edit. `pages.mjs` writes the pages from it,
`shoot.mjs` takes the pictures.

## Add a place or a country

1. Add an entry to `places.json`. A new country, or a new region of one, also says which survey it uses and its
   provider id. Name it in the *Coverage* table of the main README too.
2. Start the server and the viewer's dev page:

   ```bash
   ./build/dioramap-processor serve --pipelines-dir pipelines/smoke
   for a in scene-base protocol viewer-sdk; do (cd apps/$a && npm ci); done
   cd apps/viewer-sdk && npm run dev          # http://127.0.0.1:5183
   ```

3. Take the pictures that are missing, look at them, and write the pages:

   ```bash
   node tools/gallery/shoot.mjs --missing     # or --only fr-chambord,nl-delft to take some again
   node tools/gallery/pages.mjs
   ```

`shoot.mjs` needs [Playwright](https://playwright.dev/) with Chromium and ImageMagick's `convert`; neither is a dependency of
the repository. It runs without a graphics card. A place takes a few minutes the first time: the downloads, then a
model of each building. Give a place `"buildings": false` to show its buildings as points.

The first place of a country is also its picture on the front page of the gallery.

## The camera

Every field of `camera` is optional.

| Field | Meaning | Default |
|---|---|---|
| `from` | side the camera stands on, in degrees from north | 160 |
| `tilt` | degrees above the horizon | 32 |
| `distance` | distance to the middle, in radii of the scene | 1.75 |
| `at` | point to look at: metres east, north and up of the middle | `[0, 0, 0]` |
| `hour`, `month` | solar time and month of the light | 10.3, 7 |

Keep the sun behind the camera and to one side: around 10 h for a camera in the south-east, around 15 h for one in the
south-west. Against the light the walls are black. Raise `at` and `distance` for a tower.

`node tools/gallery/pages.mjs --check` fails when a page is out of date or a picture is missing. CI runs it.
