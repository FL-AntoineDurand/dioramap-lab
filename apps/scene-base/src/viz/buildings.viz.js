// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// buildings.viz.js — building models in place of their laser points.
//
// Reads:
//   building-models               faces of each building (steps/buildings/building-model-format.h)
//   modelled-flags                AK_POINT_COLUMN U8×1 — 1 = a model stands for this point
//   ortho-rgb-jpeg                aerial photo of the scene, about 0.15 m a pixel
//   deshadowed-ortho-rgb-rasters  the same photo at 0.5 m, with the shadows lightened
//   ortho-surround-jpeg           coarse photo of the area, for the end of a building that reaches
//                                 past the scene
//   coreg-offset                  OPAQUE_JSON {offsetX, offsetY} — laser minus photo, metres
//   canonical-location, scene-origin
//
// Roofs get the photo, seen straight from above. Walls are not in it and get one
// plaster colour. Both are lit by the sun of the scene and cast shadows.
//
// While the Buildings layer is on, the points that the models stand for are left
// out (scene/replaced-points.js). Turning it off brings them back.
//
// On a first visit the processor sends each building when it is ready, minutes
// before the whole artifacts. preview() draws what came so far, and render()
// replaces it. Both may be called more than once with the same ctx.

import * as THREE from 'three';
import { setEdlOptIn } from '../scene/create-scene.js';
import { setReplacedPoints } from '../scene/replaced-points.js';

export const meta = {
  name: 'Buildings (textured models)',
  requires: [
    'building-models', 'modelled-flags', 'ortho-rgb-jpeg', 'deshadowed-ortho-rgb-rasters',
    'ortho-surround-jpeg', 'coreg-offset', 'canonical-location', 'scene-origin',
  ],
  // Of these, pieces come before the whole: preview().
  previews: ['building-models', 'modelled-flags'],
  pipelines: '*',
  default: true,
};

const LAYER = 'buildings';
const WALL_COLOUR = 0xd8d0c2;
const MAX_LIGHTEN = 3; // of a shadow in the photo
const SURROUND_M = 1200; // side of ortho-surround-jpeg, around the same middle (elevation-surround.viz.js)

export function render(ctx, decoded) {
  return show(ctx, decoded, decoded['building-models']?.models, decoded['modelled-flags']?.data);
}

/**
 * The buildings that are ready so far.
 * @param {Object} decoded  what meta.requires lists, without meta.previews
 * @param {Object<string, Object[]>} pieces  per name of meta.previews, all pieces since the start
 *        of the run: {models} and {ids} of the points they replace
 */
export function preview(ctx, decoded, pieces) {
  const models = (pieces['building-models'] ?? []).flatMap((p) => p.models);
  return show(ctx, decoded, models, flagsOf((pieces['modelled-flags'] ?? []).map((p) => p.ids)));
}

/** One flag per point, up to the last flagged one. */
export function flagsOf(lists) {
  let n = 0;
  for (const ids of lists) for (const id of ids) if (id >= n) n = id + 1;
  const flags = new Uint8Array(n);
  for (const ids of lists) for (const id of ids) flags[id] = 1;
  return flags;
}

const scenes = new WeakMap(); // ctx → promise of what start() returns

async function show(ctx, decoded, models, flags) {
  const origin = decoded['scene-origin']?.json;
  const bbox = decoded['canonical-location']?.json?.bbox_l93;
  if (!origin || !bbox || !flags || !models || !decoded['ortho-rgb-jpeg']?.bytes) return;
  const shift = decoded['coreg-offset']?.json ?? {};
  const geometry = buildGeometry(models, origin, bbox, [shift.offsetX || 0, shift.offsetY || 0]);
  if (!geometry) return;
  let scene = scenes.get(ctx);
  if (!scene) scenes.set(ctx, (scene = start(ctx, decoded, bbox)));
  scene = await scene;
  if (scene) scene.set(geometry, flags);
  else geometry.dispose();
}

