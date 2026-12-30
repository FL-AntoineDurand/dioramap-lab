// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
// New Zealand: laser surveys of the regional councils on OpenTopography,
// photographs in four bands and the national 1 m terrain model on LINZ's open data
// buckets, building outlines and parcels on LINZ's ArcGIS services. All CC BY 4.0.
//
// tools/providers/nz-surveys.py writes the two tables of surveys.

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "drivers.h"

#define LINZ_FEATURES "https://services.arcgis.com/xdsHIIxuCWByZiCB/arcgis/rest/services/"

static const provider_credit_t k_credits[] = {
    {"Toitū Te Whenua LINZ and regional councils, CC BY 4.0", "https://data.linz.govt.nz/"},
    {"OpenTopography", "https://opentopography.org/"},
};

// The islands, with the sea around them: there is no other country nearby.
static const double k_outline[][2] = {
    {165.9, -47.6}, {165.9, -45.6}, {168.2, -43.6}, {171.8, -40.2},  {173.0, -39.0},
    {171.8, -34.2}, {173.0, -33.9}, {176.4, -35.6}, {178.95, -37.2}, {178.95, -39.4},
    {175.0, -43.2}, {171.6, -46.6}, {168.4, -47.6}, {167.4, -47.7},
};

// ---------------------------------------------------------------------------
// Grid of the Topo50 maps, cut into smaller sheets for each scale
// ---------------------------------------------------------------------------

// A Topo50 map is 24 km wide and 36 km high. Its name is the row, two letters
// without I and O that go on southwards, and the column.
static const double k_map_w = 24000, k_map_h = 36000;
// North-west corner of map BA32.
static const double k_ba32[2] = {1756000, 5946000};

static bool topo50_map(double x, double y, char name[8], double* left, double* top) {
    static const char k_letters[] = "ABCDEFGHJKLMNPQRSTUVWXYZ";
    enum { LETTERS = 24, COLUMN = 32 };
    const int right = (int)floor((x - k_ba32[0]) / k_map_w);
    const int down = (int)ceil((k_ba32[1] - y) / k_map_h) - 1;
    const int row = LETTERS + down, column = COLUMN + right; // row 0 is AA
    if (row < 0 || row >= 3 * LETTERS || column < 1 || column > 99)
        return false;
    snprintf(name, 8, "%c%c%02d", k_letters[row / LETTERS], k_letters[row % LETTERS], column);
    *left = k_ba32[0] + right * k_map_w;
    *top = k_ba32[1] - down * k_map_h;
    return true;
}

// Photographs: "BA32_1000_3603.tiff" is, at the scale 1:1000, the third sheet of
// the 36th row of map BA32. At this scale a sheet is 480 m wide and 720 m high.
static bool photo_sheet(const provider_survey_t* survey, double x, double y, char* url,
                        size_t url_len, double bounds[4]) {
    char map[8];
    double left, top;
    if (!topo50_map(x, y, map, &left, &top))
        return false;
    const double w = 0.48 * survey->scale, h = 0.72 * survey->scale;
    const int column = (int)floor((x - left) / w), row = (int)ceil((top - y) / h) - 1;
    bounds[0] = left + column * w;
    bounds[1] = top - (row + 1) * h;
    bounds[2] = bounds[0] + w;
    bounds[3] = bounds[1] + h;
    const int n = snprintf(url, url_len, "%s%s_%d_%02d%02d.tiff", survey->url, map, survey->scale,
                           row + 1, column + 1);
    return n > 0 && (size_t)n < url_len;
}

// Terrain: one file per map.
static bool terrain_sheet(const provider_survey_t* survey, double x, double y, char* url,
                          size_t url_len, double bounds[4]) {
    char map[8];
    double left, top;
    if (!topo50_map(x, y, map, &left, &top))
        return false;
    bounds[0] = left;
    bounds[1] = top - k_map_h;
    bounds[2] = left + k_map_w;
    bounds[3] = top;
    const int n = snprintf(url, url_len, "%s%s.tiff", survey->url, map);
    return n > 0 && (size_t)n < url_len;
}

// ---------------------------------------------------------------------------
// Surveys
// ---------------------------------------------------------------------------

