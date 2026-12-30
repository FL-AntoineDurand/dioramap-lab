---
id: "2026-12-30-building-models-in-the-viewer"
date: 2026-12-30
title: "Building models in the viewer — a building is its laser points, cut on a fixed grid"
tags: [viewer, buildings, cache, identity, texture, real-data, v7]
category: design
status: concluded
refs: ["2026-12-30-same-building-same-model"]
pipeline: viewer-buildings
---

# Models instead of points, computed once per building

The viewer drew every building as laser points. It can now draw the roof model with the aerial photo on it, and
two scenes that overlap share the work. The design is in `docs/plan/PLAN-BUILDING-MODELS.md`; this entry keeps what
was tried.

## What identifies a building

Rejected: the cadastre id (missing for new buildings and sheds, and it stays the same when the data
change), an id of our own (needs a definition of where a building stops), a map tile (one new point redoes the
tile, and buildings are cut at its border). Chosen: the hash of the building's points and outlines. The points are cut on a fixed
grid of 100 m squares, not on the scene, because a scene is a disc that cuts buildings at its edge.

## Tried and dropped

- **Deleting the large in-between artifacts from the shared cache** once a building was done. Buildings computed at the same time share some of them, so
  one deleted what the other was about to read. The roof steps now run in a store in memory.
- **Hiding only the points within 0.35 m of the model.** Leaves a rash of discs on every roof. 0.6 m, plus loose bits under
  4 m² next to the model.
- **Hiding all class 6 points in an outline.** Hides also what the model missed, so a wing without a roof becomes a hole.
- **The scene's photo for all roofs.** Buildings at the edge reach past it and the last pixels smear. The wide photo takes over there.
- **Keeping every face of the model.** Now and then a wall reaches far past the points (a spike in Paris). Faces more
  than 2 m outside the box of the building's points are left out.
- **Models replacing the old pipeline.** `viewer-full` stays as it was; the option is off by default.

## Results

Suburb (48.7145, 2.2457, 75 m): 34 of 44 buildings get a model. Five have no roof the steps can find
(mostly sheds under trees), five are explained too badly. The scene 60 m away shares five buildings, taken from the cache.
Keeping every in-between artifact, the way `v7-from-address` does, took 8.2 GB for this scene; now it is 0.8 GB, the fetched data included.

## Still wrong

Large blocks stay points, and chimneys vanish.

## Buildings one by one

Nothing showed before the last building was ready. Now each one is sent when it is done, together with the points it
replaces. Rejected: the engine's streaming writes, which store the pieces in the order they were ready, so that the same scene would give
other bytes each time; and letting the viewer work out which points to hide, which would need the test for points on a model twice, in C and in JavaScript.
First model in Delft: after 52 s of 143, where all came at the end before.
