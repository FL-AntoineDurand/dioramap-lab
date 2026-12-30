// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Reads docs/gallery/places.json and fills in the default camera.
import { readFileSync } from 'node:fs';

// from: degrees from north, where the camera stands. tilt: degrees above the horizon.
// distance: in radii of the scene. at: metres east, north and up of the middle.
// hour: solar time. The sun is behind the camera to one side, or the scene looks dark.
const CAMERA = { from: 160, tilt: 32, distance: 1.75, at: [0, 0, 0], month: 7, hour: 10.3 };

// buildings: draw them as textured models where there is a good one (false: points only).

export const file = new URL('../../docs/gallery/places.json', import.meta.url);

export const countries = () => JSON.parse(readFileSync(file, 'utf8'));

export const places = () => countries()
  .flatMap((c) => c.regions.flatMap((r) => r.places))
  .map((p) => ({ radius: 100, buildings: true, ...p, camera: { ...CAMERA, ...p.camera } }));
