// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Writes docs/gallery/*.md from docs/gallery/places.json.
//
//   node tools/gallery/pages.mjs            write the pages
//   node tools/gallery/pages.mjs --check    fail if a page is out of date or a picture is missing (CI)
import { existsSync, readFileSync, readdirSync, writeFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { countries } from './places.mjs';

const dir = resolve(dirname(fileURLToPath(import.meta.url)), '../../docs/gallery');
const HEAD = '<!-- Written by tools/gallery/pages.mjs from places.json: change that file, not this one. -->\n';
const LIMITS = '../plan/PLAN-PROVIDERS.md#12-after-the-netherlands-the-archive-germany-and-what-blocks-others';

const cell = (href, img, text) =>
  `<td width="50%" valign="top"><a href="${href}"><img src="img/${img}.jpg" alt="${text.alt}"></a><br><sub>${text.html}</sub></td>`;

const grid = (cells) => {
  const rows = [];
  for (let i = 0; i < cells.length; i += 2) rows.push(`<tr>\n${cells.slice(i, i + 2).join('\n')}\n</tr>`);
  return `<table>\n${rows.join('\n')}\n</table>\n`;
};

const placeCell = (p) => cell(`img/${p.id}.jpg`, p.id, {
  alt: p.title,
  html: `<b>${p.title}</b><br>${p.lat}, ${p.lon}, radius ${p.radius ?? 100} m`,
});

function facts(r) {
  const rows = [['Laser survey', r.survey], ['Points per m²', r.density], ['Other layers', r.layers]];
  return `| | |\n|---|---|\n${rows.filter(([, v]) => v).map(([k, v]) => `| ${k} | ${v} |`).join('\n')}\n${r.note ? `\n${r.note}\n` : ''}`;
}

function countryPage(c) {
  const one = c.regions.length === 1;
  const parts = [HEAD, `# ${c.name}\n`, `[All countries](README.md)\n`];
  if (c.intro) parts.push(`${c.intro}\n`);
  for (const r of c.regions) {
    if (!one) parts.push(`## ${r.name}\n`);
    parts.push(facts(r), grid(r.places.map(placeCell)));
  }
  parts.push(`Licences and credits: [DATA-LICENSE.md](../../DATA-LICENSE.md). Known limits: [provider notes](${LIMITS}).\n`);
  return parts.join('\n');
}

function index(all) {
  const n = all.flatMap((c) => c.regions.flatMap((r) => r.places)).length;
  const cells = all.map((c) => {
    const places = c.regions.flatMap((r) => r.places);
    const regions = c.regions.length > 1 ? `: ${c.regions.map((r) => r.name).join(', ')}` : '';
    return cell(`${c.id}.md`, places[0].id, {
      alt: `${c.name}: ${places[0].title}`,
      html: `<b><a href="${c.id}.md">${c.name}</a></b>${regions} (${places.length} places)<br>${places[0].title}`,
    });
  });
  return [HEAD, '# Gallery\n',
    `${n} places, each built from open data with \`viewer-buildings\` and drawn by the viewer as it comes, without
retouching. Only the camera and the time of day were chosen, and the controls and parcel lines hidden.
Buildings are [textured models](../plan/PLAN-BUILDING-MODELS.md) (\`buildings: true\` in the viewer, off by default). Trees,
ground, and the buildings without a good model, such as the largest ones, are laser points coloured by the aerial
photo; Mont Saint-Michel, Rocamadour and the Atomium are shown as points only. The area around the scene is the photo laid over a coarse terrain.\n`,
    grid(cells),
    `## Data

| Country | Region | Laser survey | Points per m² | Id for \`--providers\` |
|---|---|---|---|---|
${all.flatMap((c) => c.regions.map((r) => `| [${c.name}](${c.id}.md) | ${r.name === c.name ? '' : r.name} | ${r.survey} | ${r.density} | \`${r.provider}\` |`)).join('\n')}

Known limits of each: [provider notes](${LIMITS}). Licences: [DATA-LICENSE.md](../../DATA-LICENSE.md).
`,
    `## See them in 3D

Start the server and the viewer page ([Quickstart](../../README.md#quickstart)), and put the
numbers of a place in the address: \`http://127.0.0.1:5183/?lat=47.6161&lon=1.517&radius=150\`.

To add a place or a country: [tools/gallery](../../tools/gallery/README.md).\n`,
  ].join('\n');
}

const all = countries();
const pages = new Map([['README.md', index(all)], ...all.map((c) => [`${c.id}.md`, countryPage(c)])]);
const problems = [];
const ids = all.flatMap((c) => c.regions.flatMap((r) => r.places.map((p) => p.id)));
for (const id of ids) if (!existsSync(join(dir, 'img', `${id}.jpg`))) problems.push(`no picture: img/${id}.jpg`);
if (new Set(ids).size !== ids.length) problems.push('an id is used twice');
for (const f of existsSync(join(dir, 'img')) ? readdirSync(join(dir, 'img')) : []) {
  if (!ids.includes(f.replace(/\.jpg$/, ''))) problems.push(`picture of no place: img/${f}`);
}
for (const [name, text] of pages) {
  const path = join(dir, name);
  if (!process.argv.includes('--check')) writeFileSync(path, text);
  else if (!existsSync(path) || readFileSync(path, 'utf8') !== text) problems.push(`out of date: ${name}`);
}
problems.forEach((p) => console.error(p));
process.exitCode = problems.length ? 1 : 0;
