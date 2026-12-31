<!-- Written by tools/gallery/pages.mjs from places.json: change that file, not this one. -->

# Gallery

73 places, each built from open data with `viewer-buildings` and drawn by the viewer as it comes, without
retouching. Only the camera and the time of day were chosen, and the controls and parcel lines hidden.
Buildings are [textured models](../plan/PLAN-BUILDING-MODELS.md) (`buildings: true` in the viewer, off by default). Trees,
ground, and the buildings without a good model, such as the largest ones, are laser points coloured by the aerial
photo; Mont Saint-Michel, Rocamadour and the Atomium are shown as points only. The area around the scene is the
photo laid over a coarse terrain.

<table>
<tr>
<td width="50%" valign="top"><a href="france.md"><img src="img/fr-mont-saint-michel.jpg" alt="France: Mont Saint-Michel"></a><br><sub><b><a href="france.md">France</a></b> (7 places)<br>Mont Saint-Michel</sub></td>
<td width="50%" valign="top"><a href="netherlands.md"><img src="img/nl-delft.jpg" alt="The Netherlands: Delft, the market square and the New Church"></a><br><sub><b><a href="netherlands.md">The Netherlands</a></b> (4 places)<br>Delft, the market square and the New Church</sub></td>
</tr>
<tr>
<td width="50%" valign="top"><a href="belgium.md"><img src="img/be-bruges.jpg" alt="Belgium: Bruges, the market and the belfry"></a><br><sub><b><a href="belgium.md">Belgium</a></b>: Flanders, Brussels (5 places)<br>Bruges, the market and the belfry</sub></td>
<td width="50%" valign="top"><a href="germany.md"><img src="img/de-munich.jpg" alt="Germany: Munich, the Frauenkirche"></a><br><sub><b><a href="germany.md">Germany</a></b>: Bavaria, Rhineland-Palatinate, Berlin, Brandenburg, Saxony, Saarland (18 places)<br>Munich, the Frauenkirche</sub></td>
</tr>
<tr>
<td width="50%" valign="top"><a href="spain.md"><img src="img/es-trujillo.jpg" alt="Spain: Trujillo castle"></a><br><sub><b><a href="spain.md">Spain</a></b>: Mainland, Balearic Islands, Ceuta and Melilla, Navarra, Canary Islands (5 places)<br>Trujillo castle</sub></td>
<td width="50%" valign="top"><a href="switzerland.md"><img src="img/ch-chillon.jpg" alt="Switzerland: Chillon castle, on Lake Geneva"></a><br><sub><b><a href="switzerland.md">Switzerland</a></b> (5 places)<br>Chillon castle, on Lake Geneva</sub></td>
</tr>
<tr>
<td width="50%" valign="top"><a href="estonia.md"><img src="img/ee-tallinn.jpg" alt="Estonia: Tallinn, the town hall square"></a><br><sub><b><a href="estonia.md">Estonia</a></b> (4 places)<br>Tallinn, the town hall square</sub></td>
<td width="50%" valign="top"><a href="united-states.md"><img src="img/us-capitol.jpg" alt="United States: Washington, the Capitol"></a><br><sub><b><a href="united-states.md">United States</a></b> (4 places)<br>Washington, the Capitol</sub></td>
</tr>
<tr>
<td width="50%" valign="top"><a href="new-zealand.md"><img src="img/nz-sky-tower.jpg" alt="New Zealand: Auckland, the Sky Tower"></a><br><sub><b><a href="new-zealand.md">New Zealand</a></b> (4 places)<br>Auckland, the Sky Tower</sub></td>
<td width="50%" valign="top"><a href="canada.md"><img src="img/ca-ottawa.jpg" alt="Canada: Ottawa, Parliament Hill"></a><br><sub><b><a href="canada.md">Canada</a></b>: Ontario, New Brunswick, Cities of the west, Quebec (17 places)<br>Ottawa, Parliament Hill</sub></td>
</tr>
</table>

## Data