// The photo and the materials, once. Resolves to null when there is nothing to draw on.
async function start(ctx, decoded, bbox) {
  const jpeg = decoded['ortho-rgb-jpeg'].bytes;
  let gone = false;
  ctx.onCleanup(() => { gone = true; });
  let texture;
  let around;
  try {
    texture = await roofTexture(jpeg, decoded['deshadowed-ortho-rgb-rasters']);
    around = await roofTexture(decoded['ortho-surround-jpeg'].bytes, null);
  } catch (err) {
    console.warn('[buildings] no photo for the roofs, keeping the points', err);
    return null;
  }
  if (gone) { texture.dispose(); around.dispose(); return null; }
  texture.anisotropy = ctx.viewer?.renderer?.capabilities?.getMaxAnisotropy?.() ?? 1;

  // Shadows from the far side of a building: its lit side then has no stripes.
  const common = { roughness: 0.9, metalness: 0, side: THREE.DoubleSide, shadowSide: THREE.BackSide };
  const roof = new THREE.MeshStandardMaterial({ ...common, map: texture });
  roof.onBeforeCompile = (shader) => {
    shader.uniforms.uAround = { value: around };
    shader.uniforms.uAroundScale = { value: new THREE.Vector2((bbox[2] - bbox[0]) / SURROUND_M, (bbox[3] - bbox[1]) / SURROUND_M) };
    shader.fragmentShader = shader.fragmentShader
      .replace('#include <common>', `#include <common>
        uniform sampler2D uAround;
        uniform vec2 uAroundScale;`)
      .replace('#include <map_fragment>', `
        vec2 edge = min(vMapUv, 1.0 - vMapUv);
        diffuseColor *= mix(texture2D(uAround, (vMapUv - 0.5) * uAroundScale + 0.5), texture2D(map, vMapUv),
                            smoothstep(0.0, 0.01, min(edge.x, edge.y)));`);
  };
  const wall = new THREE.MeshStandardMaterial({ ...common, color: WALL_COLOUR });
  const mesh = new THREE.Mesh(new THREE.BufferGeometry(), [roof, wall]);
  let flags = null;
  mesh.name = 'building-models';
  mesh.castShadow = true;
  mesh.receiveShadow = true;
  // Same outlines as the points. Without it, the outlines of points behind a
  // building are drawn over it.
  setEdlOptIn(mesh);
  ctx.render3D({ kind: 'mesh', object: mesh, layer: { id: LAYER, label: 'Buildings', defaultVisible: true } });

  const sync = () => {
    if (!gone) setReplacedPoints(ctx.viewer, mesh.visible ? flags : null);
  };
  ctx.sceneState?.addEventListener('visibility-changed', sync);
  ctx.sceneState?.addEventListener('subtree-changed', sync);
  ctx.onCleanup(() => {
    ctx.sceneState?.removeEventListener('visibility-changed', sync);
    ctx.sceneState?.removeEventListener('subtree-changed', sync);
    setReplacedPoints(ctx.viewer, null);
    roof.dispose();
    wall.dispose();
    texture.dispose();
    around.dispose();
    mesh.geometry.dispose();
  });
  return {
    set(geometry, replaced) {
      if (gone) { geometry.dispose(); return; }
      mesh.geometry.dispose();
      mesh.geometry = geometry;
      flags = replaced;
      sync();
    },
  };
}

/**
 * All models as one geometry in the frame of the scene: group 0 roofs, group 1 walls.
 * uv is the place in the photo. Returns null without any face.
 */
export function buildGeometry(models, origin, bbox, shift) {
  const parts = { roof: [], wall: [] }; // x, y, z per corner of each triangle
  const normals = { roof: [], wall: [] };
  for (const m of models) {
    if (!m.faces) continue;
    const at = [m.origin[0] - origin.x, m.origin[1] - origin.y, m.origin[2] - origin.z];
    for (const f of m.faces) {
      if (f.kind === 'floor') continue;
      const n = newellNormal(m.corners, f.outline);
      if (!n) continue;
      const into = f.kind === 'wall' ? 'wall' : 'roof';
      for (const c of triangulate(m.corners, f, n)) {
        parts[into].push(m.corners[3 * c] + at[0], m.corners[3 * c + 1] + at[1], m.corners[3 * c + 2] + at[2]);
        normals[into].push(n[0], n[1], n[2]);
      }
    }
  }
  const nRoof = parts.roof.length / 3;
  const nWall = parts.wall.length / 3;
  if (nRoof + nWall === 0) return null;
  const position = new Float32Array(parts.roof.concat(parts.wall));
  const uv = new Float32Array(2 * (nRoof + nWall));
  const [x0, y0, x1, y1] = bbox;
  for (let i = 0; i < nRoof; i++) {
    uv[2 * i] = (position[3 * i] + origin.x - shift[0] - x0) / (x1 - x0);
    uv[2 * i + 1] = (position[3 * i + 1] + origin.y - shift[1] - y0) / (y1 - y0);
  }
  const g = new THREE.BufferGeometry();
  g.setAttribute('position', new THREE.BufferAttribute(position, 3));
  g.setAttribute('normal', new THREE.BufferAttribute(new Float32Array(normals.roof.concat(normals.wall)), 3));
  g.setAttribute('uv', new THREE.BufferAttribute(uv, 2));
  g.addGroup(0, nRoof, 0);
  g.addGroup(nRoof, nWall, 1);
  return g;
}

function newellNormal(corners, ring) {
  let x = 0, y = 0, z = 0;
  for (let i = 0; i < ring.length; i++) {
    const a = 3 * ring[i], b = 3 * ring[(i + 1) % ring.length];
    x += (corners[a + 1] - corners[b + 1]) * (corners[a + 2] + corners[b + 2]);
    y += (corners[a + 2] - corners[b + 2]) * (corners[a] + corners[b]);
    z += (corners[a] - corners[b]) * (corners[a + 1] + corners[b + 1]);
  }
  const len = Math.hypot(x, y, z);
  return len > 1e-6 ? [x / len, y / len, z / len] : null;
}

