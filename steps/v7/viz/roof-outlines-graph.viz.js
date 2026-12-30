// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// step-visualizer: roof-outlines-graph — section-aware roof-graph renderer.
// This step gives every roof its outline: CORNERS and POLYGON_PATHS. The
// planes and ridges pass through from v7-boundary-topology.
import { renderRoofGraph } from
  '../../../apps/lab-ui/src/utils/roof-graph-renderer.js';

export function render(ctx, data) {
  renderRoofGraph(ctx, data, 'roof-outlines');
}
