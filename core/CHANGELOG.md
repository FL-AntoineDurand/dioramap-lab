# dioramap-processor changelog

Versioning: semver matching `project(... VERSION X.Y.Z)` in
`core/CMakeLists.txt`. Changes that alter the WS protocol message
shapes or pipeline JSON schema in incompatible ways require a MAJOR
bump (none expected pre-1.0).

Releases are the `vX.Y.Z` tags of this repository; the processor has its own version number.
What a change means for scenes and models is in the main [CHANGELOG.md](../CHANGELOG.md).

## Unreleased

- `--providers IDS` on `batch` and `serve`, and `DIORAMAP_PROVIDERS`.
- `v3/coords.h`: WGS84 to and from any EPSG code. `v3/fetch.h`: byte-range reads.
- COPC tiles can be read partially (`laz_build_sparse`), used for the Netherlands.
- New dependencies: libtiff, OpenJPEG.
- `laz_extract_*` take a class of points to leave out (`LAZ_DROP_NONE` for none).
- zlib is now used directly; it already came with libtiff.
- Providers `us-3dep-10` to `us-3dep-19`. `--providers` accepts the beginning of an id: `us`, `de`.
- `laz_points_*`: points of plain LAS/LAZ files, projected, in a container that `laz_extract_*` and
  `laz_ground_sums` accept in place of a tile.
- GPU steps run one at a time on a thread of their own, with their own cache entries; `-DDIORAMAP_CUDA=ON` compiles in CI.
- `step_run_nested` (a step runs other steps) and `step_send_preview` (shows pieces of its output early).
- `pool_parallel_for`: idle threads help a running step.
- `find-best-sun-time` and `cast-shadows-from-dsm`: faster, same output.
- Providers `be-vlg` and `be-bru`.
- Provider `de-sn`. `laz_build_sparse` takes the largest point spacing wanted (0 for every level),
  and `laz_ground_sums` adds up ground heights in a grid.
- Provider `ch-swisstopo`. Item format `"las"` for LAS files, zipped or not.
- Provider `de-nw`. A connection that drops is retried like a timeout.
- Providers `ee-maa` and `de-sl`. Leaving out class 7 (`LAZ_DROP_NOISE`) also leaves out class 18.
- `laz_extract_*` take a set of classes to leave out, one bit per class (`LAZ_DROP(c)`), no longer a single one.
- Providers `es-navarra`, `es-pnoa-29`, `es-pnoa-30`, `es-pnoa-31` and `es-canarias`.
- Provider `pl-gugik`.

## 0.3.0 — 2026-11-25 (failure reports end to end; extension seams)

**Extension seams for hosted deployments** (docs/EXTENSIONS.md). A static
library linked with `-DDIORAMAP_EXTENSION_DIR` implements `v3_extension()`:
per-connection `authenticate` (credential + Origin → allow/refuse, identity,
`V3_ACCESS_FULL` / `V3_ACCESS_PUBLIC_ONLY`), `on_run_finished` (a
`v3_run_report_t` for every run, successful or failed), `init`, `shutdown`.
Public-only connections never see debug artifacts (left out of
`CATALOG_RESPONSE`; `FORBIDDEN_ARTIFACT` on `RUN` / `SUBSCRIBE`). Default build:
no extension. New test `serve_extension` (fake extension).


**Error reporting end to end** (docs/ERRORS.md). Additive on the wire: old
clients keep working and ignore the new frame.

- **`step_fail(ctx, code, fmt, …)` / `step_fail_detail`** (`v3/step.h`, new
  `v3/error.h`): a step can say why it fails. Codes: `NO_DATA`,
  `INVALID_INPUT`, `UPSTREAM_HTTP`, `UPSTREAM_UNREACHABLE`, `UPSTREAM_FORMAT`,
  `TIMEOUT`, `CANCELLED`, `INTERNAL`. A bare `return -1` is reported as
  `INTERNAL: <step> failed without reporting a reason`.
- **Fetch failures carry their evidence.** `fetch_get` logs `fetch_failed`
  and records URL, HTTP status, curl error, attempts and a body excerpt; OGC
  exception text (`ows:ExceptionText` / `ServiceException`) goes into the
  message. New `fetch_ogc_exception_text()`.
