# Documentation

**See it**

- [Gallery](gallery/README.md): real places in 3D, by country, with the data behind them

**Use it**

- [Quickstart](../README.md#quickstart)
- [Viewer SDK](../apps/viewer-sdk/README.md) and [location picker](../apps/location-picker/README.md): options and methods
- [Errors](ERRORS.md): codes and what to do about them
- [Extensions](EXTENSIONS.md): running it behind your own accounts
- [Data licences](../DATA-LICENSE.md) and [security](../SECURITY.md)

**Understand it**

- [Glossary](GLOSSARY.md): internal names
- [Architecture](UNIFIED-ARCHITECTURE.md): the original design of the engine, with its reasons
- [Hash model](HASH-MODEL.md) and [concurrency](CONCURRENCY.md): what is cached, and what runs at the same time
- [Countries](plan/PLAN-PROVIDERS.md): the provider layer, known limits per country, what blocks others
- [Building models in the viewer](plan/PLAN-BUILDING-MODELS.md)
- [Roof graph format](plan/ROOF-GRAPH-FORMAT.md)
- [Visualizers](VISUALIZERS.md): how artifacts become charts and 3D layers
- [GPU](plan/PLAN-CUDA.md)

**Change it**

- [Contributing](../CONTRIBUTING.md)
- [Adding a country](plan/PLAN-PROVIDERS.md#adding-a-country) and [its pictures](../tools/gallery/README.md)
- [Quality](quality/README.md): what is tested and how to run it
- [Roof shape check](../tests/roof-truth/README.md): how a change to the building models is judged
- [LoD2 benchmark](../tools/lod2-benchmark/README.md)
- [Research journal](journal/README.md): what was tried, measured and dropped ([index](journal/_index.md))

The other files in [plan/](plan/) are design documents from when each part was built. They explain decisions, and can differ
from the code of today.