// Newest first.
#define LASER(name, x0, y0, x1, y1)                                                                \
    {                                                                                              \
        .edition = name,                                                                           \
        .url = "https://opentopography.s3.sdsc.edu/pc-bulk/" name "/" name "_TileIndex.zip",       \
        .bounds = {x0, y0, x1, y1},                                                                \
    }

// Newest first, but the finest photographs, of 12.5 cm and less, go before others
// up to four years newer. All have red, green, blue and near infrared.
#define PHOTOS(name, denominator, x0, y0, x1, y1)                                                  \
    {                                                                                              \
        .url = "https://nz-imagery.s3.ap-southeast-2.amazonaws.com/" name "/rgbnir/2193/",         \
        .scale = denominator, .bounds = {                                                          \
            x0,                                                                                    \
            y0,                                                                                    \
            x1,                                                                                    \
            y1                                                                                     \
        }                                                                                          \
    }

// clang-format off
static const provider_tile_index_t k_laser[] = {
    LASER("NZ25_Manawatu", 1750720, 5565120, 1833760, 5738640),
    LASER("NZ24_Auckland", 1723360, 5870400, 1778560, 5952480),
    LASER("NZ24_Auckland2", 1703680, 5871120, 1829440, 6010800),
    LASER("NZ24_BoP", 1855840, 5779680, 1978720, 5858880),
    LASER("NZ24_North", 1666240, 5971200, 1745919, 6072000),
    LASER("NZ24_Waikato", 1750720, 5808480, 1861120, 5962560),
    LASER("NZ24_Whanganui", 1811200, 5479440, 1908640, 5598240),
    LASER("NZ23_AbelTas_GB", 1552960, 5449200, 1606240, 5506800),
    LASER("NZ23_Banks", 1548681, 5138763, 1610787, 5172479),
    LASER("NZ23_Cant", 1489851, 5137864, 1569954, 5207444),
    LASER("NZ23_CantWaim", 1522240, 5186400, 1576960, 5200080),
    LASER("NZ23_Gisborne", 1958560, 5674560, 2092480, 5833680),
    LASER("NZ23_Hamilton", 1787680, 5803440, 1809760, 5831520),
    LASER("NZ23_Hawkes", 1861600, 5517600, 2032960, 5721360),
    LASER("NZ23_Porirua", 1748320, 5441280, 1768000, 5459280),
    LASER("NZ22_Kaikoura", 1522240, 5186400, 1678240, 5339040),
    LASER("NZ22_Otago", 1292800, 4952400, 1371040, 5060400),
    LASER("NZ22_Tasman", 1593280, 5402400, 1618720, 5454240),
    LASER("NZ22_ToS", 1581280, 5405280, 1657120, 5483760),
    LASER("NZ22_Wanaka", 1290456, 5037915, 1306078, 5053783),
    LASER("NZ22_Whanganui", 1778765, 5502881, 1864052, 5569831),
    LASER("NZ21_Dunedin", 1392640, 4912080, 1408960, 4919280),
    LASER("NZ21_Hutt", 1754800, 5424000, 1768000, 5443440),
    LASER("NZ21_Kapiti", 1761280, 5457120, 1788640, 5492760),
    LASER("NZ21_Nelson", 1614669, 5417423, 1650404, 5455542),
    LASER("NZ21_Onslow", 1310080, 4927200, 1342240, 4971840),
    LASER("NZ21_Otago", 1254859, 4996311, 1273620, 5015780),
    LASER("NZ21_OtagoCC", 1308160, 4827866, 1454080, 5025120),
    LASER("NZ21_Rakiura", 1225600, 4792560, 1231840, 4799760),
    LASER("NZ21_Ruapehu", 1816502, 5630152, 1826146, 5652773),
    LASER("NZ21_South", 1147840, 4822800, 1315360, 5043840),
    LASER("NZ21_Taranaki", 1664320, 5584817, 1779040, 5714880),
    LASER("NZ21_Tasman", 1521280, 5316000, 1625440, 5506800),
    LASER("NZ21_UpHutt", 1767040, 5439480, 1780480, 5449920),
    LASER("NZ21_Waikato", 1739680, 5645760, 1921120, 5967596),
    LASER("NZ20_Balclutha", 1339908, 4857625, 1362443, 4885494),
    LASER("NZ20_BoP", 1848160, 5692560, 2050240, 5871120),
    LASER("NZ20_Cant2", 1323520, 5004240, 1688320, 5360640),
    LASER("NZ20_Canterbury", 1550899, 5164826, 1584640, 5195821),
    LASER("NZ20_Hawkes", 1861600, 5517600, 2032960, 5721360),
    LASER("NZ20_Marlbo", 1576480, 5295840, 1721920, 5499600),
    LASER("NZ20_Westport", 1204480, 5061840, 1574560, 5486640),
    LASER("NZ20_Whanganui", 1761280, 5565120, 1803040, 5590320),
    LASER("NZ19_Gisborne", 1958560, 5674560, 2092257, 5833680),
    LASER("NZ19_Hamilton", 1788110, 5804110, 1809759, 5830849),
    LASER("NZ19_Waikato", 1828480, 5736480, 1907680, 5826480),
    LASER("NZ19_Wellington", 1742080, 5418961, 1756479, 5443439),
    LASER("NZ18_AmuriCant", 1415200, 5020800, 1609599, 5279279),
    LASER("NZ18_Banks", 1564000, 5138160, 1611039, 5172719),
    LASER("NZ18_BoP", 1852000, 5735760, 1977759, 5858159),
    LASER("NZ18_Canterbury", 1550560, 5164080, 1585120, 5217360),
    LASER("NZ18_Marlbo", 1624046, 5357758, 1700407, 5433070),
    LASER("NZ18_North", 1510240, 5971200, 1761280, 6223200),
    LASER("NZ18_PalmN", 1811680, 5509680, 1837120, 5539200),
    LASER("NZ18_Tasman", 1567840, 5407440, 1607680, 5450612),
    LASER("NZ17_GoldenBay", 1549945, 5370233, 1615972, 5517181),
    LASER("NZ17_Waikato", 1824507, 5858788, 1838238, 5888466),
    LASER("NZ16_AbelTas_GB", 1573777, 5448501, 1606230, 5490120),
    LASER("NZ16_Canterbury", 1344153, 4973955, 1571414, 5188438),
    LASER("NZ16_Kaikoura", 1589664, 5268786, 1707040, 5406000),
    LASER("NZ16_NAuckland", 1702720, 5897040, 1829439, 6010799),
    LASER("NZ16_North", 1731208, 6030800, 1735825, 6033975),
    LASER("NZ16_Otago", 1275745, 4857710, 1454203, 5045412),
    LASER("NZ16_Queen", 1254314, 4993130, 1279153, 5017143),
    LASER("NZ16_SAuckland", 1734114, 5870400, 1805438, 5921520),
    LASER("NZ16_Whangarei", 1725234, 6030259, 1743751, 6045892),
    LASER("NZ15_Alpine", 1435474, 5237997, 1543714, 5318339),
    LASER("NZ15_Huntly", 1748918, 5837406, 1833848, 5880800),
    LASER("NZ15_Mack_Cant", 1353072, 5073136, 1398666, 5124920),
    LASER("NZ15_Manawatu", 1750694, 5488490, 1859218, 5701285),
    LASER("NZ15_Rich_Motu", 1595215, 5412242, 1621446, 5454085),
    LASER("NZ14_Blenheim", 1650250, 5384958, 1697373, 5419626),
    LASER("NZ10_CAlpine", 1366164, 5187727, 1393170, 5208966),
    LASER("NZ10_HopeFault", 1609501, 5295002, 1637429, 5308602),
    LASER("NZ10_WHope", 1517795, 5271458, 1545040, 5283127),
    LASER("NZ10_Wairarapa", 1779191, 5431520, 1828863, 5483650),
    LASER("NZ10_Wellington", 1799215, 5462245, 1803736, 5467833),
};

