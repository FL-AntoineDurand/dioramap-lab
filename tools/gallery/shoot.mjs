// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Takes the pictures of docs/gallery from the viewer's dev page. See README.md here.
//
//   node tools/gallery/shoot.mjs [--only id,id] [--workers 2] [--missing] [--out dir]
import { createRequire } from 'node:module';
import { existsSync, mkdirSync } from 'node:fs';
import { execFileSync } from 'node:child_process';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { places } from './places.mjs';

const root = resolve(dirname(fileURLToPath(import.meta.url)), '../..');
const args = process.argv.slice(2);
const opt = (name, fallback) => (args.includes(name) ? args[args.indexOf(name) + 1] : fallback);
const out = resolve(opt('--out', join(root, 'docs/gallery/img')));
const page = opt('--page', 'http://127.0.0.1:5183/');
const only = opt('--only', '')?.split(',').filter(Boolean);
const TIMEOUT = 1_200_000;

// Playwright is not a dependency of the repository: take the one that is installed.
const { chromium } = createRequire(join(process.cwd(), 'x.js'))('playwright');

let todo = places().filter((p) => !only.length || only.includes(p.id));
if (args.includes('--missing')) todo = todo.filter((p) => !existsSync(join(out, `${p.id}.jpg`)));
mkdirSync(out, { recursive: true });

const browser = await chromium.launch({
  args: ['--use-angle=swiftshader', '--enable-unsafe-swiftshader', '--ignore-gpu-blocklist'],
});

// Runs in the page: hide the controls (the credits stay), set the sun and the camera.
function frame({ lon, radius, camera: c }) {
  for (const s of ['#models-panel', '.dioramap-controls', '.dioramap-compass']) {
    document.querySelectorAll(s).forEach((e) => { e.style.display = 'none'; });
  }
  const viewer = window.__viewer;
  const { sceneCtx, sceneState } = viewer._viewer;
  sceneState.visibility.setVisible('parcels', false);
  const utcMinutes = Math.round((c.hour - lon / 15) * 60);     // c.hour is solar time
  viewer.setSunTime(new Date(Date.UTC(2026, c.month - 1, 10, 0, utcMinutes)));
  const [az, tilt, d] = [c.from * Math.PI / 180, c.tilt * Math.PI / 180, radius * c.distance];
  const [x, y, z] = c.at;
  sceneCtx.controls.target.set(x, y, z);
  sceneCtx.activeCamera.position.set(
    x + Math.sin(az) * Math.cos(tilt) * d, y + Math.cos(az) * Math.cos(tilt) * d, z + Math.sin(tilt) * d);
  sceneCtx.controls.update();
  sceneCtx.invalidate();
}

async function shoot(place) {
  const tab = await browser.newPage({ viewport: { width: 1200, height: 750 } });
  const png = join(out, `${place.id}.png`);
  try {
    const query = `?lat=${place.lat}&lon=${place.lon}&radius=${place.radius}${place.buildings ? '&buildings=1' : ''}`;
    await tab.goto(page + query, { timeout: TIMEOUT, waitUntil: 'commit' });
    await tab.waitForFunction(() => {
      const card = document.querySelector('.dioramap-loading-overlay');
      if (card?.classList.contains('is-error')) throw new Error(card.innerText.slice(0, 300));
      const visible = !!card?.classList.contains('is-visible');
      window.__loading ||= visible;
      // The note stays while buildings are being modelled.
      const modelling = !!document.querySelector('.dioramap-loading-note');
      return window.__viewer && window.__loading && !visible && !modelling;
    }, null, { timeout: TIMEOUT, polling: 500 });
    await tab.waitForTimeout(3000);
    // Building models come after the scene, with a note on the page until the last one.
    await tab.waitForFunction(() => !document.querySelector('.dioramap-loading-note'), null,
      { timeout: TIMEOUT, polling: 500 });
    await tab.evaluate(frame, place);
    await tab.waitForTimeout(3000);
    await tab.screenshot({ path: png, timeout: TIMEOUT });
    execFileSync('convert', [png, '-quality', '80', '-interlace', 'Plane', png.replace('.png', '.jpg')]);
    execFileSync('rm', [png]);
    console.log('ok  ', place.id);
  } catch (e) {
    process.exitCode = 1;
    console.log('FAIL', place.id, String(e).split('\n').slice(0, 3).join(' '));
  }
  await tab.close();
}

await Promise.all(Array.from({ length: Number(opt('--workers', 2)) }, async () => {
  while (todo.length) await shoot(todo.shift());
}));
await browser.close();
