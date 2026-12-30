// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// Pieces of an artifact that come before it (meta.previews).

import assert from 'node:assert/strict';
import { mock } from 'node:test';
import { Orchestration } from '../src/orchestration.js';

mock.timers.enable({ apis: ['setTimeout'] });
const calls = [];
const mod = {
  meta: { requires: ['photo', 'modelled-flags'], previews: ['modelled-flags'] },
  preview: (ctx, decoded, pieces) => calls.push(['preview', ctx, Object.keys(decoded), pieces['modelled-flags'].map((p) => [...p.ids])]),
  render: (ctx, decoded) => calls.push(['render', ctx, Object.keys(decoded)]),
};
const o = new Orchestration({ viewer: {}, sceneState: {}, composers: [{ id: 'b', mod }] });
o.setKinds([{ name: 'photo', kind: 10 }, { name: 'modelled-flags', kind: 10 }]);
const piece = (seq, ...ids) => o.handleStreamChunk({ header: { artifact: 'modelled-flags', seq, final: false }, bytes: new Uint32Array(ids).buffer });
const whole = (artifact) => o.handleArtifact({ header: { artifact }, bytes: new Uint8Array([0, 1]).buffer });
const settle = async () => { mock.timers.tick(500); for (let i = 0; i < 5; i++) await null; };

// Nothing to draw on yet, and then one call for all pieces so far.
piece(0, 3);
await settle();
assert.equal(calls.length, 0);
piece(1, 4, 5);
whole('photo');
await settle();
assert.deepEqual(calls.map((c) => [c[0], ...c.slice(2)]), [['preview', ['photo'], [[3], [4, 5]]]]);

// A run that starts again sends them again.
piece(0, 3);
await settle();
assert.deepEqual(calls[1][3], [[3]]);

// The whole goes to render() with the same ctx, and no preview comes after it.
piece(1, 6);
whole('modelled-flags');
piece(2, 7);
await settle();
assert.equal(calls.length, 3);
assert.equal(calls[2][0], 'render');
assert.equal(calls[2][1], calls[0][1]);
o.dispose();
console.log('previews: ok');
