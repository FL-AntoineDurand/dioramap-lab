# @dioramap/location-picker

A map with an address search, to choose the disc of a scene. It uses the maps, photos and address services of each
country. MapLibre is bundled in.

![Location picker](../../docs/assets/location-picker.jpg)

```bash
npm ci && npm run build   # → dist/dioramap-location-picker.*.js and .css
npm run dev               # dev page
```

```js
import { init } from '@dioramap/location-picker';

init({
  container: '#picker',
  countries: ['fr', 'nl', 'be', 'de', 'ch', 'ee', 'es', 'pl', 'us'],
  onConfirm: ({ lat, lon, radius }) => console.log(lat, lon, radius),
});
```

| Option of `init` | Meaning | Default |
|---|---|---|
| `container` | selector or element | required |
| `countries` | which maps and address searches; one region too, such as `'de-by'` or `'be-bru'` | `['fr']` |
| `radius` | metres, fixed for the visitor | 75 |
| `basemap` | `'osm'` (map), `'ortho'` (photo) or `'both'` | `'both'` |
| `center`, `zoom` | start view, `[lon, lat]` | fits `countries` |
| `minConfirmZoom` | how close the visitor must be to confirm | 17 |
| `onPick`, `onConfirm`, `onReady`, `onError` | callbacks | none |

Offer the countries that your processor covers (`--providers`). On a page with a strict CSP, allow the hosts listed per country in
[CHANGELOG.md](CHANGELOG.md), and `worker-src blob:`. Known gaps of the address searches are there too. Countries live in
[`src/countries.js`](src/countries.js).
