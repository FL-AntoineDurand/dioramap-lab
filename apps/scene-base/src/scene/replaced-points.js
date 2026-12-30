// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// replaced-points.js — leave out the laser points that something else stands for.
//
// The composer that draws points registers its instanced mesh with the point that
// each instance shows. The composer that draws building models hands over one flag
// per point. Either may come first.

const _perViewer = new WeakMap();

function stateOf(viewer) {
  let s = _perViewer.get(viewer);
  if (!s) _perViewer.set(viewer, (s = { flags: null, entries: new Set() }));
  return s;
}

const swap = (array, size, a, b) => {
  for (let k = 0; k < size; k++) {
    const t = array[a * size + k];
    array[a * size + k] = array[b * size + k];
    array[b * size + k] = t;
  }
};

// Puts the flagged instances last, so that leaving them out is one number.
// Returns how many come before them.
function partition(mesh, points, flags) {
  let lo = 0;
  let hi = points.length;
  while (lo < hi) {
    if (!flags[points[lo]]) { lo++; continue; }
    hi--;
    if (lo === hi) break;
    swap(points, 1, lo, hi);
    swap(mesh.instanceMatrix.array, 16, lo, hi);
    if (mesh.instanceColor) swap(mesh.instanceColor.array, 3, lo, hi);
  }
  mesh.instanceMatrix.needsUpdate = true;
  if (mesh.instanceColor) mesh.instanceColor.needsUpdate = true;
  return lo;
}

function apply(entry, flags) {
  if (flags && entry.sortedBy !== flags) {
    entry.kept = partition(entry.mesh, entry.points, flags);
    entry.sortedBy = flags;
  }
  entry.mesh.count = flags ? entry.kept : entry.points.length;
}

/**
 * @param {Object} viewer  the Viewer the mesh is drawn by
 * @param {THREE.InstancedMesh} mesh
 * @param {ArrayLike<number>} points  index of the laser point behind each instance
 * @returns {Function} call it when the mesh goes away
 */
export function registerPointMesh(viewer, mesh, points) {
  const s = stateOf(viewer);
  const entry = { mesh, points: Uint32Array.from(points), kept: 0, sortedBy: null };
  s.entries.add(entry);
  apply(entry, s.flags);
  return () => s.entries.delete(entry);
}

/**
 * @param {Object} viewer
 * @param {Uint8Array|null} flags  per laser point, not 0 = leave it out; null shows all
 */
export function setReplacedPoints(viewer, flags) {
  const s = stateOf(viewer);
  s.flags = flags;
  for (const entry of s.entries) apply(entry, flags);
  viewer.invalidate?.();
}
