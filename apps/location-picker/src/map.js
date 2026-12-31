// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// MapLibre map initialization with each country's street map and orthophoto
// basemaps (countries.js).

import * as maplibregl from 'maplibre-gl';
import { COUNTRIES } from './countries.js';
import { installMaplibreWorker } from './maplibre-worker.js';

/**
 * Create the MapLibre map inside the given container div.
 * Returns { map, mapDiv, setBasemap }.
 */
export function createMap(containerEl, { center, zoom, basemap, countries }) {
  const mapDiv = document.createElement('div');
  mapDiv.className = 'dioramap-picker-map';
  containerEl.style.position = 'relative';
  containerEl.appendChild(mapDiv);

  const { sources, layers } = buildStyle(basemap, countries);

  installMaplibreWorker();
  const map = new maplibregl.Map({
    container: mapDiv,
    style: {
      version: 8,
      sources,
      layers,
    },
    center,
    zoom,
  });

  map.addControl(new maplibregl.NavigationControl({ showCompass: true }), 'top-right');
  map.addControl(new maplibregl.ScaleControl(), 'bottom-left');

  function setBasemap(mode) {
    const { sources: s, layers: l } = buildStyle(mode, countries);
    map.setStyle({
      version: 8,
      sources: s,
      layers: l,
    });
  }

  return { map, mapDiv, setBasemap };
}

// `basemap` keeps accepting 'osm' as an alias of 'plan' for compatibility.
function buildStyle(basemap, countries) {
  const sources = {};
  const layers = [];
  const world = Math.max(0, ...countries.map((id) => COUNTRIES[id].orthoWorldMaxzoom ?? 0));
  const opaqueFirst = [...countries].sort((a, b) => !!COUNTRIES[b].opaque - !!COUNTRIES[a].opaque);
  const add = (kind, maxzoom) => {
    for (const id of opaqueFirst) {
      const name = `${id}-${kind}`;
      sources[name] = COUNTRIES[id][kind];
      const minzoom = kind === 'ortho' && !COUNTRIES[id].orthoWorldMaxzoom ? world : 0;
      layers.push({ id: `${name}-tiles`, type: 'raster', source: name, minzoom, maxzoom });
    }
  };
  if (basemap === 'plan' || basemap === 'osm' || basemap === 'both') add('plan', 22);
  if (basemap === 'ortho' || basemap === 'both') add('ortho', 20);
  return { sources, layers };
}
