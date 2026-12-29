// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Address search bar, over the geocoder of each enabled country (countries.js).

import { COUNTRIES } from './countries.js';

const MAX_RESULTS = 6;

// First results of each country in turn: scores of different services do not
// compare, and a street name often exists in several countries.
export function interleave(lists, max) {
  const out = [];
  for (let i = 0; out.length < max && lists.some((l) => i < l.length); i++) {
    for (const l of lists) if (i < l.length && out.length < max) out.push(l[i]);
  }
  return out;
}

async function geocode(country, query, limit) {
  const { url, parse } = COUNTRIES[country].geocode(query, limit);
  const host = new URL(url).host;
  const fail = (why) => Object.assign(new Error(why), { url });
  let res;
  try {
    res = await fetch(url);
  } catch (e) {
    throw fail(`${host} unreachable: ${e?.message ?? e}`);
  }
  if (!res.ok) {
    let body = '';
    try { body = (await res.text()).slice(0, 300); } catch { /* ignore */ }
    throw fail(`HTTP ${res.status} from ${host}${body ? `: ${body}` : ''}`);
  }
  try {
    return parse(await res.json()).map((r) => ({ ...r, country }));
  } catch (e) {
    throw fail(`${host} answered with an unexpected format: ${e?.message ?? e}`);
  }
}

/**
 * Create a search bar overlay inside containerEl.
 * On result select, calls onSelect({ lat, lon, label }).
 */
export function createSearch(containerEl, { countries, onSelect, onError }) {
  const fr = /^fr\b/i.test((typeof document !== 'undefined' && document.documentElement?.lang) ||
                           (typeof navigator !== 'undefined' && navigator.language) || '');
  const wrapper = document.createElement('div');
  wrapper.className = 'dioramap-picker-search';

  const input = document.createElement('input');
  input.type = 'text';
  input.placeholder = 'Search address…';
  input.className = 'dioramap-picker-search-input';

  const dropdown = document.createElement('div');
  dropdown.className = 'dioramap-picker-search-dropdown';

  wrapper.appendChild(input);
  wrapper.appendChild(dropdown);
  containerEl.appendChild(wrapper);

  let debounceTimer = null;

  input.addEventListener('input', () => {
    clearTimeout(debounceTimer);
    const q = input.value.trim();
    if (q.length < 3) { dropdown.classList.remove('is-active'); return; }
    debounceTimer = setTimeout(() => fetchResults(q), 300);
  });

  input.addEventListener('keydown', (e) => {
    if (e.key === 'Escape') {
      dropdown.classList.remove('is-active');
      input.blur();
    }
  });

  let seq = 0;
  async function fetchResults(query) {
    const mine = ++seq;
    const limit = countries.length > 1 ? 4 : 5;
    const settled = await Promise.allSettled(countries.map((c) => geocode(c, query, limit)));
    if (mine !== seq) return;
    const ok = settled.filter((s) => s.status === 'fulfilled').map((s) => s.value);
    const failed = settled.filter((s) => s.status === 'rejected').map((s) => s.reason);
    for (const e of failed) {
      console.warn('[location-picker] address search failed:', e.message);
      if (!onError) continue;
      const err = new Error(e.message);
      err.code = 'GEOCODER_FAILED';
      err.detail = { url: e.url, query };
      try { onError(err); } catch { /* embedder handler */ }
    }
    const results = interleave(ok, MAX_RESULTS);
    // Visible, not silent: the user otherwise just sees "nothing happens".
    if (failed.length > 0 && results.length === 0) {
      renderMessage(fr ? 'Recherche d’adresse indisponible pour le moment — cliquez sur la carte.'
                       : 'Address search is unavailable right now — click on the map instead.',
                    failed.map((e) => e.message).join('\n'));
      return;
    }
    renderResults(results);
  }

  function renderMessage(text, title) {
    dropdown.innerHTML = '';
    const item = document.createElement('div');
    item.className = 'dioramap-picker-search-item is-message';
    item.textContent = text;
    if (title) item.title = title;
    dropdown.appendChild(item);
    dropdown.classList.add('is-active');
  }

  function renderResults(results) {
    if (results.length === 0) {
      renderMessage(fr ? 'Aucune adresse trouvée' : 'No address found');
      return;
    }
    dropdown.innerHTML = '';
    dropdown.classList.add('is-active');

    for (const r of results) {
      const item = document.createElement('div');
      item.textContent = r.label;
      item.className = 'dioramap-picker-search-item';
      if (countries.length > 1) {
        const tag = document.createElement('span');
        tag.className = 'dioramap-picker-search-country';
        tag.textContent = r.country.toUpperCase();
        item.appendChild(tag);
      }
      // Hover background is in CSS (.dioramap-picker-search-item:hover)
      // so embedders can theme via --dioramap-picker-hover-bg.
      item.addEventListener('click', () => {
        input.value = r.label;
        dropdown.classList.remove('is-active');
        onSelect({ lat: r.lat, lon: r.lon, label: r.label });
      });
      dropdown.appendChild(item);
    }
  }

  return { input, focus: () => input.focus() };
}