// Corner ids of the triangles of a face, counter-clockwise around n.
function triangulate(corners, face, n) {
  // Leave out the axis that n points along most, keeping the turning sense.
  const [ax, ay, az] = n.map(Math.abs);
  let u, v, up;
  if (az >= ax && az >= ay) [u, v, up] = [0, 1, n[2]];
  else if (ax >= ay) [u, v, up] = [1, 2, n[0]];
  else [u, v, up] = [2, 0, n[1]];
  const flat = (ring) => ring.map((c) => new THREE.Vector2(corners[3 * c + u], corners[3 * c + v]));
  const ids = [face.outline, ...face.holes].flat();
  const out = [];
  for (const [a, b, c] of THREE.ShapeUtils.triangulateShape(flat(face.outline), face.holes.map(flat))) {
    out.push(ids[a], ids[b], ids[c]);
  }
  // earcut gives one turning sense whatever the ring's: check the first triangle.
  if (out.length) {
    const p = (k, d) => corners[3 * out[k] + d];
    const turn = (p(1, u) - p(0, u)) * (p(2, v) - p(0, v)) - (p(1, v) - p(0, v)) * (p(2, u) - p(0, u));
    if ((turn < 0) !== (up < 0)) {
      for (let k = 0; k < out.length; k += 3) [out[k + 1], out[k + 2]] = [out[k + 2], out[k + 1]];
    }
  }
  return out;
}

// The sharp photo, lightened where the 0.5 m one had its shadows lightened.
async function roofTexture(jpeg, lightened) {
  const bitmap = await createImageBitmap(new Blob([jpeg], { type: 'image/jpeg' }));
  const canvas = document.createElement('canvas');
  canvas.width = bitmap.width;
  canvas.height = bitmap.height;
  const c2d = canvas.getContext('2d', { willReadFrequently: true });
  c2d.drawImage(bitmap, 0, 0);
  if (lightened?.channels?.length >= 3) {
    const { cols, rows, channels } = lightened;
    const small = document.createElement('canvas');
    small.width = cols;
    small.height = rows;
    const s2d = small.getContext('2d', { willReadFrequently: true });
    s2d.imageSmoothingQuality = 'high';
    s2d.drawImage(bitmap, 0, 0, cols, rows);
    const before = s2d.getImageData(0, 0, cols, rows).data;
    const img = c2d.getImageData(0, 0, canvas.width, canvas.height);
    lighten(img, lightenGain(before, cols, rows, channels), cols, rows);
    c2d.putImageData(img, 0, 0);
  }
  bitmap.close?.();
  const texture = new THREE.CanvasTexture(canvas);
  texture.colorSpace = THREE.SRGBColorSpace;
  return texture;
}

// Per cell, how much brighter the lightened photo is. `before`: RGBA, top row
// first. The raster has values 0..1 and starts at the bottom row.
export function lightenGain(before, cols, rows, channels) {
  const gain = new Float32Array(cols * rows);
  for (let y = 0; y < rows; y++) {
    for (let x = 0; x < cols; x++) {
      const s = (rows - 1 - y) * cols + x;
      const d = y * cols + x;
      const after = 255 * (0.3 * channels[0][s] + 0.59 * channels[1][s] + 0.11 * channels[2][s]);
      const was = 0.3 * before[4 * d] + 0.59 * before[4 * d + 1] + 0.11 * before[4 * d + 2];
      gain[d] = Math.min(MAX_LIGHTEN, Math.max(1, (after + 4) / (was + 4)));
    }
  }
  return gain;
}

function lighten(img, gain, cols, rows) {
  const { width, height, data } = img; // clamped to 0..255
  for (let y = 0; y < height; y++) {
    const fy = Math.min(rows - 1, Math.max(0, ((y + 0.5) * rows) / height - 0.5));
    const y0 = Math.floor(fy), y1 = Math.min(rows - 1, y0 + 1), ty = fy - y0;
    for (let x = 0; x < width; x++) {
      const fx = Math.min(cols - 1, Math.max(0, ((x + 0.5) * cols) / width - 0.5));
      const x0 = Math.floor(fx), x1 = Math.min(cols - 1, x0 + 1), tx = fx - x0;
      const g = (gain[y0 * cols + x0] * (1 - tx) + gain[y0 * cols + x1] * tx) * (1 - ty)
              + (gain[y1 * cols + x0] * (1 - tx) + gain[y1 * cols + x1] * tx) * ty;
      const i = 4 * (y * width + x);
      data[i] *= g; data[i + 1] *= g; data[i + 2] *= g;
    }
  }
}