- **New terminal `RUN_FAILED` frame** `{run_id, code, msg, step, step_token?,
  detail, pipeline, input, processor_version, duration_us}`, in place of
  `RUN_COMPLETE` / `SUBSCRIBE_ACK`. Step `ERROR` frames now say
  `"[CODE] message"` instead of `"step failed"`. `SESSION_STARTED` carries
  `processor_version`. Failed runs are journaled with `error_kind` /
  `error_message`.
- **Runner**: new `on_run_failed` callback (first failure of the run, fired
  last); `step_failed` / `run_failed` log events carry code, message and
  detail; a step that succeeds but misses a declared output says which.
- **Steps converted**: `canonicalize-location` (lat/lon validation),
  `compute-scene-origin`, `find-copc-tiles` (0 tiles → `NO_DATA`),
  `fetch-copc-tiles`, `laz-extract-disc`, all `fetchers/*` (WMS answers that
  are not a JPEG / not the expected BIL size → `UPSTREAM_FORMAT`). Step
  versions unchanged: outputs are byte-identical, cache stays valid.
- **Empty or unusable IGN answers are no longer cached forever.** A 2xx WFS
  answer listing no tile (or not parsable) used to stay in the URL cache, so a
  retry after IGN published the tile still said `NO_DATA`. New
  `fetch_cache_forget()`; `find-copc-tiles` calls it on those answers.
- **Refused connections** are `FETCH_CONNECT_FAIL` (`connect_failed`),
  retried like DNS failures and reported as `UPSTREAM_UNREACHABLE`; when a
  step reports a generic `UPSTREAM_*` code, the fetch layer's more precise
  code wins.


## 0.2.3 — 2026-11-24 (hotfix: IGN LiDAR HD tile discovery)

- **`find-copc-tiles` queries `IGNF_LIDAR-HD_METADONNEE:metadata`** instead
  of `IGNF_NUAGES-DE-POINTS-LIDAR-HD:dalle`, which IGN withdrew from the
  Géoplateforme WFS (HTTP 400 "Unknown namespace"). Every uncached location
  failed at this step and the viewer stalled at ~48%. The COPC link now
  comes from the `url_npl` property and the tile name from the URL's file
  name; the old `url`/`name`/`nom_pkk` properties are still accepted.
  Built from `processor-v0.2.2` plus this fix only.

## 0.2.2 — 2026-05-06 (HTTP /healthz + /ws fast-fail; PLAN-PROTOCOL P8 partial)

