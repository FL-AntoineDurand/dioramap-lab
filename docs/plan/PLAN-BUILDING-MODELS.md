# Building models in the viewer

The pipeline `viewer-buildings` is `viewer-full` plus a closed model of each building. The viewer draws
the models with the aerial photo on the roofs, in place of the laser points they stand for.

This note is about how a building gets its identity, since that decides what can be cached.

## What identifies a building

A roof model costs seconds to minutes of computing. Two scenes some metres apart show mostly the same
buildings, so each building must be computed once and found again by the other scene.

| Key | Why not |
|---|---|
| Id in the cadastre | New buildings, sheds and whole countries have none. The id also says nothing about the data: new laser points or a new outline keep the id, and the cache would give the old model. |
| Our own id, from the shape of the building | Needs an answer to "where does it start and stop", which depends on what the scene happens to see. In a dense city everything touches. |
| A tile of the map | Works for the cache, but one changed point redoes the whole tile, and buildings are cut at its border. |

**The key is the data itself**: the hash of the laser points of the building and of the outlines that touch
it, with the versions and params of the steps. There is no id to look up or keep. When a survey is renewed
the points differ, so the model is made again; when they are the same, it is found.

That only works if two scenes cut the same building out of the point cloud in exactly the same way.
A scene is a disc, so a building at its edge is cut off, and even the order of the points depends on the
disc. So the cutting is not done on the scene.

## Cutting that does not depend on the scene

1. The map is a fixed grid of 100 m squares in the projection of the country. A scene looks up the squares it
   touches.
2. Each square reads its own laser points and outlines, with a margin of 50 m around it. It does this with the
   ordinary acquisition steps, as if it were a scene of its own.
3. The points are divided over the outlines, a point going to the nearest one (`extract-buildings`).
4. **A building belongs to the square that has the middle of its outline.** So each building has one square,
   whatever scene asks. The scene takes the buildings whose middle is in its disc.

The cadastre outline is a hint for cutting and nothing more. Roof points (class 6) more than a metre
from any outline are grouped, and a group of at least 12 m² gets an outline of its own. In a suburb near Paris
11 % of the roof area had no cadastre outline, in the centre of Paris 1 %.

**Dense cities.** Where buildings touch, the outlines decide. If the cadastre has one outline for a block, the
block is one building; that is right for the cache and only costs time. The answer does not need to be "the
real building", only the same each time. Without outlines, everything that touches is one group: the largest in the centre
of Paris is 9,600 m².

## Steps

- `model-buildings` writes `building-models` (`steps/buildings/building-model-format.h`). Its params hold three
  pipelines (`cell`, `split`, `model`) that it runs with `step_run_nested`. The version of each step in them
  counts in its own identity, so a new roof step gives new models. The steps of `model` are those of
  `v7-from-address`; the test `pipelines_in_sync` fails when they drift apart.
- Only the list of a square and the finished model (about 2 kB) are kept. All that the roof steps make in
  between, up to hundreds of MB for a large building, lives in memory (`NESTED_PRIVATE`).
- It also writes `modelled-flags` (`modelled-points.c`): the points that a model stands for. Points on or under it, and
  loose bits under 4 m² next to it such as chimneys. Larger pieces that the model misses stay.

A building stays as points when it has over 40,000 of them (`max_points`), when the model explains less than 60 %
of them (`min_explained`), when a roof step fails, or when it does not fit in the window of its square. One bad building
never fails the scene. Faces that reach more than 2 m outside the box of the building's points are left out.

## In the viewer

The points show as soon as before. Each model takes the place of its points when it is ready, the buildings nearest to the middle
first. Turning the layer "Buildings"
off brings the points back.

The step sends each finished building as a preview (`step_send_preview`): the ids of the points it replaces, then its record. Previews
are not stored. The artifact is written at the end, in an order that depends on the scene only, so it stays the same to the byte
whichever building was ready first. It replaces the previews, and hides the small loose pieces as well, for which all models are needed.

Roofs take the sharp photo (about 0.15 m a pixel), moved by the shift that `coregister-ortho-lidar` measured
and lightened where `deshadow-ortho-rgb` found a shadow. Walls are not in a photo from above and get one colour.

## Measured

On 4 cores. "Time" is that of `model-buildings`, which runs next to the other steps.

| Scene | Buildings | With a model | Time |
|---|---|---|---|
| Suburb, 48.7145, 2.2457, 75 m, nothing cached | 44 | 34 | 76 s |
| 60 m further, 48.7147, 2.2465, 75 m | 11, 5 of them known | 8 | 12 s |
| The first one again | 44 | 34 | 0 s |
| Centre of Paris, 48.8585, 2.3585, 50 m, nothing cached | 14 | 12 | 101 s |
| 40 m further, 48.8587, 2.3589, 50 m | 16, 7 of them known | 15 | 94 s |

The cache holds 0.84 GB after the first suburb scene, the downloaded data included, and 0.98 GB after the second. The
models stand for 71 % of the building points in the first suburb scene and 84 % in the first Paris one.

The buildings that two scenes share were identical to the byte, and none was computed twice
(`core/tests/building_models_test.c` checks both). The second suburb scene computed from an empty cache gives the same file too.
That needs roof steps that repeat exactly; `v7-boundary-regularize` did not before v21.

## Limits and next

- **The first visit is slow.** With an empty cache the first model shows after 71 s in the suburb, 4 s after the points, and the last
  after 96 s; in Delft (52.0116, 4.3571, 60 m) after 52 s and 143 s, the points after 30 s. One slow building can hold up the end. Preparing busy areas ahead
  is possible, since a square needs no scene.
- **Large blocks** stay points. The limit of 40,000 points is for time, not quality.
- **Tall buildings lean** in an ordinary aerial photo, so their roof is metres off. One shift for the whole scene cannot
  fix that; a shift per building could, found by matching the outline of the model to the photo.
- **Chimneys** disappear. `v7-rooftop-objects` finds them as boxes, which could be drawn.
- **Buildings over 70 m or so** may not fit the window of a square when they lie near its edge.
- **A download that fails for a square** fails the run, as it does for any step. The viewer keeps the scene when only the
  models were missing, and otherwise offers to try again.
- Two processes that meet a building at the same moment both compute it. The result is the same.
