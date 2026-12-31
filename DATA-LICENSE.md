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

**Flanders and Brussels** (`geo.api.vlaanderen.be`, `geoservices-vector.irisnet.be`, `open-lidar-data.s3.amazonaws.com`):

| Dataset | Source | Licence |
|---|---|---|
| **DHMV II** (point cloud 2013-2015; terrain is computed from it) | Digitaal Vlaanderen, COPC copy by Flai in Open LiDAR Data | Gratis open data licentie Vlaanderen 1.2 |
| **Orthofotomozaïek, summer 2015** (RGB and infrared), **GRB** (buildings, parcels) | Digitaal Vlaanderen | [terms of use of the Flemish geographic web services](https://www.vlaanderen.be/digitaal-vlaanderen/onze-oplossingen/geografische-webdiensten/gebruiksrecht-en-privacyverklaring-geografische-webdiensten) |
| **UrbIS** (buildings, parcels and addresses of Brussels) | Paradigm | CC0 1.0 |

The Flemish open data licence allows any use, commercial included, if the source is credited.

**Berlin** (`gdi.berlin.de`, `open-lidar-data.s3.amazonaws.com`):

| Dataset | Source | Licence |
|---|---|---|
| **Airborne laser scanning 2025** (point cloud) | Geoportal Berlin, COPC copy by Flai in Open LiDAR Data | dl-de/zero-2-0 |
| **TrueDOP 2025** (orthophotos), **DGM1** (terrain), **ALKIS** (buildings, parcels) | Geoportal Berlin | dl-de/zero-2-0 |

[dl-de/zero-2-0](https://www.govdata.de/dl-de/zero-2-0) sets no conditions; the credit is
shown anyway.

**Brandenburg** (`data.geobasis-bb.de`, `isk.geobasis-bb.de`):

| Dataset | Source | Licence |
|---|---|---|
| **Airborne laser scanning** (point cloud), **DGM** (terrain) | LGB | dl-de/by-2-0 |
| **DOP20** (orthophotos, RGB and infrared), **ALKIS** (buildings, parcels) | LGB | dl-de/by-2-0 |

The credit is "GeoBasis-DE / LGB (dl-de/by-2-0)".

**Bavaria** (`geodaten.bayern.de`, `geoservices.bayern.de`, `download1.bayernwolke.de`):

| Dataset | Source | Licence |
|---|---|---|
| **Airborne laser scanning** (point cloud), **DGM1** (terrain) | Bayerische Vermessungsverwaltung | CC BY 4.0 |
| **DOP20** (orthophotos, RGB and infrared), **Hausumringe** (building outlines) | Bayerische Vermessungsverwaltung | CC BY 4.0 |

The credit is "Bayerische Vermessungsverwaltung – www.geodaten.bayern.de".

**Rhineland-Palatinate** (`geobasis-rlp.de`, `geo4.service24.rlp.de`):

| Dataset | Source | Licence |
|---|---|---|
| **Airborne laser scanning** (point cloud), **DGM1** (terrain) | LVermGeoRP | dl-de/by-2-0 |
| **DOP20** (orthophotos, RGB and infrared), **Hausumringe** (building outlines) | LVermGeoRP | dl-de/by-2-0 |

The credit is "GeoBasis-DE / LVermGeoRP (dl-de/by-2-0)".

**North Rhine-Westphalia** (`www.opengeodata.nrw.de`, `www.wms.nrw.de`, `www.wfs.nrw.de`):

| Dataset | Source | Licence |
|---|---|---|
| **3D-Messdaten** (point cloud), **DOP** (orthophotos, RGB and infrared), **ALKIS** (buildings, parcels) | Geobasis NRW | [dl-de/zero-2-0](https://www.govdata.de/dl-de/zero-2-0), no conditions |
| Map of the location picker | Geobasis NRW, overviews by BKG | dl-de/zero-2-0, overviews dl-de/by-2-0 |

**Spain** (`www.ign.es`; laser points: COPC copies in the Open LiDAR Data archive, `open-lidar-data.s3.amazonaws.com`; address
search of the picker: `www.cartociudad.es`):

| Dataset | Source | Licence |
|---|---|---|
| PNOA LiDAR, second and third survey | Instituto Geográfico Nacional and CNIG, with the regions | CC BY 4.0, credit "scne.es" |
| PNOA orthophotos (RGB, 15 to 25 cm) and base map | the same | CC BY 4.0, credit "scne.es" |
| CartoCiudad addresses | the same | CC BY 4.0, credit "scne.es" |
| Buildings and parcels (`ovc.catastro.meh.es`) | Dirección General del Catastro | [own licence](https://www.catastro.hacienda.gob.es/webinspire/documentos/Licencia_en.pdf): commercial use allowed for products that transform the data; the original data may not be passed on or sold, nor the result be called cadastral information. Credit "Dirección General del Catastro" |

**Poland** (`mapy.geoportal.gov.pl`; laser points: COPC copies in the Open LiDAR Data archive):

| Dataset | Source | Terms |
|---|---|---|
| Laser surveys, orthophotos of 10 cm and finer | GUGiK, Head Office of Geodesy and Cartography | open data, name the source "GUGiK, geoportal.gov.pl" |
| Buildings and parcels (EGiB) | the counties, gathered by GUGiK | no fees, no constraints stated |

**Switzerland** (`data.geo.admin.ch`, `wms.geo.admin.ch`, `api3.geo.admin.ch`), with Liechtenstein:

| Dataset | Source | Licence |
|---|---|---|
| **swissSURFACE3D** (point cloud), **swissALTI3D** (terrain), **SWISSIMAGE** (orthophotos), **swissTLM3D** (building outlines) | swisstopo | [open government data](https://www.swisstopo.admin.ch/en/free-geodata-ogd), source to be named |
| **Amtliche Vermessung** (parcels) | cantons, through swisstopo | source to be named |

The credit is "© swisstopo".

**Saxony** (`geodienste.sachsen.de`, `open-lidar-data.s3.amazonaws.com`):

| Dataset | Source | Licence |
|---|---|---|
| **Airborne laser scanning 2015-2023** (point cloud; terrain is computed from it) | GeoSN, COPC copy by Flai in Open LiDAR Data | dl-de/by-2-0 |
| **DOP20** (orthophotos, RGB and infrared), **ALKIS** (buildings, parcels) | GeoSN | dl-de/by-2-0 |

[dl-de/by-2-0](https://www.govdata.de/dl-de/by-2-0) requires the credit "Geodaten Sachsen".

**Saarland** (`geoportal.saarland.de`, `open-lidar-data.s3.amazonaws.com`):

| Dataset | Source | Licence |
|---|---|---|
| **Airborne laser scanning 2025** (point cloud; terrain is computed from it) | LVGL, COPC copy by Flai in Open LiDAR Data | dl-de/by-2-0 |
| **DOP20** (orthophotos, RGB and infrared), **ALKIS** (buildings, parcels) | LVGL | no limitation stated by the services; credited the same way |

The credit is "GeoBasis DE/LVGL-SL (dl-de/by-2-0)".

**Estonia** (`kaart.maaamet.ee`, `gsavalik.envir.ee`, `open-lidar-data.s3.amazonaws.com`):

| Dataset | Source | Licence |
|---|---|---|
| **Airborne laser scanning 2020-2023** (point cloud; terrain is computed from it) | Maa- ja Ruumiamet, COPC copy by Flai in Open LiDAR Data | Licence of open data, Estonian Land Board, 1 July 2018 |
| **Orthophotos** (RGB and infrared), **ETAK** (buildings), **cadastral units** | Maa- ja Ruumiamet | the same |

The [Estonian licence](https://geoportaal.maaamet.ee/) allows any use, commercial included, if the
agency, the name of the data and their date are credited.

**United States** (`s3-us-west-2.amazonaws.com/usgs-lidar-public`, `planetarycomputer.microsoft.com`,
`services2.arcgis.com`):

| Dataset | Source | Licence |
|---|---|---|
| **3DEP** (point cloud; terrain is computed from it) | U.S. Geological Survey, copy by Hobu, Inc. in AWS Open Data | public domain |
| **NAIP** (orthophotos, RGB and infrared) | U.S. Department of Agriculture, copy on Microsoft's Planetary Computer | public domain |
| **USA Structures** (buildings) | FEMA and Oak Ridge National Laboratory | CC BY 4.0 |

The outlines of the surveys come from
[hobu/usgs-lidar](https://github.com/hobu/usgs-lidar). Both agencies ask to be credited.

**Canada, Ontario** (`canelevation-lidar-point-clouds.s3.ca-central-1.amazonaws.com`, `ws.geoservices.lrc.gov.on.ca`):

| Dataset | Source | Licence |
|---|---|---|
| **CanElevation, LiDAR point clouds** (point cloud; terrain is computed from it) | Natural Resources Canada, with provinces, cities and conservation authorities | [Open Government Licence - Canada](https://open.canada.ca/en/open-government-licence-canada) |
| **Ontario imagery** (orthophotos, RGB and infrared) | Ontario Ministry of Natural Resources | [Open Government Licence - Ontario](https://www.ontario.ca/page/open-government-licence-ontario) |

Both licences ask for the source to be named.

**Canada, Quebec** (`canelevation-lidar-point-clouds.s3.ca-central-1.amazonaws.com`, `servicesmatriciels.mern.gouv.qc.ca`):

| Dataset | Source | Licence |
|---|---|---|
| **CanElevation, LiDAR point clouds** (point cloud; terrain is computed from it) | Natural Resources Canada, with provinces, cities and conservation authorities | [Open Government Licence - Canada](https://open.canada.ca/en/open-government-licence-canada) |
| **Imagerie orthorectifiée du Québec** (orthophotos, RGB) | Gouvernement du Québec, Ministère des Ressources naturelles et des Forêts | [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/deed.en) |

**Canada, New Brunswick** (`geonb.snb.ca`):

| Dataset | Source | Licence |
|---|---|---|
| **GeoNB** LiDAR, 1 m terrain model, imagery (RGB), buildings, parcels | Service New Brunswick, Government of New Brunswick | [Open Government Licence - New Brunswick](https://www.snb.ca/e/2000/data-E.html) |

**Canada, cities of the west** (laser points: the national archive, as for Ontario; photographs: copies of the cities' own files, made
into map tiles by [Data for Canada](https://source.coop/dataforcanada/d4c-datapkg-orthoimagery), `data.source.coop`):

| Dataset | Source | Licence |
|---|---|---|
| Imagery 2022 (RGB, 7.5 cm) | City of Vancouver | [Open Government Licence - Vancouver](https://opendata.vancouver.ca/pages/licence/) |
| Imagery 2020 (RGB, 7.5 cm) | City of Burnaby | [Open Government Licence - Burnaby](https://data.burnaby.ca/pages/open-government-licence) |
| Imagery 2025 (RGB, 10 cm) | City of Chilliwack | [Open Data License - City of Chilliwack](https://opendata.chilliwack.com/Chilliwack_Open_Data_License/Open_Data_License-City_of_Chilliwack.pdf) |
| Imagery 2025 (RGB, 7.5 cm) | City of Edmonton | [Open Data Terms of Use](https://www.edmonton.ca/sites/default/files/public-files/assets/Web-version2.1-OpenDataAgreement.pdf) |
| Imagery 2025 (RGB, 7.5 cm) | The City of Red Deer | [Open Government Licence - The City of Red Deer](https://data.reddeer.ca/About) |
| Imagery 2024 (RGB, 7.5 cm) | City of Winnipeg | [Open Government Licence - Winnipeg](https://data.winnipeg.ca/open-data-licence) |

**New Zealand** (`opentopography.s3.sdsc.edu`, `nz-imagery.s3.ap-southeast-2.amazonaws.com`,
`nz-elevation.s3.ap-southeast-2.amazonaws.com`, `services.arcgis.com`):

| Dataset | Source | Licence |
|---|---|---|
| **Airborne laser surveys** (point cloud) | regional councils and Toitū Te Whenua LINZ, copy on OpenTopography | CC BY 4.0; the page of each survey on OpenTopography names its owner |
| **Aerial photographs** (RGB and infrared), **New Zealand LiDAR 1m DEM** (terrain) | councils and LINZ, on the LINZ open data buckets | CC BY 4.0 |
| **NZ Building Outlines**, **NZ Primary Parcels** | LINZ | CC BY 4.0 |

The credit is "Toitū Te Whenua LINZ and regional councils, CC BY 4.0", with a link to OpenTopography.

The code in this repository is licensed separately under Apache-2.0 (see `LICENSE`).