- **`GET /healthz` returns 200 OK + body `"ok\n"`** in <1 ms.  Probe-able
  by any plain-HTTP uptime monitor (UptimeRobot, BetterStack, etc.) —
  closes the gap that caused the 2026-05-06 false-positive: WS-only
  endpoint was unmonitorable from the outside, leading the operator to
  add UptimeRobot probes against `/ws` which 502'd in both healthy AND
  dead states (libwebsockets holds plain-HTTP GETs to `/ws` open until
  nginx's 15s `proxy_connect_timeout` fires).
- **`GET /ws` (plain HTTP, no WS upgrade headers) now returns 426
  Upgrade Required** in <1 ms with body `"use WebSocket\n"`, instead of
  hanging 15s.  Side benefit: nginx no longer 502s for these probes;
  it serves 426 cleanly from upstream.
- **Other paths return 404 Not Found** with body `"not found\n"`.  No
  static file serving from the processor (nginx in front handles that
  in prod per `PLAN-DIORAMAP-DEPLOY.md`).
- Implementation: ~40 lines added to `core/src/server/server.c`
  `protocol_cb` — new `case LWS_CALLBACK_HTTP` handling.  No
  `session_t` allocation on the HTTP path (HTTP requests don't carry
  session state).  Closes part of `PLAN-PROTOCOL.md` P8 (just
  `/healthz`; `/api/catalog` + `/api/schema/*` stay deferred — no
  consumer; static stays nginx's job).
- All 10 integration scenarios still pass; WS path unchanged.

## 0.2.1 — 2026-05-05 (encapsulation refactor + ground step ASPRS class-2 + validation matrix infra)

- **Server encapsulation refactor** (`d91f0ab`). `session_t`,
  `session_mgr_t`, `batch_ctx_t` became opaque types defined in
  dedicated `.c` files; all field access goes through accessor /
  mutator functions that take the internal mutex. The compiler
  now enforces what was previously convention-only. Closes the
  structural drift surface that caused
  `v3/docs/BUG-cache-hit-runner-cleanup.md` (the journal-acc race).
  `core/src/server/server.c` is now pure lws-glue (~1100 lines, was
  ~2270); new files `session.c`, `session_mgr.c`, `batch_ctx.c`,
  `server_internal.h`. clang `-Wthread-safety` annotations
  (`v3/thread_safety.h`) auto-enabled on any clang build — catches
  forgot-to-unlock / double-acquire / lock-order at compile time.
  Heap-correctness fixes from the same audit: `parse_produced_json`
  realloc UAF on partial OOM, `cp_verify_key` cache-slot reuse
  after re-acquire, `store_put` ownership-contract dead code.
  See updated `v3/docs/CONCURRENCY.md` (invariants 8–10,
  anti-patterns 11–14, §12.3 lock-order, §12.6 mark DONE).
- **Ground step v2** (`72abaf4`): `lidar-ground` now filters to
  ASPRS class 2 only (was: classes 2 + 9). Parcel-fence height
  bumped 1.0 m → 1.5 m for better cadastre alignment. Affects
  ground-derived artifacts on viewer pipelines; outputs differ
  bit-for-bit from 0.2.0 → cached entries from old runs are no
  longer hit (deterministic + content-addressed → new identity →
  new content; old artifacts age out via LRU naturally).
- **Validation matrix infrastructure** (`5bee4cb`). Internal — no
  runtime impact on the prod binary. Adds `tests/integration/`
  (10 scenarios covering every WS handler the server ships:
  RUN/SUBSCRIBE/CANCEL/INVALIDATE/LIST_RUNS/REHYDRATE_RUN/RECONNECT
  + the abrupt-disconnect grace path), `tests/fuzz/` (libFuzzer
  targets gated on `DIORAMAP_FUZZ=ON`), CMake options
  `DIORAMAP_TSAN/COVERAGE/FUZZ`, plus `v3/docs/plan/PLAN-VALIDATION-
  MATRIX.md` + `v3/docs/quality/README.md`. All 10
  scenarios pass under TSan on prod (TSan won't run on the WSL2
  dev box; bundle/scp/run procedure documented). The encapsulation
  refactor + audit fixes are operationally validated end-to-end
  via this matrix.
- Research-track step libs (PolyFit roof-recon Phase 2.0–2.4,
  commits `5ee18d5`..`2025c12`) are gated on `DIORAMAP_RESEARCH=ON`
  and **do not enter the prod binary** — out of scope here. See
  `v3/docs/plan/PLAN-THIRD-PARTY-RESEARCH.md`.

## 0.2.0 — 2026-05-01 (D6 obfuscation + cache integrity + canonical-location fix)

- **D6 obfuscation Phase 2 — full ship.** Step / artifact / pipeline
  names land as `tt_<8hex>` tokens in the binary's rodata. Pipelines
  are baked into the binary (`embedded_pipelines.c` generated by
  `scripts/obfuscate.mjs embed`); the Dockerfile no longer ships
  `/opt/dioramap/pipelines/`. Source uses friendly names wrapped in
  `t("…")`; CMake `obfuscated_sources()` runs sources through the
  rewriter when `DIORAMAP_OBFUSCATE=ON` (now the prod default in the
  Dockerfile). Configure-time staleness guard refuses to build if
  any `t("…")` call site references a friendly missing from the
  committed `obfuscation-map.json`. Audit: 0 production-identifier
  leaks in the binary; 3 acceptable false positives confined to a
  non-production demo step's JSON output keys. Commits `0c8e285`,
  `8904693`, `c77741a`, `7afc6b1`. Operator log decoder:
  `… 2>&1 | node v3/scripts/obfuscate.mjs decode`.
- **D6.5 fix**: `canonical-location` artifact reclassified to PUBLIC
  visibility + `lidar-ground-grid` dropped from public-tier subscription
  set. Fixes the unblock-public-tier-viewer regression. Commit
  `20a40e0`.
- **store: write-through put** — every value lands on disk synchronously
  rather than waiting for the janitor to flush. Closes a window where
  a crash between put + janitor would leave the intent map referencing
  a value not yet on disk. Commit `886f1da`.
- **store: startup integrity audit** — at open time, scan the disk
  tier and log an event when intent.log entries reference values
  missing on disk (or vice versa). Operator-visible signal for cache
  desync after manual intervention or partial writes. Commit `cae6172`.
- **runner: F2/F3 self-heal on cache desync** — when a step's claimed
  cache hit fails to load, runner falls back to recompute + emits a
  structured event. Commit `19b4c87`.
- **boundary-regularize**: toggleable scorer terms + real two-sided
  WSD. Algorithmic improvement to the boundary chain; not visible to
  the SDK protocol. Commit `5d29a25`.

**Operator note for this release**: deletes the previous v0.0.0 + v0.1.0
docker images from the prod box after the new container is healthy —
both pre-date D6 obfuscation and have plain pipelines + step names in
their rodata. See deploy execution log + the followup prune step.

## 0.1.0 — 2026-04-30 (D0 + D5a-server-side + D6.5 ship)

- **D0**: pipeline JSON gains `attributions[]` array (label + url).
  `pipeline_attributions(p, n_out)` accessor. `CATALOG_RESPONSE` payload
  carries `attributions` field verbatim. Backwards-compatible — older
  clients ignore the new field. Commit `5352cd1`.
- **D6.5**: artifact-tier visibility enforcement. Three gates:
  CATALOG_RESPONSE filters debug-only writes by tier;
  `handle_subscribe_message` rejects forbidden artifacts with
  `FORBIDDEN_ARTIFACT`; RUN handler validates `subscribe[]` before
  spawning runner. Tier→visibility allow-list as a small const table.
  Commit `9d1662a`.
- **D6.5 fix**: closed-by-default auth — reject keyless WS connections
  when CP is enabled. Previously a keyless connection landed at DEBUG
  tier (full algorithm graph in CATALOG_RESPONSE). Now: keyless +
  CP-enabled → `AUTH_REQUIRED` + clean close. New `--dev-key` /
  `DIORAMAP_DEV_KEY` escape hatch for staging / lab-ui-against-CP-stub
  flows (≥16-char shape check, loud WARN at startup so misconfigured
  prod is grep-able). CP-disabled path unchanged (still DEBUG tier
  for offline dev). Commit `af38cae`.

## 0.0.0 — 2026-04-29 (Phase A foundations + first prod deploy)

Initial seed entry. The processor binary at this version is the
result of all Phase A milestones (A1–A16) plus Phase B (B1–B10)
documented in `v3/docs/plan/MAIN-IMPL-PLAN.md`. Notable subsystems
shipped at this point:

- A1–A6 runtime: thread pool, content-addressed store with hot+warm
  tiers (per `HASH-MODEL.md`), DAG runner with cache skip, structured
  logging.
- A7+A8 protocol/transport: WS via libwebsockets (TLS terminated by
  nginx), batch mode CLI, full SESSION_STARTED / CATALOG / RUN /
  SUBSCRIBE / CANCEL / RECONNECT lifecycle.
- A9 fetchers: libcurl + mbedTLS, IGN wrappers (`fetch-ortho-rgb`,
  `fetch-ortho-irc`, `fetch-elevation`, `fetch-cadastre-parcels`,
  `fetch-cadastre-buildings`).
- A10 control-plane client: cached `verify-key` + ring-buffered
  `record-usage` with dedicated flush thread.
- A14 telemetry: extended `usage_events` with run-level fields.
- B1–B10 viewer pipeline: end-to-end `viewer-full` against IGN
  produces the full artifact catalog.

This is the first version cut for prod deployment to dioramap.com.
Any further work — D0 attributions, D6.5 visibility gating, D6
pipeline embedding — bumps from here.
