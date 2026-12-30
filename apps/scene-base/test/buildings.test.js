// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Building models: decoder, geometry, and leaving out the points they replace.

import assert from 'node:assert/strict';
import * as THREE from 'three';
import { decodeArtifact, decodePreview } from '../../protocol/src/artifact-decoder.js';
import { registerPointMesh, setReplacedPoints } from '../src/scene/replaced-points.js';
import { buildGeometry, flagsOf, lightenGain } from '../src/viz/buildings.viz.js';

// One record of building-model-format.h.
function record({ status = 0, corners = [], rings = [], origin = [0, 0, 0] }) {
  const indices = rings.flatMap((r) => r.ids);
  const len = Math.ceil((64 + 4 * corners.length + 16 * rings.length + 4 * indices.length) / 8) * 8;
  const buf = new ArrayBuffer(len);
  const dv = new DataView(buf);
  [len, 1, status, 123].forEach((v, i) => dv.setUint32(4 * i, v, true));
  dv.setFloat32(16, 0.9, true);
  [corners.length / 3, rings.length, indices.length].forEach((v, i) => dv.setUint32(20 + 4 * i, v, true));
  origin.forEach((v, i) => dv.setFloat64(32 + 8 * i, v, true));
  let o = 64;
  for (const c of corners) { dv.setFloat32(o, c, true); o += 4; }
  let first = 0;
  for (const r of rings) {
    [r.face, r.kind, first, r.ids.length].forEach((v, i) => dv.setUint32(o + 4 * i, v, true));
    o += 16;
    first += r.ids.length;
  }
  for (const i of indices) { dv.setUint32(o, i, true); o += 4; }
  return new Uint8Array(buf);
}
const join = (...parts) => new Uint8Array(parts.flatMap((p) => [...p])).buffer;

const ROOF = 1, WALL = 2, FLOOR = 3, HOLE = 0x20;
// A 10 x 10 roof at height 5 with a 2 x 2 hole, one wall in the south, the floor.
const house = record({
  origin: [1000, 2000, 50],
  corners: [0, 0, 5, 10, 0, 5, 10, 10, 5, 0, 10, 5, 4, 4, 5, 4, 6, 5, 6, 6, 5, 6, 4, 5, 0, 0, 0, 10, 0, 0, 10, 10, 0, 0, 10, 0],
  rings: [
    { face: 7, kind: ROOF, ids: [0, 1, 2, 3] },
    { face: 7, kind: ROOF | HOLE, ids: [4, 5, 6, 7] },
    { face: 8, kind: WALL, ids: [8, 9, 1, 0] },
    { face: 9, kind: FLOOR, ids: [11, 10, 9, 8] },
  ],
});
const area = (g, group) => {
  const p = g.getAttribute('position');
  const v = (i) => new THREE.Vector3().fromBufferAttribute(p, i);
  let sum = 0;
  const normal = new THREE.Vector3();
  for (let i = group.start; i < group.start + group.count; i += 3) {
    const n = v(i + 1).sub(v(i)).cross(v(i + 2).sub(v(i)));
    sum += n.length() / 2;
    normal.add(n);
  }
  return [sum, normal.normalize()];
};

// Decoder
const decoded = decodeArtifact(4, 'building-models', join(house, record({ status: 2, origin: [1, 2, 3] })));
assert.equal(decoded.n, 2);
assert.equal(decoded.models[0].status, 'ok');
assert.deepEqual(decoded.models[0].faces.map((f) => [f.kind, f.outline.length, f.holes.length]),
  [['roof', 4, 1], ['wall', 4, 0], ['floor', 4, 0]]);
assert.equal(decoded.models[1].status, 'too-large');
assert.equal(decoded.models[1].faces, undefined);
assert.equal(decodeArtifact(4, 'building-models', new ArrayBuffer(0)).n, 0);
const broken = house.slice();
new DataView(broken.buffer).setUint32(28, 1e6, true); // more indices than bytes
assert.throws(() => decodeArtifact(4, 'building-models', broken.buffer), /bad record/);
new DataView(broken.buffer).setUint32(4, 2, true);
assert.throws(() => decodeArtifact(4, 'building-models', broken.buffer), /version 2/);
assert.equal(decodeArtifact(10, 'modelled-flags', new Uint8Array([0, 1, 1]).buffer).n_items, 3);