static const provider_survey_t k_photos[] = {
    PHOTOS("canterbury/waimakariri_2026_0.04m", 1000, 1530400, 5193600, 1579360, 5210880),
    PHOTOS("canterbury/mackenzie_2025-2026_0.075m", 1000, 1354240, 5091360, 1431040, 5127360),
    PHOTOS("waikato/waikato_2025-2026_0.075m", 1000, 1751200, 5808480, 1816960, 5881200),
    PHOTOS("west-coast/grey_2025_0.075m", 1000, 1444960, 5277840, 1497280, 5308080),
    PHOTOS("bay-of-plenty/bay-of-plenty_2026_0.1m", 5000, 1852000, 5805600, 1909600, 5856000),
    PHOTOS("manawatu-whanganui/manawatu-whanganui_2026_0.1m", 5000, 1787200, 5524800, 1840000, 5564400),
    PHOTOS("otago/queenstown_2026_0.1m", 5000, 1244800, 4995600, 1288000, 5017200),
    PHOTOS("waikato/south-waikato_2025_0.1m", 5000, 1828000, 5755200, 1856800, 5798400),
    PHOTOS("waikato/waipa_2026_0.1m", 5000, 1782400, 5773200, 1835200, 5816400),
    PHOTOS("canterbury/christchurch_2025_0.05m", 1000, 1567840, 5178480, 1572640, 5182080),
    PHOTOS("hawkes-bay/napier_2024-2025_0.05m", 1000, 1928800, 5613360, 1937920, 5632080),
    PHOTOS("waikato/hamilton_2024-2025_0.05m", 1000, 1787680, 5802000, 1810720, 5832240),
    PHOTOS("auckland/auckland_2024_0.075m", 1000, 1703680, 5871120, 1829440, 6010800),
    PHOTOS("canterbury/ashburton_2025_0.075m", 1000, 1441600, 5105760, 1535680, 5181360),
    PHOTOS("canterbury/banks-peninsula_2025_0.075m", 1000, 1573600, 5145360, 1608640, 5169840),
    PHOTOS("canterbury/christchurch_2025_0.075m", 1000, 1549600, 5163360, 1587520, 5197920),
    PHOTOS("canterbury/waimate_2025_0.075m", 1000, 1399360, 5020800, 1458880, 5071200),
    PHOTOS("nelson/nelson_2025_0.075m", 1000, 1615360, 5417520, 1647520, 5449920),
    PHOTOS("waikato/matamata-piako_2025_0.075m", 1000, 1814080, 5802720, 1855840, 5847360),
    PHOTOS("wellington/carterton_2025_0.075m", 1000, 1808800, 5429040, 1848160, 5462880),
    PHOTOS("wellington/hutt-city_2025_0.075m", 1000, 1754560, 5424000, 1768000, 5443440),
    PHOTOS("wellington/kapiti-coast_2025_0.075m", 1000, 1762240, 5457840, 1787200, 5492400),
    PHOTOS("wellington/masterton_2025_0.075m", 1000, 1815040, 5444880, 1876000, 5483040),
    PHOTOS("wellington/porirua_2025_0.075m", 1000, 1751680, 5441280, 1764160, 5457120),
    PHOTOS("wellington/south-wairarapa_2025_0.075m", 1000, 1779040, 5391600, 1810720, 5452800),
    PHOTOS("wellington/upper-hutt_2025_0.075m", 1000, 1767520, 5439120, 1780480, 5449920),
    PHOTOS("wellington/wellington_2025_0.075m", 1000, 1742080, 5418960, 1756480, 5443440),
    PHOTOS("west-coast/buller_2024-2025_0.075m", 1000, 1461280, 5334000, 1527520, 5435520),
    PHOTOS("west-coast/westland_2024_0.075m", 1000, 1370560, 5190720, 1437760, 5272080),
    PHOTOS("bay-of-plenty/bay-of-plenty_2025_0.1m", 5000, 1852000, 5733600, 2051200, 5863200),
    PHOTOS("gisborne/gisborne_2024-2025_0.1m", 5000, 1981600, 5672400, 2082400, 5812800),
    PHOTOS("hawkes-bay/hawkes-bay_2024-2025_0.1m", 5000, 1880800, 5528400, 1948000, 5643600),
    PHOTOS("waikato/thames-coromandel_2025_0.1m", 5000, 1816000, 5866800, 1856800, 5956800),
    PHOTOS("waikato/hauraki_2025_0.125m", 5000, 1801600, 5852400, 1859200, 5902800),
    PHOTOS("waikato/otorohanga_2025_0.125m", 5000, 1758400, 5766000, 1796800, 5794800),
    PHOTOS("waikato/waitomo_2025_0.125m", 5000, 1739200, 5712000, 1808800, 5780400),
    PHOTOS("canterbury/waitaki_2023-2024_0.075m", 1000, 1357600, 4958880, 1450240, 5071920),
    PHOTOS("gisborne/gisborne_2023-2024_0.1m", 5000, 1957600, 5672400, 2092000, 5834400),
    PHOTOS("hawkes-bay/hawkes-bay-coast_2024_0.1m", 5000, 1904800, 5517600, 2034400, 5676000),
    PHOTOS("hawkes-bay/wairoa-flood_2024_0.1m", 5000, 1976800, 5665200, 1986400, 5672400),
    PHOTOS("manawatu-whanganui/palmerston-north_2024_0.1m", 5000, 1813600, 5517600, 1837600, 5539200),
    PHOTOS("otago/otago_2023-2024_0.1m", 5000, 1295200, 4902000, 1424800, 5017200),
    PHOTOS("wellington/porirua_2024_0.1m", 5000, 1746400, 5438400, 1768000, 5460000),
    PHOTOS("hawkes-bay/hawkes-bay_2023-2024_0.125m", 5000, 1861600, 5517600, 2034400, 5722800),
    PHOTOS("canterbury/kaikoura_2023_0.05m", 1000, 1652320, 5302320, 1658560, 5308800),
    PHOTOS("canterbury/hurunui_2023_0.075m", 1000, 1565920, 5211600, 1639360, 5297280),
    PHOTOS("canterbury/selwyn_2022-2023_0.075m", 1000, 1524160, 5164800, 1562560, 5188560),
    PHOTOS("canterbury/timaru_2022-2023_0.075m", 1000, 1449280, 5071200, 1465120, 5119440),
    PHOTOS("waikato/taupo_2023_0.075m", 1000, 1852480, 5700480, 1876480, 5721360),
    PHOTOS("canterbury/ashburton_2023_0.1m", 5000, 1492000, 5128800, 1511200, 5146800),
    PHOTOS("manawatu-whanganui/manawatu_2022-2023_0.1m", 5000, 1804000, 5532000, 1842400, 5557200),
    PHOTOS("southland/southland_2023_0.1m", 5000, 1177600, 4790400, 1304800, 5042400),
    PHOTOS("southland/invercargill_2022_0.1m", 5000, 1230400, 4822800, 1259200, 4866000),
    PHOTOS("hawkes-bay/hawkes-bay_2025-2026_0.2m", 5000, 1861600, 5517600, 2034400, 5722800),
    PHOTOS("manawatu-whanganui/manawatu-whanganui_2025-2026_0.2m", 5000, 1744000, 5478000, 1909600, 5715600),
    PHOTOS("nelson/nelson_2026_0.2m", 5000, 1614400, 5416800, 1650400, 5456400),
    PHOTOS("wellington/wellington_2025_0.2m", 5000, 1734400, 5388000, 1883200, 5496000),
    PHOTOS("west-coast/west-coast_2024-2026_0.2m", 5000, 1204000, 5082000, 1554400, 5488800),
    PHOTOS("canterbury/selwyn_2020-2021_0.075m", 1000, 1547200, 5165520, 1562080, 5182800),
    PHOTOS("canterbury/waitaki_2020-2021_0.075m", 1000, 1348000, 4958880, 1450240, 5093520),
    PHOTOS("waikato/otorohanga_2021_0.1m", 5000, 1756000, 5766000, 1799200, 5794800),
    PHOTOS("waikato/thames-coromandel_2021_0.1m", 5000, 1816000, 5874000, 1856800, 5956800),
    PHOTOS("bay-of-plenty/bay-of-plenty-east_2024-2025_0.2m", 5000, 1902400, 5690400, 2053600, 5841600),
    PHOTOS("bay-of-plenty/bay-of-plenty_2024_0.2m", 5000, 1844800, 5672400, 1924000, 5866800),
    PHOTOS("gisborne/gisborne_2024-2025_0.2m", 5000, 1957600, 5712000, 2094400, 5834400),
    PHOTOS("otago/otago_2025_0.2m", 5000, 1266400, 4826400, 1400800, 5074800),
    PHOTOS("canterbury/canterbury_2025_0.25m", 10000, 1501600, 5125200, 1693600, 5370000),
    PHOTOS("hawkes-bay/hawkes-bay_2023-2024_0.25m", 10000, 1861600, 5514000, 2034400, 5730000),
    PHOTOS("tasman/tasman_2024-2025_0.25m", 10000, 1530400, 5391600, 1626400, 5521200),
    PHOTOS("wellington/wellington_2024_0.25m", 10000, 1775200, 5384400, 1885600, 5499600),
    PHOTOS("northland/northland_2023-2024_0.3m", 10000, 1564000, 5967600, 1765600, 6198000),
    PHOTOS("bay-of-plenty/bay-of-plenty_2023-2024_0.2m", 5000, 1854400, 5769600, 2010400, 5859600),
    PHOTOS("canterbury/canterbury_2024_0.2m", 5000, 1422400, 5067600, 1578400, 5269200),
    PHOTOS("gisborne/gisborne_2023-2024_0.2m", 5000, 1957600, 5672400, 2089600, 5838000),
    PHOTOS("otago/otago_2023-2024_0.2m", 5000, 1345600, 4894800, 1427200, 4988400),
    PHOTOS("auckland/auckland_2024_0.25m", 10000, 1708000, 5881200, 1760800, 5960400),
    PHOTOS("marlborough/marlborough_2023_0.25m", 10000, 1602400, 5384400, 1722400, 5499600),
    PHOTOS("southland/southland_2023_0.25m", 10000, 1156000, 4822800, 1319200, 5046000),
    PHOTOS("waikato/waikato_2021-2023_0.3m", 10000, 1732000, 5643600, 1924000, 5974800),
    PHOTOS("waikato/waikato_2023-2024_0.3m", 10000, 1736800, 5701200, 1880800, 5974800),
    PHOTOS("gisborne/gisborne_2021-2023_0.2m", 5000, 1957600, 5672400, 2094400, 5834400),
    PHOTOS("bay-of-plenty/bay-of-plenty_2021-2022_0.2m", 5000, 1900000, 5690400, 2053600, 5841600),
    PHOTOS("marlborough/marlborough_2021-2022_0.25m", 10000, 1573600, 5290800, 1712800, 5420400),
    PHOTOS("taranaki/taranaki_2021-2022_0.25m", 10000, 1660000, 5578800, 1775200, 5715600),
    PHOTOS("manawatu-whanganui/manawatu-whanganui_2021-2022_0.3m", 10000, 1741600, 5478000, 1909600, 5744400),
    PHOTOS("canterbury/canterbury_2020-2021_0.2m", 5000, 1420000, 5064000, 1542400, 5226000),
    PHOTOS("canterbury/mackenzie_2021_0.3m", 10000, 1328800, 5046000, 1424800, 5161200),
    PHOTOS("canterbury/waitaki_2021_0.3m", 10000, 1372000, 4938000, 1458400, 5096400),
    PHOTOS("otago/otago_2019-2021_0.3m", 10000, 1256800, 4822800, 1405600, 5082000),
    PHOTOS("wellington/wellington_2021_0.3m", 10000, 1732000, 5384400, 1885600, 5499600),
    PHOTOS("canterbury/canterbury_2020_0.3m", 10000, 1506400, 5132400, 1612000, 5233200),
    PHOTOS("hawkes-bay/hawkes-bay_2019-2020_0.3m", 10000, 1856800, 5506800, 2034400, 5730000),
    PHOTOS("tasman/tasman_2020_0.3m", 10000, 1516000, 5312400, 1607200, 5427600),
    PHOTOS("bay-of-plenty/bay-of-plenty_2014-2015_0.125m", 5000, 1854400, 5784000, 1986400, 5859600),
    PHOTOS("canterbury/canterbury_2019_0.3m", 10000, 1482400, 5132400, 1602400, 5254800),
    PHOTOS("gisborne/gisborne_2017-2019_0.3m", 10000, 1967200, 5672400, 2092000, 5838000),
    PHOTOS("otago/otago_2017-2019_0.3m", 10000, 1204000, 4887600, 1434400, 5139600),
    PHOTOS("canterbury/canterbury_2017-2018_0.3m", 10000, 1324000, 4945200, 1540000, 5197200),
    PHOTOS("marlborough/marlborough_2017-2018_0.3m", 10000, 1602400, 5384400, 1722400, 5499600),
    PHOTOS("bay-of-plenty/bay-of-plenty_2016-2017_0.3m", 10000, 1847200, 5672400, 2058400, 5874000),
    PHOTOS("canterbury/kaikoura-earthquake_2016-2017_0.3m", 10000, 1544800, 5211600, 1708000, 5413200),
    PHOTOS("west-coast/west-coast_2016-2017_0.3m", 10000, 1232800, 5103600, 1506400, 5298000),
    PHOTOS("canterbury/canterbury_2015-2016_0.3m", 10000, 1352800, 5132400, 1612000, 5269200),
    PHOTOS("manawatu-whanganui/manawatu-whanganui_2015-2016_0.3m", 10000, 1765600, 5478000, 1909600, 5679600),
    PHOTOS("west-coast/west-coast_2015-2016_0.3m", 10000, 1439200, 5254800, 1554400, 5456400),
    PHOTOS("northland/northland_2014-2016_0.4m", 10000, 1564000, 5910000, 1760800, 6198000),
    PHOTOS("canterbury/canterbury_2013-2014_0.4m", 10000, 1314400, 5002800, 1463200, 5168400),
    PHOTOS("nelson/nelson_2014_0.4m", 10000, 1612000, 5413200, 1650400, 5456400),
    PHOTOS("canterbury/canterbury_2012-2013_0.4m", 10000, 1420000, 5060400, 1578400, 5218800),
};
// clang-format on