| Country | Region | Laser survey | Points per m² | Id for `--providers` |
|---|---|---|---|---|
| [France](france.md) |  | IGN LiDAR HD | 10 or more | `fr-ign` |
| [The Netherlands](netherlands.md) |  | AHN6, AHN5 or AHN4, the newest at the place | 19 to 36 | `nl-ahn` |
| [Belgium](belgium.md) | Flanders | DHMV II, 2013 to 2015 | 19 to 65 | `be-vlg` |
| [Belgium](belgium.md) | Brussels | DHMV II, 2013 to 2015 | 19 to 65 | `be-bru` |
| [Germany](germany.md) | Bavaria | airborne laser scanning of the state | about 20 | `de-by` |
| [Germany](germany.md) | Rhineland-Palatinate | airborne laser scanning of the state | 10 to 30 | `de-rp` |
| [Germany](germany.md) | Berlin | airborne laser scanning, 2025 | about 22 | `de-be` |
| [Germany](germany.md) | Brandenburg | airborne laser scanning of the state, about 40% of it published | 31 in Potsdam | `de-bb` |
| [Germany](germany.md) | Saxony | airborne laser scanning, 2015 to 2023 | 4 to 24 | `de-sn` |
| [Germany](germany.md) | Saarland | airborne laser scanning, 2025 | about 4 | `de-sl` |
| [Spain](spain.md) | Mainland, Balearic Islands, Ceuta and Melilla | PNOA LiDAR, third survey (2023) in Aragon and the east of Extremadura, second (2015 to 2021) elsewhere | 8 to 10 in the third survey, 0.5 to 4 in the second | `es-pnoa-29, es-pnoa-30, es-pnoa-31` |
| [Spain](spain.md) | Navarra | PNOA LiDAR, survey of Navarra (2017) | 10 to 70 | `es-navarra` |
| [Spain](spain.md) | Canary Islands | PNOA LiDAR, third survey (2023) | about 5 | `es-canarias` |
| [Switzerland](switzerland.md) | Switzerland and Liechtenstein | swissSURFACE3D | 15 to 20, and 25 to 40 where flown since 2024 | `ch-swisstopo` |
| [Estonia](estonia.md) |  | airborne laser scanning, 2020 to 2023 | about 27 in towns, 3 elsewhere | `ee-maa` |
| [United States](united-states.md) |  | USGS 3DEP, survey by survey | 1 or more, often much more in cities | `us` |
| [New Zealand](new-zealand.md) |  | surveys of the regional councils since 2010, the newest at the place | 2 to 50, mostly 7 to 25 | `nz-linz` |
| [Canada](canada.md) | Ontario | national archive of regional surveys since 2016, the newest at the place | 7 to 50, mostly 13 to 25 | `ca-on-15, ca-on-16, ca-on-17, ca-on-18` |
| [Canada](canada.md) | New Brunswick | GeoNB, the newest of the surveys of 2015 to 2025 | 10 to 55 | `ca-nb` |
| [Canada](canada.md) | Cities of the west | CanElevation, surveys of 2016 to 2024 | 4 to 25 | `ca-vancouver, ca-chilliwack, ca-edmonton, ca-red-deer, ca-winnipeg` |
| [Canada](canada.md) | Quebec | national archive of regional surveys since 2017, the newest at the place | 10 to 100, mostly 20 to 90 | `ca-qc-17, ca-qc-18, ca-qc-19, ca-qc-20, ca-qc-21` |

Known limits of each: [provider notes](../plan/PLAN-PROVIDERS.md#12-after-the-netherlands-the-archive-germany-and-what-blocks-others). Licences: [DATA-LICENSE.md](../../DATA-LICENSE.md).

## See them in 3D

Start the server and the viewer page ([Quickstart](../../README.md#quickstart)), and put the
numbers of a place in the address: `http://127.0.0.1:5183/?lat=47.6161&lon=1.517&radius=150`.

To add a place or a country: [tools/gallery](../../tools/gallery/README.md).
