// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// step-visualizer: closed-roof-graph — the closed building shape written by
// v7-close-shape, as solid faces, plus the usual roof-graph layers.
import { renderRoofGraph, renderSurfaces } from
  '../../../apps/lab-ui/src/utils/roof-graph-renderer.js';

export function render(ctx, data) {
  renderSurfaces(ctx, data, 'closed');
  renderRoofGraph(ctx, data, 'closed');
}
