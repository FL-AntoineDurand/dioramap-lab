# @dioramap/viewer-sdk

The embeddable 3D viewer: one script, one stylesheet, one place. It connects to a `dioramap-processor serve`, runs a pipeline
for the place and draws the scene as it arrives. Three.js is bundled in.

![Chambord in the viewer](../../docs/gallery/img/fr-chambord.jpg)

## Use it

```bash
npm ci && npm run build
# → dist/dioramap-viewer.umd.js (window.DioramapViewer), dist/dioramap-viewer.es.js, dist/dioramap-viewer.css
```

```html
<link rel="stylesheet" href="dioramap-viewer.css">
<div id="scene" style="width:100%; height:480px"></div>
<script src="dioramap-viewer.umd.js"></script>
<script>
  DioramapViewer.init({ container: '#scene', backendUrl: 'ws://127.0.0.1:7801/', lat: 48.8530, lon: 2.3499 });
</script>
```

| Option of `init` | Meaning | Default |
|---|---|---|
| `container` | selector or element | required |
| `lat`, `lon` | middle of the scene, WGS84 | required |
| `radius` | metres | 75 |
| `backendUrl` | WebSocket address of the processor | `ws://127.0.0.1:7801/` |
| `buildings` | draw buildings as [textured models](../../docs/plan/PLAN-BUILDING-MODELS.md) where there is a good one, instead of points | `false` |
| `token`, `auth` | credential of the processor, or `{ param, value }` for an [extension](../../docs/EXTENSIONS.md) | none |
| `locale` | `'fr'` or `'en'`, for the messages | page language |
| `issueRepo`, `reportIssues` | where the error card reports to, and whether it offers to | this repository, `true` |
| `plugins`, `pluginConfig` | [add-ons](../../docs/EXTENSIONS.md) | none |
| `onReady`, `onError`, `onModelSelected`, `onModelMoved`, `onModelDeselected` | callbacks | none |

`init` returns a promise of the viewer's handle:

| Method | What it does |
|---|---|
| `setSunTime(date)`, `setSunEnabled(bool)` | light the scene for a date and time (UTC) |
| `startGhostPlace({ url })`, `cancelGhost()` | let the visitor put a GLB model on the ground (`data` instead of `url` for bytes) |
| `addModel`, `removeModel`, `getModels`, `getModel`, `selectModel`, `deselectModel`, `getSelectedModel` | manage placed models |
| `setGizmoMode(mode)`, `setModelTransform(id, t)` | move and turn them |
| `setBuildingsVisible(bool)` | building models or points, with `buildings: true` |
| `dispose()` | remove the viewer |

The credits at the bottom follow the country of the scene. The licences of the data ask for them, so keep them visible.

Failures show as a card and reach `onError` with a code: [docs/ERRORS.md](../../docs/ERRORS.md).

## Develop

```bash
npm ci && npm run dev   # http://127.0.0.1:5183
npm test
```

The dev page takes its settings from the address:
`http://127.0.0.1:5183/?lat=48.85&lon=2.34&radius=75&buildings=1&backend=ws://127.0.0.1:7801/`. It imports
`apps/scene-base` and `apps/protocol`, which need their own `npm ci`.

The viewer uses a closed list of the visualizers in [`apps/scene-base`](../scene-base/README.md)
([why](../../docs/VISUALIZERS.md)). Changes: [CHANGELOG.md](CHANGELOG.md). Original design:
[PLAN-VIEWER-SDK-PORT.md](../../docs/plan/PLAN-VIEWER-SDK-PORT.md).
