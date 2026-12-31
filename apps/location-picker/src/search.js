// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Address search bar, over the geocoder of each enabled country (countries.js).

import { COUNTRIES } from './countries.js';

const MAX_RESULTS = 6;
const TIMEOUT_MS = 8000; // a slow service must not hold back the others

// First results of each country in turn: scores of different services do not
// compare, and a street name often exists in several countries.
export function interleave(lists, max) {
  const out = [];
  for (let i = 0; out.length < max && lists.some((l) => i < l.length); i++) {
    for (const l of lists) if (i < l.length && out.length < max) out.push(l[i]);
  }
  return out;
}

const plain = (text) => text.normalize('NFD').replace(/[\u0300-\u036f]/g, '').toLowerCase()
  .replace(/ß/g, 'ss').replace(/strasse/g, 'str').replace(/[^a-z0-9]+/g, ' ').trim();

// Fuzzy geocoders always find something. With several countries, a result that
// holds the longest word of the query goes before one that does not, and first of
// all when it has the house number too. Then the one that holds more of the words.
export function matchesFirst(results, query) {
  const words = plain(query).split(' ');
  const word = words.reduce((a, b) => (b.length > a.length ? b : a), '');
  const number = words.find((w) => /^\d/.test(w));
  const rank = (r) => {
    const label = plain(r.label);
    if (!label.includes(word)) return 2;
    return number && label.split(' ').includes(number) ? 0 : 1;
  };
  const held = (r) => {
    const label = ` ${plain(r.label)}`;
    return words.filter((w) => label.includes(` ${w}`)).length;
  };
  return [...results].sort((a, b) => rank(a) - rank(b) || held(b) - held(a));
}

async function ask({ url, parse, text }) {
  const host = new URL(url).host;
  const fail = (why) => Object.assign(new Error(why), { url });
  let res;
  try {
    res = await fetch(url, { signal: AbortSignal.timeout(TIMEOUT_MS) });
  } catch (e) {
    throw fail(`${host} unreachable: ${e?.message ?? e}`);
  }
  if (!res.ok) {
    let body = '';
    try { body = (await res.text()).slice(0, 300); } catch { /* ignore */ }
    throw fail(`HTTP ${res.status} from ${host}${body ? `: ${body}` : ''}`);
  }
  try {
    return parse(await (text ? res.text() : res.json()));
  } catch (e) {
    throw fail(`${host} answered with an unexpected format: ${e?.message ?? e}`);
  }
}

async function geocode(country, query, limit) {
  const request = COUNTRIES[country].geocode(query, limit);
  return request ? (await ask(request)).map((r) => ({ ...r, country })) : [];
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
    for (const e of failed) report(e, query);
    const results = countries.length > 1
      ? matchesFirst(interleave(ok, Infinity), query).slice(0, MAX_RESULTS)
      : interleave(ok, MAX_RESULTS);
    // Visible, not silent: the user otherwise just sees "nothing happens".
    if (failed.length > 0 && results.length === 0) renderUnavailable(failed);
    else renderResults(results);
  }

  function report(e, query) {
    console.warn('[location-picker] address search failed:', e.message);
    if (!onError) return;
    const err = new Error(e.message);
    err.code = 'GEOCODER_FAILED';
    err.detail = { url: e.url, query };
    try { onError(err); } catch { /* embedder handler */ }
  }

  // Some services only tell where a result is once it is chosen.
  async function choose(r) {
    const mine = ++seq;
    input.value = r.label;
    dropdown.classList.remove('is-active');
    let at = r;
    if (r.locate) {
      try {
        at = await ask(r.locate);
      } catch (e) {
        report(e, r.label);
        if (mine === seq) renderUnavailable([e]);
        return;
      }
      if (mine !== seq) return;
    }
    onSelect({ lat: at.lat, lon: at.lon, label: r.label });
  }

  function renderUnavailable(failed) {
    renderMessage(fr ? 'Recherche d’adresse indisponible pour le moment — cliquez sur la carte.'
                     : 'Address search is unavailable right now — click on the map instead.',
                  failed.map((e) => e.message).join('\n'));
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
        tag.textContent = r.country.slice(0, 2).toUpperCase();
        item.appendChild(tag);
      }
      // Hover background is in CSS (.dioramap-picker-search-item:hover)
      // so embedders can theme via --dioramap-picker-hover-bg.
      item.addEventListener('click', () => choose(r));
      dropdown.appendChild(item);
    }
  }

  return { input, focus: () => input.focus() };
}
