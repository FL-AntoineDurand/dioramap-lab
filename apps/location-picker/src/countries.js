// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Countries the picker knows: basemaps and address search. Keep in step with
// the engine's country providers (steps/providers/). To add a country, add an
// entry here; the rest of the picker does not name any.
//
// `opaque`: the tiles are black across the border, so they go under those of the others.
//
// geocode(query, limit) → { url, parse(json) → [{ label, lon, lat }] }, or null
// when the service cannot look up such a query. With `text: true`, parse gets the
// answer as text. A result may have `locate`, { url, parse(json) → { lon, lat } },
// instead of a place: it is asked when the result is chosen.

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

const GEOSN = 'https://geodienste.sachsen.de';
const saxonWms = (service, layers) => `${GEOSN}/${service}/guest?SERVICE=WMS&VERSION=1.3.0` +
  `&REQUEST=GetMap&LAYERS=${layers}&STYLES=&CRS=EPSG:3857&WIDTH=512&HEIGHT=512&FORMAT=image/png` +
  '&TRANSPARENT=true&BBOX={bbox-epsg-3857}';

// Its ready-made tiles (WMTS) are opaque across the border: these are not.
const spanishWms = (service, layer) => `https://www.ign.es/wms-inspire/${service}?SERVICE=WMS&VERSION=1.3.0` +
  `&REQUEST=GetMap&LAYERS=${layer}&STYLES=&CRS=EPSG:3857&WIDTH=512&HEIGHT=512&FORMAT=image/png` +
  '&TRANSPARENT=true&BBOX={bbox-epsg-3857}';
const CARTOCIUDAD = 'https://www.cartociudad.es/geocoder/api/geocoder';

const polishPhotos = {
  type: 'raster',
  tiles: ['https://mapy.geoportal.gov.pl/wss/service/PZGIK/ORTO/WMTS/StandardResolution?SERVICE=WMTS' +
          '&REQUEST=GetTile&VERSION=1.0.0&LAYER=ORTOFOTOMAPA&STYLE=default&FORMAT=image/jpeg' +
          '&TILEMATRIXSET=EPSG:3857&TILEMATRIX=EPSG:3857:{z}&TILEROW={y}&TILECOL={x}'],
  tileSize: 256,
  minzoom: 5,
  maxzoom: 18,
  bounds: [14.07, 49.0, 24.2, 54.9],
  attribution: '&copy; <a href="https://www.geoportal.gov.pl">GUGiK</a>',
};

// The place of a Polish address, or a town: many share a name, so the county tells them apart.
export function polishPlaces(json) {
  return Object.values(json.results ?? {}).filter((r) => r.x && r.y).map((r) => ({
    label: [
      [r.street || r.city, r.number].filter(Boolean).join(' '),
      r.street || r.number ? [r.code, r.city].filter(Boolean).join(' ') : r.commune,
      r.county === r.city ? null : r.county,
    ].filter(Boolean).join(', '),
    lon: Number(r.x),
    lat: Number(r.y),
  }));
}

const BRANDENBURG = 'https://isk.geobasis-bb.de';

const SAARLAND = 'https://geoportal.saarland.de';
const saarlandWms = (service, layer, format) => `${SAARLAND}/freewms/${service}?SERVICE=WMS` +
  `&VERSION=1.3.0&REQUEST=GetMap&LAYERS=${layer}&STYLES=&CRS=EPSG:3857&WIDTH=512&HEIGHT=512` +
  `&FORMAT=image/${format}&TRANSPARENT=true&BBOX={bbox-epsg-3857}`;

// The address service of Saarland knows all of Germany and cannot be told to look
// in one state only: `inState` picks its places that have a postcode.
function germanSearch(query, limit, inState) {
  return {
    url: `${SAARLAND}/mapbender/geoportal/gaz_geom_mobile.php?outputFormat=json&resultTarget=web` +
         `&searchEPSG=4326&maxResults=50&searchText=${encodeURIComponent(query)}`,
    parse: (json) => {
      const wanted = query.trim().toLowerCase();
      const isWanted = (p) => p.label.replace(/^\d{5} /, '').toLowerCase() === wanted;
      const places = germanPlaces(json.geonames ?? [], inState);
      // "Rothenburg ob der Tauber": the town, then its streets.
      return [...places.filter(isWanted), ...places.filter((p) => !isWanted(p))].slice(0, limit);
    },
  };
}

export function germanPlaces(geonames, inState) {
  const places = geonames.map((g) => ({
    label: g.title.replace(/ \((Haus|Ort|Straße)\)$/, ''),
    lon: (Number(g.minx) + Number(g.maxx)) / 2,
    lat: (Number(g.miny) + Number(g.maxy)) / 2,
    postcode: /\b\d{5}\b/.exec(g.title)?.[0] ?? '',
    town: / \(Ort\)$/.test(g.title),
  }));
  const here = places.filter((p) => p.postcode && inState(p));
  // A whole town, "München", has no postcode; its parts do: "80686 München - Laim".
  const isHere = (name) => here.some((p) => p.town &&
    p.label.replace(/^\d{5} /, '').replace(/ - .*$/, '') === name);
  return places
    .filter((p) => (p.postcode ? here.includes(p) : p.town && isHere(p.label)))
    .map(({ label, lon, lat }) => ({ label, lon, lat }));
}