// Pieces sent before the end: records as they are, and ids instead of flags
assert.equal(decodePreview(4, 'building-models', house.slice().buffer).models[0].status, 'ok');
const pieces = [[5, 1], [], [1, 2]].map((ids) => decodePreview(10, 'modelled-flags', new Uint32Array(ids).buffer).ids);
assert.deepEqual([...flagsOf(pieces)], [0, 1, 1, 0, 0, 1]);
assert.equal(flagsOf([]).length, 0);

// Geometry: areas, side that faces out, place in the photo
const g = buildGeometry(decoded.models, { x: 990, y: 1990, z: 40 }, [900, 1900, 1100, 2100], [1, -2]);
const [roofArea, up] = area(g, g.groups[0]);
const [wallArea, south] = area(g, g.groups[1]);
assert.ok(Math.abs(roofArea - 96) < 1e-3, `roof ${roofArea}`);
assert.ok(up.z > 0.999);
assert.ok(Math.abs(wallArea - 50) < 1e-3);
assert.ok(south.y < -0.999);
const p = g.getAttribute('position');
const uv = g.getAttribute('uv');
for (let i = 0; i < g.groups[0].count; i++) {
  assert.ok(Math.abs(uv.getX(i) - (p.getX(i) + 990 - 1 - 900) / 200) < 1e-6);
  assert.ok(Math.abs(uv.getY(i) - (p.getY(i) + 1990 + 2 - 1900) / 200) < 1e-6);
  assert.equal(p.getZ(i), 15);
}
assert.equal(buildGeometry([{ origin: [0, 0, 0] }], { x: 0, y: 0, z: 0 }, [0, 0, 1, 1], [0, 0]), null);

// Shadows are lightened, the rest of the photo is left alone. The raster starts at the bottom.
const gain = lightenGain([100, 100, 100, 255, 20, 20, 20, 255], 1, 2, Array(3).fill([40 / 255, 100 / 255]));
assert.ok(Math.abs(gain[0] - 1) < 1e-6);
assert.ok(Math.abs(gain[1] - 44 / 24) < 1e-6);

// Replaced points, whichever comes first
for (const meshFirst of [true, false]) {
  let drawn = 0;
  const viewer = { invalidate: () => { drawn++; } };
  const points = [1, 2, 4, 5, 7]; // laser points behind the instances
  const flags = new Uint8Array([1, 1, 0, 1, 0, 1, 0, 0]);
  const mesh = new THREE.InstancedMesh(new THREE.BufferGeometry(), undefined, points.length);
  points.forEach((id, k) => mesh.setMatrixAt(k, new THREE.Matrix4().makeTranslation(id, 0, 0)));
  const shown = () => Array.from({ length: mesh.count }, (_, k) => mesh.instanceMatrix.array[16 * k + 12]).sort();
  let forget;
  if (meshFirst) forget = registerPointMesh(viewer, mesh, points);
  setReplacedPoints(viewer, flags);
  if (!meshFirst) forget = registerPointMesh(viewer, mesh, points);
  assert.deepEqual(shown(), [2, 4, 7]);
  assert.equal(drawn, 1);
  setReplacedPoints(viewer, null);
  assert.deepEqual(shown(), points);
  setReplacedPoints(viewer, flags);
  assert.deepEqual(shown(), [2, 4, 7]);
  setReplacedPoints(viewer, new Uint8Array([0, 1, 1])); // shorter than the points: the rest stays
  assert.deepEqual(shown(), [4, 5, 7]);
  setReplacedPoints(viewer, new Uint8Array(8).fill(1));
  assert.equal(mesh.count, 0);
  forget();
  setReplacedPoints(viewer, null);
  assert.equal(mesh.count, 0);
}
console.log('buildings: ok');
