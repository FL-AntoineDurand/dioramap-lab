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
const BERLIN = 'https://gdi.berlin.de/services';
const VLAANDEREN = 'https://geo.api.vlaanderen.be';
// Transparent outside the region, so it can lie over the neighbours' maps.
const flemishWmts = (service, layer) => `${VLAANDEREN}/${service}/wmts?SERVICE=WMTS&VERSION=1.0.0` +
  `&REQUEST=GetTile&LAYER=${layer}&STYLE=&FORMAT=image/png&TILEMATRIXSET=GoogleMapsVL` +
  '&TILEMATRIX={z}&TILEROW={y}&TILECOL={x}';
// Transparent outside the city: jpeg-png8 answers JPEG where the tile is full.
const berlinWms = (service, layer, format) => `${BERLIN}/wms/${service}?SERVICE=WMS&VERSION=1.3.0` +
  `&REQUEST=GetMap&LAYERS=${layer}&STYLES=&CRS=EPSG:3857&WIDTH=256&HEIGHT=256&FORMAT=${format}&TRANSPARENT=true` +
  '&BBOX={bbox-epsg-3857}';

// The Berlin address service is a plain database, not a geocoder: look up
// "Hauptstr. 12a" as a street that starts with "Hauptstr" and a house number.
function berlinFilter(query) {
  const m = /^(.*?)(?:\s+(\d+)\s*([a-z])?)?(?:\s*,.*|\s+(?:\d{5}\s+)?berlin\b.*)?$/i.exec(query.trim());
  const street = m[1].replace(/str(\.|a(ss|ß)e)?$/i, 'str').replace(/[%_\\]/g, '').replace(/'/g, "''");
  const number = m[2] ? ` AND hnr=${m[2]}` : '';
  const letter = m[3] ? ` AND hnr_zusatz ILIKE '${m[3]}'` : '';
  return `str_name ILIKE '${street}%'${number}${letter}`;
}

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

  // Belgium: Flanders and Brussels, so far. The street map and the address
  // search leave Brussels out.
  be: {
    center: [4.2, 51.05],
    zoom: 8,
    extent: [2.53, 50.67, 5.92, 51.51],
    plan: {
      type: 'raster',
      tiles: [flemishWmts('GRB', 'grb_bsk')],
      tileSize: 256,
      minzoom: 8,
      maxzoom: 21,
      bounds: [2.53, 50.67, 5.92, 51.51],
      attribution: '&copy; Digitaal Vlaanderen &mdash; GRB',
    },
    ortho: {
      type: 'raster',
      tiles: [flemishWmts('OMWRGBMRVL', 'omwrgbmrvl')],
      tileSize: 256,
      minzoom: 8,
      maxzoom: 21,
      bounds: [2.53, 50.67, 5.92, 51.51],
      attribution: '&copy; Digitaal Vlaanderen &mdash; orthofoto',
    },
    geocode: (q, limit) => ({
      url: `${VLAANDEREN}/geolocation/v4/Location?q=${encodeURIComponent(q)}&c=${limit}`,
      parse: (json) => (json.LocationResult ?? []).map((r) => ({
        label: r.FormattedAddress,
        lon: r.Location.Lon_WGS84,
        lat: r.Location.Lat_WGS84,
      })),
    }),
  },

  // Germany: Berlin only, so far.
  de: {
    center: [13.4, 52.51],
    zoom: 10,
    extent: [13.08, 52.33, 13.77, 52.68],
    plan: {
      type: 'raster',
      tiles: [berlinWms('k5_farbe', 'k5_farbe', 'image/png')],
      tileSize: 256,
      minzoom: 10,
      maxzoom: 19,
      bounds: [13.08, 52.33, 13.77, 52.68],
      attribution: '&copy; Geoportal Berlin &mdash; K5',
    },
    ortho: {
      type: 'raster',
      tiles: [berlinWms('truedop_2025_sommer', 'truedop_2025_sommer_rgb', 'image/vnd.jpeg-png8')],
      tileSize: 256,
      minzoom: 10,
      maxzoom: 20,
      bounds: [13.08, 52.33, 13.77, 52.68],
      attribution: '&copy; Geoportal Berlin &mdash; TrueDOP 2025',
    },
    geocode: (q, limit) => ({
      // More than `limit`: a street without a number matches all its houses.
      url: `${BERLIN}/wfs/adressen_berlin?SERVICE=WFS&VERSION=2.0.0&REQUEST=GetFeature` +
           `&TYPENAMES=adressen_berlin:adressen_berlin&SRSNAME=EPSG:4326&COUNT=${limit * 25}` +
           '&OUTPUTFORMAT=application/json&SORTBY=str_name,hnr' +
           `&CQL_FILTER=${encodeURIComponent(berlinFilter(q))}`,
      parse: (json) => {
        const numbered = /\d/.test(q);
        const seen = new Map();
        for (const f of json.features ?? []) {
          const p = f.properties;
          const house = numbered ? ` ${p.hnr}${p.hnr_zusatz ?? ''}` : '';
          const label = `${p.str_name}${house}, ${p.plz} Berlin-${p.ort_name}`;
          const [lon, lat] = f.geometry.coordinates;
          if (!seen.has(label)) seen.set(label, { label, lon, lat });
        }
        return [...seen.values()].slice(0, limit);
      },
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