// Some surveys put the points seen from two flight lines, of any kind, in class 12.
static const provider_class_map_t k_classes[] = {{12, 1}};

static const provider_survey_t k_terrain[] = {
    {.url = "https://nz-elevation.s3.ap-southeast-2.amazonaws.com/new-zealand/new-zealand/dem_1m/"
            "2193/",
     .bounds = {1000000, 4700000, 2200000, 6300000}},
};

const provider_t provider_nz_linz = {
    .id = "nz-linz",
    .country = "New Zealand",
    .rev = 1,
    .epsg = 2193, // NZGD2000 / New Zealand Transverse Mercator; heights in NZVD2016
    .outline = k_outline,
    .n_outline = sizeof(k_outline) / sizeof(k_outline[0]),
    .tiles = {.find = driver_opentopo_index,
              .label = "New Zealand LiDAR",
              .indexes = k_laser,
              .n_indexes = sizeof(k_laser) / sizeof(k_laser[0]),
              .file_property = "URL"},
    .ortho_rgb = {.fetch = driver_cog_photos,
                  .label = "LINZ aerial photographs",
                  .layer = "1,2,3",
                  .surveys = k_photos,
                  .n_surveys = sizeof(k_photos) / sizeof(k_photos[0]),
                  .sheet = photo_sheet},
    .ortho_nir = {.fetch = driver_cog_photos,
                  .label = "LINZ infrared photographs",
                  .layer = "4,1,2",
                  .red_channel = 1,
                  .surveys = k_photos,
                  .n_surveys = sizeof(k_photos) / sizeof(k_photos[0]),
                  .sheet = photo_sheet},
    .terrain = {.fetch = driver_cog_terrain,
                .label = "LINZ 1 m terrain model",
                .surveys = k_terrain,
                .n_surveys = sizeof(k_terrain) / sizeof(k_terrain[0]),
                .sheet = terrain_sheet,
                .fill_holes = true},
    .buildings = {.fetch = driver_arcgis_features,
                  .label = "LINZ building outlines",
                  .url = LINZ_FEATURES "LINZ_NZ_Building_Outlines/FeatureServer/0",
                  .layer = "building_id"},
    .parcels = {.fetch = driver_arcgis_features,
                .label = "LINZ parcels",
                .url = LINZ_FEATURES "LINZ_NZ_Primary_Parcels/FeatureServer/0",
                .layer = "id"},
    .class_map = k_classes,
    .n_class_map = sizeof(k_classes) / sizeof(k_classes[0]),
    .noise_class = 7,
    .credits = k_credits,
    .n_credits = sizeof(k_credits) / sizeof(k_credits[0]),
};
