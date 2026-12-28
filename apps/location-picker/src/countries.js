// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Countries the picker knows: basemaps and address search. Keep in step with
// the engine's country providers (steps/providers/). To add a country, add an
// entry here; the rest of the picker does not name any.
//
// geocode(query, limit) → { url, parse(json) → [{ label, lon, lat }] }

const IGN_WMTS = 'https://data.geopf.fr/wmts?SERVICE=WMTS&REQUEST=GetTile&VERSION=1.0.0' +
  '&STYLE=normal&TILEMATRIXSET=PM&TILEMATRIX={z}&TILEROW={y}&TILECOL={x}';
const PDOK = 'https://service.pdok.nl';

export const COUNTRIES = {
  fr: {
    center: [2.2, 46.6],
    zoom: 6,
    extent: [-5.2, 41.3, 9.6, 51.1],
    // Plan IGN v2 street map. Replaces direct use of tile.openstreetmap.org,
    // whose tile usage policy does not allow heavy or embedded use.
    plan: {
      type: 'raster',
      tiles: [`${IGN_WMTS}&LAYER=GEOGRAPHICALGRIDSYSTEMS.PLANIGNV2&FORMAT=image/png`],
      tileSize: 256,
      maxzoom: 19,
      attribution: '&copy; IGN &mdash; Plan IGN',
    },
    ortho: {
      type: 'raster',
      tiles: [`${IGN_WMTS}&LAYER=ORTHOIMAGERY.ORTHOPHOTOS&FORMAT=image/jpeg`],
      tileSize: 256,
      maxzoom: 18,
      attribution: '&copy; IGN &mdash; BD ORTHO',
    },
    // IGN also serves imagery of the whole world, up to this map zoom. Other
    // countries' photos start there: theirs are white outside the border.
    orthoWorldMaxzoom: 12,
    geocode: (q, limit) => ({
      url: `https://api-adresse.data.gouv.fr/search/?q=${encodeURIComponent(q)}&limit=${limit}`,
      parse: (json) => (json.features ?? []).map((f) => ({
        label: f.properties.label,
        lon: f.geometry.coordinates[0],
        lat: f.geometry.coordinates[1],
      })),
    }),
  },

  nl: {
    center: [5.3, 52.2],
    zoom: 7,
    extent: [3.3, 50.75, 7.25, 53.6],
    // `bounds`: PDOK serves its own country only; drawn over the French
    // basemap when both countries are on.
    plan: {
      type: 'raster',
      tiles: [`${PDOK}/brt/achtergrondkaart/wmts/v2_0/standaard/EPSG:3857/{z}/{x}/{y}.png`],
      tileSize: 256,
      minzoom: 6,
      maxzoom: 19,
      bounds: [3.2, 50.7, 7.3, 53.7],
      attribution: '&copy; Kadaster &mdash; BRT',
    },
    ortho: {
      type: 'raster',
      tiles: [`${PDOK}/hwh/luchtfotorgb/wmts/v1_0/Actueel_orthoHR/EPSG:3857/{z}/{x}/{y}.jpeg`],
      tileSize: 256,
      minzoom: 6,
      maxzoom: 21,
      bounds: [3.2, 50.7, 7.3, 53.7],
      attribution: '&copy; Beeldmateriaal Nederland (CC BY 4.0)',
    },
    geocode: (q, limit) => ({
      url: 'https://api.pdok.nl/bzk/locatieserver/search/v3_1/free' +
           `?q=${encodeURIComponent(q)}&rows=${limit}&fl=weergavenaam,centroide_ll`,
      parse: (json) => (json.response?.docs ?? []).map((d) => {
        const m = /POINT\(([-\d.]+) ([-\d.]+)\)/.exec(d.centroide_ll ?? '');
        return m && { label: d.weergavenaam, lon: Number(m[1]), lat: Number(m[2]) };
      }).filter(Boolean),
    }),
  },
};

/** Validate a `countries` option; returns the list of known ids. */
export function resolveCountries(ids) {
  const list = [...new Set(ids)];
  for (const id of list) {
    if (!COUNTRIES[id]) {
      throw new Error(`DioramapLocationPicker: unknown country "${id}" ` +
                      `(known: ${Object.keys(COUNTRIES).join(', ')})`);
    }
  }
  if (list.length === 0) throw new Error('DioramapLocationPicker: `countries` is empty');
  return list;
}

/** Start view: a single country's own, or one that holds them all. */
export function startView(ids) {
  if (ids.length === 1) {
    const { center, zoom } = COUNTRIES[ids[0]];
    return { center, zoom };
  }
  const b = ids.map((id) => COUNTRIES[id].extent);
  const w = Math.min(...b.map((e) => e[0]));
  const s = Math.min(...b.map((e) => e[1]));
  const e = Math.max(...b.map((x) => x[2]));
  const n = Math.max(...b.map((x) => x[3]));
  return { center: [(w + e) / 2, (s + n) / 2], zoom: 5 };
}
