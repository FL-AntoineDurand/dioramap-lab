# Data licence

The test cases in `data/test-cases/` are extracts and derivatives of public datasets
published by the **Institut national de l'information géographique et forestière
(IGN)**:

| Dataset | Use in this repo |
|---|---|
| **LiDAR HD** (classified point clouds, COPC) | `real-*.bin` point extracts |
| **BD ORTHO** (orthophotos) | `real-*.ortho.png` |
| **BD TOPO** (building attributes) | `bdtopoMetadata` in `real-*.json` |
| **Parcellaire Express / cadastre** (building footprints) | footprints in `real-*.json` |

Source: IGN, *LiDAR HD, BD ORTHO, BD TOPO, Parcellaire Express*, extracted 2026-03.
These datasets are distributed under the
[Licence Ouverte / Open Licence 2.0 (Etalab)](https://www.etalab.gouv.fr/licence-ouverte-open-licence/),
which permits reuse, including commercial reuse, provided the source and the date
of last update are cited.

## Data fetched at run time

The processor downloads open data of the country a scene is in. Outputs derived from it
carry the same attribution requirement. The public artifact `scene-credits` lists the
credits of a scene, and the viewer displays them.

**France** (`data.geopf.fr`): the IGN datasets above, same licence.

**Netherlands** (`basisdata.nl`, `service.pdok.nl`, `api.pdok.nl`):

| Dataset | Source | Licence |
|---|---|---|
| **AHN5, AHN6** (point clouds) | AHN | CC BY 4.0 |
| **AHN4** (point clouds), **AHN terrain model** | AHN | CC0 |
| **Luchtfoto RGB and infrared** (orthophotos) | Beeldmateriaal Nederland | CC BY 4.0 |
| **Kadastrale kaart** (parcels) | Kadaster | CC BY 4.0 |
| **BAG** (building outlines) | Kadaster | public domain |

The code in this repository is licensed separately under Apache-2.0 (see `LICENSE`).
