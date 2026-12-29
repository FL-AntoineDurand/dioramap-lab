// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// step-visualizer: rooftop-objects — boxes around chimneys, air conditioning
// units and the like, in purple so that they stand out from roofs (blue),
// walls (orange) and floor (green) of closed-roof-graph. Boxes that the step
// does not take for objects are in layers of their own, hidden at first.
// Record layout: ../v7-rooftop-objects.c.

import * as THREE from 'three';

const RECORD_BYTES = 80;
const KINDS = [
  { label: 'Objects', color: 0x9638c8, visible: true },
  { label: 'Roof the model missed', color: 0xf0aa28, visible: false },
  { label: 'See-through', color: 0x78c878, visible: false },
  { label: 'Objects already in the shape', color: 0xe65aaa, visible: true },
];

export function parseBoxes(u8) {
  if (!u8 || u8.byteLength < 8) return [];
  const dv = new DataView(u8.buffer, u8.byteOffset, u8.byteLength);
  if (dv.getUint32(0, true) !== 1) return [];
  const n = Math.min(dv.getUint32(4, true), Math.floor((u8.byteLength - 8) / RECORD_BYTES));
  return Array.from({ length: n }, (_, i) => {
    const at = 8 + i * RECORD_BYTES;
    const f = (k) => dv.getFloat64(at + 16 + 8 * k, true);
    return {
      id: dv.getUint32(at, true), kind: dv.getUint32(at + 4, true),
      planeId: dv.getUint32(at + 8, true), nPoints: dv.getUint32(at + 12, true),
      x: f(0), y: f(1), zBase: f(2), zTop: f(3), sizeA: f(4), sizeB: f(5), angle: f(6), height: f(7),
    };
  });
}

export function render(ctx, data) {
  if (!Array.isArray(data?.items)) {
    ctx.renderHTML('<div class="render-placeholder">rooftop-objects: expected one item per building.</div>');
    return;
  }
  const boxes = data.items.flatMap((item, building) => parseBoxes(item).map(b => ({ building, ...b })));
  ctx.renderJSON(boxes.map(b => ({
    building: b.building, kind: KINDS[b.kind]?.label ?? b.kind, points: b.nPoints,
    size_m: [b.sizeA, b.sizeB].map(v => +v.toFixed(2)), height_m: +b.height.toFixed(2),
  })));
  if (boxes.length === 0) return;
  let origin = ctx.viewer.getSceneOrigin?.();
  if (!origin) {
    origin = { x: boxes[0].x, y: boxes[0].y, z: boxes[0].zBase };
    ctx.viewer.setSceneOrigin?.(origin);
  }
  KINDS.forEach(({ label, color, visible }, kind) => {
    const mine = boxes.filter(b => b.kind === kind);
    if (mine.length === 0) return;
    ctx.render3D({
      layer: { id: `rooftop-objects/${kind}`, label: `${label} (${mine.length})`, path: ['Rooftop objects'], defaultVisible: visible },
      build: () => {
        const group = new THREE.Group();
        const box = new THREE.BoxGeometry(1, 1, 1);
        const edges = new THREE.EdgesGeometry(box);
        // Slightly in front of the shape, which carries some of the objects itself.
        const fill = new THREE.MeshBasicMaterial({
          color, transparent: true, opacity: 0.85, polygonOffset: true, polygonOffsetFactor: -1, polygonOffsetUnits: -1,
        });
        const line = new THREE.LineBasicMaterial({ color: new THREE.Color(color).multiplyScalar(0.5) });
        for (const b of mine) {
          const mesh = new THREE.Mesh(box, fill);
          mesh.position.set(b.x - origin.x, b.y - origin.y, (b.zBase + b.zTop) / 2 - origin.z);
          mesh.rotation.z = b.angle;
          mesh.scale.set(b.sizeA, b.sizeB, Math.max(0.01, b.zTop - b.zBase));
          mesh.add(new THREE.LineSegments(edges, line));
          group.add(mesh);
        }
        return { object: group, dispose: () => [box, edges, fill, line].forEach(o => o.dispose()) };
      },
    });
  });
}