const nrwWms = (service, layer) => `https://www.wms.nrw.de/geobasis/${service}?SERVICE=WMS` +
  `&VERSION=1.3.0&REQUEST=GetMap&LAYERS=${layer}&STYLES=&CRS=EPSG:3857&WIDTH=512&HEIGHT=512` +
  '&FORMAT=image/png&TRANSPARENT=true&BBOX={bbox-epsg-3857}';

const xmlText = (s) => s.replace(/[<>&'"]/g, (c) => `&#${c.charCodeAt(0)};`);

const palatinateWms = (layer) => `https://geo4.service24.rlp.de/wms/${layer}.fcgi?SERVICE=WMS` +
  `&VERSION=1.3.0&REQUEST=GetMap&LAYERS=${layer}&STYLES=&CRS=EPSG:3857&WIDTH=512&HEIGHT=512` +
  '&FORMAT=image/png&TRANSPARENT=true&BBOX={bbox-epsg-3857}';

// "Bundesplatz 3 <b>3011 Bern</b>" → the text alone.
const htmlText = (s) => new DOMParser().parseFromString(s, 'text/html').body.textContent;

// Transparent far from the border.
const swissWms = (layer) => 'https://wms.geo.admin.ch/?SERVICE=WMS&VERSION=1.3.0&REQUEST=GetMap' +
  `&LAYERS=${layer}&STYLES=&CRS=EPSG:3857&WIDTH=512&HEIGHT=512&FORMAT=image/png&TRANSPARENT=true` +
  '&BBOX={bbox-epsg-3857}';

// "Hauptstr. 12a, 01445 Radebeul" → street, number and town. The Saxon service
// is the land register: it takes seconds without a house number.
export function saxonQuery(query) {
  const m = /^(.*?\S)\s+(\d+)\s*([a-z])?(?:[\s,]+(?:\d{5}\s*)?(\D*))?$/i.exec(query.trim());
  if (!m) return null;
  return {
    street: m[1].replace(/(s)tr(\.|asse)?$/i, '$1traße'),
    number: m[2] + (m[3] ?? '').toLowerCase(),
    town: (m[4] ?? '').trim(),
  };
}

// "Hauptstr. 12a, 03051 Cottbus" → house number, or the street without one. A
// record reads "Hauptstraße 12 A, 03051 Cottbus  (OT Kiekebusch)".
export function brandenburgSearch(query) {
  const like = (property, text) => '<fes:PropertyIsLike wildCard="*" singleChar="?" escapeChar="!"' +
    ` matchCase="false"><fes:ValueReference>app:${property}</fes:ValueReference>` +
    `<fes:Literal>${xmlText(text.replace(/[*?!]/g, ''))}*</fes:Literal></fes:PropertyIsLike>`;
  const equals = (property, text) => '<fes:PropertyIsEqualTo matchCase="false">' +
    `<fes:ValueReference>app:${property}</fes:ValueReference>` +
    `<fes:Literal>${xmlText(text)}</fes:Literal></fes:PropertyIsEqualTo>`;
  const text = query.trim();
  const m = /^(.*?\S)\s+(\d+)\s*([a-z])?(?:[\s,]+(\d{5})?\s*(\D*))?$/i.exec(text) ??
    /^([^,]*[^,\s])()()(?:\s*,\s*(\d{5})?\s*(\D*))?$/.exec(text);
  if (!m) return null;
  const [, street, number, letter, postcode, town] = m;
  const tests = [
    like('strassenname', street.replace(/(s)tr(\.|asse)?$/i, '$1traße')),
    equals('land', '12'), // 11: Berlin, without town names
  ];
  if (number) tests.push(equals('hausnummer', number));
  if (letter) tests.push(equals('hausnummernzusatz', letter));
  if (postcode) tests.push(equals('postleitzahl', postcode));
  if (town?.trim()) tests.push(like('ortsnamePost', town.trim()));
  return {
    type: number ? 'app:Hauskoordinaten' : 'app:Strassen',
    filter: '<fes:Filter xmlns:fes="http://www.opengis.net/fes/2.0" ' +
      `xmlns:app="http://www.deegree.org/app"><fes:And>${tests.join('')}</fes:And></fes:Filter>`,
  };
}

function saxonFilter({ street, number, town }) {
  const like = (property, text) => '<fes:PropertyIsLike wildCard="*" singleChar="?" escapeChar="!">' +
    `<fes:ValueReference>ave:${property}</fes:ValueReference>` +
    `<fes:Literal>${xmlText(text)}</fes:Literal></fes:PropertyIsLike>`;
  const clean = (text) => text.replace(/[*?!]/g, '');
  const address = like('lagebeztxt', `${clean(street)} ${number}*`);
  return '<fes:Filter xmlns:fes="http://www.opengis.net/fes/2.0" ' +
    'xmlns:ave="http://repository.gdi-de.org/schemas/adv/produkt/alkis-vereinfacht/2.0">' +
    (town ? `<fes:And>${address}${like('gemeinde', `*${clean(town)}*`)}</fes:And>` : address) +
    '</fes:Filter>';
}

const estonianTms = (layer) => `https://tiles.maaamet.ee/tm/tms/1.0.0/${layer}@GMC/{z}/{x}/{y}.png`;

// "Pikk 10, Tallinn" → street, number and place. The Estonian service is the
// list of cadastral units: "Pikk tn 10", with the kind of street abbreviated.
export function estonianQuery(query) {
  const [address, ...rest] = query.trim().split(',');
  const m = /^(.*?\S)\s+(\d+\s*[a-z]?)(?=\s|$)(.*)$/i.exec(address.trim());
  const kind = (s) => s.replace(/\s+tänav$/i, ' tn').replace(/\s+maantee$/i, ' mnt')
    .replace(/\s+puiestee$/i, ' pst');
  return {
    street: kind(m ? m[1] : address.trim()),
    number: m ? m[2].replace(/\s/g, '') : '',
    place: (rest.join(' ') || (m ? m[3] : '')).replace(/\d{5}/, '').trim(),
  };
}

// A corner house has several addresses, "Jakobi tn 1 // Ülikooli tn 18 // 18a":
// the one asked for, or undefined.
export function estonianAddress(all, isStreet, number) {
  let street = '';
  for (const part of all.split(' // ')) {
    if (!/^\d/.test(part)) street = part.replace(/\s+\d+[a-z]?$/i, '');
    const address = /^\d/.test(part) ? `${street} ${part}` : part;
    if (isStreet(address) && number.test(address)) return address;
  }
  return undefined;
}

function estonianFilter({ street, number, place }) {
  const clean = (s) => s.replace(/[%_\\]/g, '').replace(/'/g, "''");
  const near = place &&
    ` AND (ov_nimi ILIKE '${clean(place)}%' OR ay_nimi ILIKE '${clean(place)}%')`;
  return `l_aadress ILIKE '%${clean(street)}%${number}%'${near}`;
}

const brusselsPhotos = {
  type: 'raster',
  tiles: [flemishWmts('OMWRGBMRVL', 'omwrgbmrvl')],
  tileSize: 256,
  minzoom: 6,
  maxzoom: 21,
  bounds: [4.24, 50.76, 4.49, 50.92],
  attribution: '&copy; Digitaal Vlaanderen &mdash; orthofoto',
};

// "Rue Royale 15, 1000 Bruxelles" or "15 rue Royale" → street and number, in
// French or in Dutch.
export function brusselsQuery(query) {
  const address = query.trim().split(',')[0].trim();
  const after = /^(.*?\S)\s+(\d+[a-z]?)(?:\s+(?:\d{4}\s+)?\D*)?$/i.exec(address);
  const before = /^(\d+[a-z]?)\s+(.*\S)$/i.exec(address);
  if (after) return { street: after[1], number: after[2] };
  if (before) return { street: before[2], number: before[1] };
  return { street: address, number: '' };
}

function brusselsFilter({ street, number }) {
  // `_` is any one letter: the service compares accents wrongly.
  const text = street.replace(/[%_\\]/g, '').replace(/'|[^ -~]/g, '_');
  return `(STRNAMEFRE ILIKE '%${text}%' OR STRNAMEDUT ILIKE '%${text}%')` +
    (number && ` AND POLICENUM ILIKE '${number}'`);
}

const USGS = 'https://basemap.nationalmap.gov/arcgis/rest/services';
const usgsTiles = (service) => ({
  type: 'raster',
  tiles: [`${USGS}/${service}/MapServer/tile/{z}/{y}/{x}`],
  tileSize: 256,
  maxzoom: 16,
  bounds: [-125, 24.3, -66.8, 49.5],
  attribution: 'USGS The National Map',
});

// "350 5th Ave, New York, NY 10118" → number, words of the street, town, ZIP
// code. The American service is the list of buildings, with addresses written in
// many ways: "5TH AVENUE", "5 AVE". Only the words that hardly vary are kept.
// Without a town or a ZIP code it would search the whole country, and gives up.
export function americanQuery(query) {
  const zip = /\b(\d{5})(?:-\d{4})?\s*$/.exec(query.trim());
  const text = zip ? query.trim().slice(0, zip.index) : query.trim();
  const [address, town = ''] = text.split(',').map((s) => s.trim());
  const m = /^(\d+)\s+(.*\S)$/.exec(address);
  if (!m || !(zip || town)) return null;
  const varies = new RegExp('^(n|s|e|w|ne|nw|se|sw|north|south|east|west|northeast|northwest|' +
    'southeast|southwest|street|st|avenue|ave|road|rd|drive|dr|boulevard|blvd|lane|ln|court|ct|' +
    'place|pl|parkway|pkwy|highway|hwy|terrace|ter|circle|cir|square|sq)$', 'i');
  const words = m[2].replace(/[.%_'\\]/g, ' ').split(/\s+/).filter(Boolean);
  const kept = words.filter((w) => !varies.test(w))
    .map((w) => w.replace(/^(\d+)(st|nd|rd|th)$/i, '$1'));
  return {
    number: m[1],
    words: (kept.length ? kept : words).map((w) => w.toUpperCase()),
    town: town.toUpperCase(),
    zip: zip ? zip[1] : '',
  };
}

function americanFilter({ number, words, town, zip }) {
  const place = zip ? `PROP_ZIP='${zip}'` : `PROP_CITY='${town.replace(/'/g, "''")}'`;
  return `${place} AND PROP_ADDR LIKE '${number} %${words.join('%')}%'`;
}

// The filter also finds 85th Street for "5".
const hasWords = (address, words) => words.every((w) => new RegExp(
  `(^|[^A-Z0-9])${w}${/^\d+$/.test(w) ? '(ST|ND|RD|TH)?($|[^A-Z0-9])' : ''}`, 'i').test(address));

const titleCase = (s) => s.toLowerCase().replace(/(^|[\s-])[a-z]/g, (c) => c.toUpperCase());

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

  // Belgium, too, is mapped by region; 'be' stands for both (REGIONS). The photos
  // of Flanders include Brussels, its street map and address search do not.
  'be-vlg': {
    center: [4.2, 51.05],
    zoom: 8,
    extent: [2.53, 50.67, 5.92, 51.51],
    plan: {
      type: 'raster',
      tiles: [flemishWmts('GRB', 'grb_bsk')],
      tileSize: 256,
      minzoom: 6,
      maxzoom: 21,
      bounds: [2.53, 50.67, 5.92, 51.51],
      attribution: '&copy; Digitaal Vlaanderen &mdash; GRB',
    },
    ortho: {
      type: 'raster',
      tiles: [flemishWmts('OMWRGBMRVL', 'omwrgbmrvl')],
      tileSize: 256,
      minzoom: 6,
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

  // Brussels. No street map: the photos stand in for it.
  'be-bru': {
    center: [4.36, 50.845],
    zoom: 12,
    extent: [4.24, 50.76, 4.49, 50.92],
    plan: brusselsPhotos,
    ortho: brusselsPhotos,
    geocode: (q, limit) => {
      const wanted = brusselsQuery(q);
      return {
        url: 'https://geoservices-vector.irisnet.be/geoserver/urbisvector/wfs?SERVICE=WFS&VERSION=2.0.0' +
             '&REQUEST=GetFeature&TYPENAMES=urbisvector:AddressNumbers&SRSNAME=EPSG:4326' +
             `&COUNT=${limit * 25}&OUTPUTFORMAT=application/json` +
             '&PROPERTYNAME=STRNAMEFRE,STRNAMEDUT,POLICENUM,ZIPCODE,MUNNAMEFRE,MUNNAMEDUT,geom' +
             `&CQL_FILTER=${encodeURIComponent(brusselsFilter(wanted))}`,
        parse: (json) => {
          const seen = new Map(); // every flat of a house is listed
          for (const f of json.features ?? []) {
            const p = f.properties;
            const dutch = p.STRNAMEDUT?.toLowerCase().includes(wanted.street.toLowerCase());
            const [street, town] = dutch ? [p.STRNAMEDUT, p.MUNNAMEDUT] : [p.STRNAMEFRE, p.MUNNAMEFRE];
            const label = `${street}${wanted.number && ` ${p.POLICENUM}`}, ${p.ZIPCODE} ${town}`;
            const [lon, lat] = f.geometry.coordinates;
            if (!seen.has(label)) seen.set(label, { label, lon, lat });
          }
          return [...seen.values()].slice(0, limit);
        },
      };
    },
  },

  ee: {
    center: [25.3, 58.65],
    zoom: 7,
    extent: [21.7, 57.5, 28.25, 59.75],
    plan: {
      type: 'raster',
      tiles: [estonianTms('kaart')],
      scheme: 'tms',
      tileSize: 256,
      minzoom: 6,
      maxzoom: 18,
      bounds: [21.7, 57.5, 28.25, 59.75],
      attribution: '&copy; Maa- ja Ruumiamet',
    },
    ortho: {
      type: 'raster',
      tiles: [estonianTms('foto')],
      scheme: 'tms',
      tileSize: 256,
      minzoom: 7,
      maxzoom: 18,
      bounds: [21.7, 57.5, 28.25, 59.75],
      attribution: '&copy; Maa- ja Ruumiamet',
    },
    geocode: (q, limit) => {
      const wanted = estonianQuery(q);
      return {
        // More than `limit`: the filter also finds number 107 for 10.
        url: 'https://gsavalik.envir.ee/geoserver/wfs?SERVICE=WFS&VERSION=2.0.0&REQUEST=GetFeature' +
             `&TYPENAMES=kataster:ky_aadress&SRSNAME=EPSG:4326&COUNT=${limit * 10}` +
             '&OUTPUTFORMAT=application/json&PROPERTYNAME=l_aadress,ay_nimi,ov_nimi,geom' +
             `&CQL_FILTER=${encodeURIComponent(estonianFilter(wanted))}`,
        parse: (json) => {
          const start = (text) => text.toLowerCase().startsWith(wanted.street.toLowerCase());
          const number = new RegExp(`\\s${wanted.number}(?!\\d)`, 'i');
          return (json.features ?? [])
            .map((f) => ({ ...f, address: estonianAddress(f.properties.l_aadress, start, number) }))
            .filter((f) => f.geometry && f.address)
            .sort((a, b) => a.address.length - b.address.length)
            .slice(0, limit)
            .map(({ geometry, properties, address }) => {
              const { ay_nimi: part, ov_nimi: town } = properties;
              const ring = geometry.coordinates.flat(geometry.type === 'MultiPolygon' ? 2 : 1);
              const middle = (k) => {
                const c = ring.map((point) => point[k]);
                return (Math.min(...c) + Math.max(...c)) / 2;
              };
              const label = [...new Set([address, part, town])].filter(Boolean).join(', ');
              return { label, lon: middle(0), lat: middle(1) };
            });
        },
      };
    },
  },

  // United States, without Alaska and Hawaii
  us: {
    center: [-96, 38.5],
    zoom: 4,
    extent: [-125, 24.3, -66.8, 49.5],
    plan: usgsTiles('USGSTopo'),
    ortho: usgsTiles('USGSImageryOnly'),
    geocode: (q, limit) => {
      const wanted = americanQuery(q);
      return wanted && {
        url: 'https://services2.arcgis.com/FiaPA4ga0iQKduv3/ArcGIS/rest/services/USA_Structures_View' +
             '/FeatureServer/0/query?outFields=PROP_ADDR,PROP_CITY,PROP_ST,PROP_ZIP,LONGITUDE,LATITUDE' +
             `&returnGeometry=false&resultRecordCount=${limit * 10}&f=json` +
             `&where=${encodeURIComponent(americanFilter(wanted))}`,
        parse: (json) => {
          if (!json.features) throw new Error(json.error?.message ?? 'not a list of buildings');
          const seen = new Map(); // a house and its garage share an address
          for (const { attributes: a } of json.features) {
            if (!hasWords(a.PROP_ADDR.replace(/^\d+/, ''), wanted.words)) continue;
            const town = [a.PROP_CITY && titleCase(a.PROP_CITY), a.PROP_ST].filter(Boolean).join(', ');
            const label = `${titleCase(a.PROP_ADDR)}, ${town} ${a.PROP_ZIP ?? ''}`.trim();
            if (!seen.has(label)) seen.set(label, { label, lon: a.LONGITUDE, lat: a.LATITUDE });
          }
          return [...seen.values()].slice(0, limit);
        },
      };
    },
  },

  // Germany is mapped state by state; 'de' stands for all of them (REGIONS).
  'de-be': {
    center: [13.4, 52.51],
    zoom: 10,
    extent: [13.08, 52.33, 13.77, 52.68],
    plan: {
      type: 'raster',
      tiles: [berlinWms('k5_farbe', 'k5_farbe', 'image/png')],
      tileSize: 256,
      minzoom: 6,
      maxzoom: 19,
      bounds: [13.08, 52.33, 13.77, 52.68],
      attribution: '&copy; Geoportal Berlin &mdash; K5',
    },
    ortho: {
      type: 'raster',
      tiles: [berlinWms('truedop_2025_sommer', 'truedop_2025_sommer_rgb', 'image/vnd.jpeg-png8')],
      tileSize: 256,
      minzoom: 6,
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

  // Brandenburg. Its services draw Berlin too.
  'de-bb': {
    center: [13.2, 52.4],
    zoom: 6.6,
    extent: [11.26, 51.35, 14.78, 53.57],
    plan: {
      type: 'raster',
      tiles: [`${BRANDENBURG}/mapproxy/basemapde-bebb_wmts/wmts/1.0.0/` +
              'basemap_bebb_farbe_3857-basemap_grid_3857/{z}-{x}-{y}/tile'],
      tileSize: 512,
      minzoom: 5,
      maxzoom: 18,
      bounds: [11.26, 51.35, 14.78, 53.57],
      attribution: '&copy; GeoBasis-DE / LGB, BKG &mdash; basemap.de',
    },
    ortho: {
      type: 'raster',
      tiles: [`${BRANDENBURG}/mapproxy/dop20c/service/wms?SERVICE=WMS&VERSION=1.3.0&REQUEST=GetMap` +
              '&LAYERS=bebb_dop20c&STYLES=&CRS=EPSG:3857&WIDTH=512&HEIGHT=512&FORMAT=image/png' +
              '&TRANSPARENT=true&BBOX={bbox-epsg-3857}'],
      tileSize: 512,
      minzoom: 5,
      maxzoom: 20,
      bounds: [11.26, 51.35, 14.78, 53.57],
      attribution: '&copy; GeoBasis-DE / LGB',
    },
    geocode: (q, limit) => {
      const wanted = brandenburgSearch(q);
      return wanted && {
        url: `${BRANDENBURG}/ows/gazetteer_wfs?SERVICE=WFS&VERSION=2.0.0&REQUEST=GetFeature` +
             `&TYPENAMES=${wanted.type}&COUNT=${limit}&FILTER=${encodeURIComponent(wanted.filter)}`,
        text: true,
        parse: (gml) => {
          const doc = new DOMParser().parseFromString(gml, 'text/xml');
          if (!doc.getElementsByTagNameNS('*', 'FeatureCollection').length) {
            throw new Error('not a feature collection');
          }
          return [...doc.getElementsByTagNameNS('*', wanted.type.replace('app:', ''))].map((place) => {
            const text = (name) => place.getElementsByTagNameNS('*', name)[0]?.textContent ?? '';
            const [south, west] = text('lowerCorner').split(' ').map(Number);
            const [north, east] = text('upperCorner').split(' ').map(Number);
            return {
              label: text('geographicIdentifier').replace(/\s+/g, ' ').replace(' ,', ',').trim(),
              lon: (west + east) / 2,
              lat: (south + north) / 2,
            };
          });
        },
      };
    },
  },

  // Saxony
  'de-sn': {
    center: [13.4, 51.05],
    zoom: 8,
    extent: [11.87, 50.17, 15.04, 51.69],
    plan: {
      type: 'raster',
      tiles: [saxonWms('wms_geosn_webatlas-sn', 'Vegetation,Siedlung,Gewaesser,Verkehr,' +
                       'Administrative_Einheiten,Beschriftung')],
      tileSize: 512,
      minzoom: 5,
      maxzoom: 19,
      bounds: [11.87, 50.17, 15.04, 51.69],
      attribution: '&copy; Geodaten Sachsen',
    },
    ortho: {
      type: 'raster',
      tiles: [saxonWms('wms_geosn_dop-rgb', 'sn_dop_020')],
      tileSize: 512,
      minzoom: 5,
      maxzoom: 20,
      bounds: [11.87, 50.17, 15.04, 51.69],
      attribution: '&copy; Geodaten Sachsen',
    },
    geocode: (q, limit) => {
      const wanted = saxonQuery(q);
      return wanted && {
        url: `${GEOSN}/aaa/public_alkis/vereinf/wfs?SERVICE=WFS&VERSION=2.0.0&REQUEST=GetFeature` +
             `&TYPENAMES=ave:Flurstueck&SRSNAME=urn:ogc:def:crs:EPSG::4258&COUNT=${limit * 4}` +
             `&FILTER=${encodeURIComponent(saxonFilter(wanted))}`,
        text: true,
        parse: (gml) => {
          const out = [];
          const doc = new DOMParser().parseFromString(gml, 'text/xml');
          if (!doc.getElementsByTagNameNS('*', 'FeatureCollection').length) {
            throw new Error('not a feature collection');
          }
          for (const parcel of doc.getElementsByTagNameNS('*', 'Flurstueck')) {
            const text = (name) => parcel.getElementsByTagNameNS('*', name)[0]?.textContent ?? '';
            // The filter also finds number 127 for 12.
            const address = text('lagebeztxt');
            if (new RegExp(` ${wanted.number}\\d`, 'i').test(address)) continue;
            const v = text('posList').trim().split(/\s+/).map(Number);
            const middle = (k) => {
              const c = v.filter((_, i) => i % 2 === k);
              return (Math.min(...c) + Math.max(...c)) / 2;
            };
            out.push({
              label: `${address.replace(/, Ortsteil.*/, '')}, ${text('gemeinde').replace(/^Stadt /, '')}`,
              lon: middle(1),
              lat: middle(0),
            });
          }
          return out.slice(0, limit);
        },
      };
    },
  },

  // Saarland
  'de-sl': {
    center: [6.95, 49.38],
    zoom: 9,
    extent: [6.35, 49.11, 7.41, 49.65],
    plan: {
      type: 'raster',
      tiles: [saarlandWms('karte_sl', 'atkissl', 'png')],
      tileSize: 512,
      minzoom: 5,
      maxzoom: 13, // closer views of the service show roads only
      bounds: [6.35, 49.11, 7.41, 49.65],
      attribution: '&copy; GeoBasis DE/LVGL-SL',
    },
    ortho: {
      type: 'raster',
      tiles: [saarlandWms('truedop', 'sl_dop20_rgb', 'png')],
      tileSize: 512,
      minzoom: 5,
      maxzoom: 20,
      bounds: [6.35, 49.11, 7.41, 49.65],
      attribution: '&copy; GeoBasis DE/LVGL-SL',
    },
    geocode: (q, limit) => germanSearch(q, limit, (p) => /^66/.test(p.postcode) &&
      !/Pfalz/.test(p.label) && p.lon > 6.35 && p.lon < 7.41 && p.lat < 49.65),
  },

  // Bavaria. It has no open address search of its own.
  'de-by': {
    center: [11.4, 48.95],
    zoom: 6.3,
    extent: [8.97, 47.27, 13.85, 50.57],
    plan: {
      type: 'raster',
      tiles: ['https://wmtsod1.bayernwolke.de/wmts/by_webkarte/smerc/{z}/{x}/{y}'],
      tileSize: 256,
      minzoom: 6,
      maxzoom: 19,
      bounds: [8.97, 47.27, 13.85, 50.57],
      attribution: '&copy; Bayerische Vermessungsverwaltung',
    },
    ortho: {
      type: 'raster',
      tiles: ['https://geoservices.bayern.de/od/wms/dop/v1/dop20?SERVICE=WMS&VERSION=1.3.0' +
              '&REQUEST=GetMap&LAYERS=by_dop20c&STYLES=&CRS=EPSG:3857&WIDTH=512&HEIGHT=512' +
              '&FORMAT=image/png&TRANSPARENT=true&BBOX={bbox-epsg-3857}'],
      tileSize: 512,
      minzoom: 6,
      maxzoom: 20,
      bounds: [8.97, 47.27, 13.85, 50.57],
      attribution: '&copy; Bayerische Vermessungsverwaltung',
    },
    geocode: (q, limit) => germanSearch(q, limit, (p) =>
      /^(63[7-9]|8[0-7]|881[3-7]|89[2-4]|9[0-6]|97[0-7]|978[0-5])/.test(p.postcode)),
  },

  // Rhineland-Palatinate
  'de-rp': {
    center: [7.4, 49.95],
    zoom: 7,
    extent: [6.11, 48.96, 8.52, 50.95],
    plan: {
      type: 'raster',
      tiles: [palatinateWms('rp_dtk25')],
      tileSize: 512,
      minzoom: 5,
      maxzoom: 17,
      bounds: [6.11, 48.96, 8.52, 50.95],
      attribution: '&copy; GeoBasis-DE / LVermGeoRP',
    },
    ortho: {
      type: 'raster',
      tiles: [palatinateWms('rp_dop20')],
      tileSize: 512,
      minzoom: 5,
      maxzoom: 20,
      bounds: [6.11, 48.96, 8.52, 50.95],
      attribution: '&copy; GeoBasis-DE / LVermGeoRP',
    },
    geocode: (q, limit) => germanSearch(q, limit, (p) => new RegExp('^(51598|53(4|5[0-7])|5[46]|' +
      '55(?!246|252)|57[56]|65(391|558|582|62[3-9])|66(4[89]|50|8[4-9]|9)|67|76(7[2-9]|8))')
      .test(p.postcode)),
  },

  // North Rhine-Westphalia
  'de-nw': {
    center: [7.55, 51.45],
    zoom: 7,
    extent: [5.86, 50.31, 9.47, 52.54],
    plan: {
      type: 'raster',
      tiles: [nrwWms('wms_nw_dtk', 'nw_dtk_col')],
      tileSize: 512,
      minzoom: 5,
      maxzoom: 16, // closer views of the service are the land register, with gaps
      bounds: [5.86, 50.31, 9.47, 52.54],
      attribution: '&copy; Geobasis NRW, GeoBasis-DE / BKG (dl-de/by-2-0)',
    },
    ortho: {
      type: 'raster',
      tiles: [nrwWms('wms_nw_dop', 'nw_dop_rgb')],
      tileSize: 512,
      minzoom: 5,
      maxzoom: 20,
      bounds: [5.86, 50.31, 9.47, 52.54],
      attribution: '&copy; Geobasis NRW',
    },
    geocode: (q, limit) => germanSearch(q, limit, (p) => new RegExp('^(3[23]|344|376(7|88|9)|4[0-7]|' +
      '48(1|2|3|4(29|3|77|85|93|96)|5[69]|6|7)|49(4[79]|5)|5[0-23789]|51|53)').test(p.postcode) &&
      !/^(51598|53(4|5[0-7])|57[56])/.test(p.postcode)),
  },

  // Switzerland and Liechtenstein
  ch: {
    center: [8.23, 46.8],
    zoom: 7,
    extent: [5.95, 45.81, 10.5, 47.81],
    plan: {
      type: 'raster',
      tiles: [swissWms('ch.swisstopo.pixelkarte-farbe')],
      tileSize: 512,
      minzoom: 5,
      // Beyond, a more detailed map takes over, blank across the border.
      maxzoom: 15,
      bounds: [5.95, 45.81, 10.5, 47.81],
      attribution: '&copy; swisstopo',
    },
    ortho: {
      type: 'raster',
      tiles: [swissWms('ch.swisstopo.swissimage-product')],
      tileSize: 512,
      minzoom: 7,
      maxzoom: 20,
      bounds: [5.95, 45.81, 10.5, 47.81],
      attribution: '&copy; swisstopo',
    },
    geocode: (q, limit) => ({
      url: 'https://api3.geo.admin.ch/rest/services/api/SearchServer?type=locations&sr=4326' +
           `&origins=address,zipcode,gg25&limit=${limit}&searchText=${encodeURIComponent(q)}`,
      // "fuzzy": nothing matches, and these are guesses, however far off.
      parse: (json) => (json.fuzzy ? [] : json.results ?? []).map(({ attrs }) => ({
        label: htmlText(attrs.label).replace(' # ', ' '),
        lon: attrs.lon,
        lat: attrs.lat,
      })),
    }),
  },

  // Spain
  es: {
    center: [-3.7, 40.0],
    zoom: 5,
    extent: [-18.3, 27.5, 4.4, 43.9],
    plan: {
      type: 'raster',
      tiles: [spanishWms('ign-base', 'IGNBaseTodo-nofondo')],
      tileSize: 512,
      minzoom: 4,
      maxzoom: 19,
      bounds: [-18.3, 27.5, 4.4, 43.9],
      attribution: 'CC BY 4.0 <a href="https://www.scne.es">scne.es</a>',
    },
    ortho: {
      type: 'raster',
      tiles: [spanishWms('pnoa-ma', 'OI.OrthoimageCoverage')],
      tileSize: 512,
      minzoom: 4,
      maxzoom: 19,
      bounds: [-18.3, 27.5, 4.4, 43.9],
      attribution: 'PNOA CC BY 4.0 <a href="https://www.scne.es">scne.es</a>',
    },
    geocode: (q, limit) => ({
      url: `${CARTOCIUDAD}/candidates?no_process=municipio,provincia,comunidad%20autonoma` +
           `&limit=${limit}&q=${encodeURIComponent(q)}`,
      // Only addresses and named places come with coordinates.
      parse: (json) => json.map((r) => ({
        label: r.address.replace(/\s+/g, ' '),
        lon: r.lng,
        lat: r.lat,
        ...(r.lat || r.lng ? {} : {
          locate: {
            url: `${CARTOCIUDAD}/find?type=${r.type}&id=${r.id}&q=${encodeURIComponent(r.address)}`,
            parse: ({ lng, lat }) => ({ lon: lng, lat }),
          },
        }),
      })),
    }),
  },

  // Poland. Its street maps are not offered in this projection: the photos stand in.
  pl: {
    center: [19.2, 52.0],
    zoom: 5.4,
    extent: [14.07, 49.0, 24.2, 54.9],
    opaque: true,
    plan: polishPhotos,
    ortho: polishPhotos,
    geocode: (q) => ({
      url: `https://services.gugik.gov.pl/uug/?request=GetAddress&srid=4326&address=${encodeURIComponent(q)}`,
      parse: polishPlaces,
    }),
  },
};

/** Names that stand for several entries above. */
const REGIONS = { be: ['be-vlg', 'be-bru'], de: ['de-be', 'de-bb', 'de-sn', 'de-sl', 'de-by', 'de-rp', 'de-nw'] };

/** Validate a `countries` option; returns the list of known ids. */
export function resolveCountries(ids) {
  const list = [...new Set(ids.flatMap((id) => REGIONS[id] ?? id))];
  for (const id of list) {
    if (!COUNTRIES[id]) {
      throw new Error(`DioramapLocationPicker: unknown country "${id}" ` +
                      `(known: ${[...Object.keys(COUNTRIES), ...Object.keys(REGIONS)].join(', ')})`);
    }
  }
  if (list.length === 0) throw new Error('DioramapLocationPicker: `countries` is empty');
  return list;
}

/** Start view: a single country's own, or one that holds them all. On two
    continents, the first one's: the middle would be an ocean. */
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
  if (e - w > 60) return startView(ids.slice(0, 1));
  // The width of the world is 512 pixels at zoom 0; a map is about 900 wide.
  const zoom = Math.floor(Math.log2((360 / (e - w)) * (900 / 512)));
  return { center: [(w + e) / 2, (s + n) / 2], zoom: Math.min(8, Math.max(3, zoom)) };
}
