# Map distribution

Status: build, publication and the device download screen exist. Device download measured with a test build (2026-12-16: 47.1 MB in 228 s, 207 KB/s, lowest free internal RAM 31 KB) and later over Wi-Fi from the release (2026-12-17, "Gestisci mappe" in `ota_0`). With the larger receive window, the faster file check and 8 KB card writes (2026-12-30, test build, one download, Bluetooth on): 16.25 MB in 78 s, of which 56 s network, 7 s writing to the card, 12 s connections (4 s per file), 2 s check; a stopped download continued from where it was; lowest free internal RAM 48.4 KB.

## Build one map tile
`tools/maps/build_map.sh <extract.osm.pbf> <name> <south> <west> <north> <east> [style]` writes `<name>.map` (Mapsforge v3, zoom intervals `5,0,7 / 10,8,11 / 14,12,21`, type `hd`).
Styles: `openvelo` (full), `openvelo-light`, `openvelo-viaggio` (`tools/maps/tag-<style>.xml`).
It needs Java, Osmosis (`OSMOSIS_HOME`) and the Mapsforge map-writer plugin; it downloads nothing.
Check (PC, 2026-12-16): Bergamo (45.45,9.38 .. 46.12,10.25) from the Nord-Ovest extract gives 47132906 bytes against 47132853 for the map in use; the difference is the comment and the date. Osmosis took 17 min on 4 cores.

## On the device
Maps live in `openvelo/maps/`, loose or in folders up to three levels deep (`europe/italy/lombardia/`). The firmware opens at most 4 `.map` files (`MAX_MAPS` in `mapview.c`): those in folders first, then the loose ones, and, as the position changes, a file whose rectangle holds it replaces one that does not; a file name seen twice is opened once, the copy in a folder (so a downloaded map wins over an older loose copy). Routing opens one `.ovroads` at a time: among the files whose rectangle holds the rider, the one that worked last, then the others until one finds a way. A route that needs two files is not computed. Town borders for the town sign come as one `<area>.ovtowns` per area, of any size; only the towns within about 11 km of the rider are kept in memory (max 1 MiB), read again after about 5 km. The older `comuni.ovtowns` is still read, last. A file sent by the phone that replaces an existing one waits as `<name>.new` and is installed at the next start, like a download. Upload: phone page on the device Wi-Fi (`/map`) or the USB disk.

Settings > Map > "Gestisci mappe" (`ov_mappages.inc`) lists the maps on the card and, over a saved Wi-Fi network (`ov_mapnet.c`), reads `index.json` and the catalog of a country and downloads one area with `ov_mapdl.c`: files go into `<name>.<8 hex of sha256>.part` (continued with `Range` after a drop), are checked against `sha256`, then marked `*.new`. `ov_mapdl_apply()` puts them in place at the next start, before any map is open, and deletes the files the rider marked `*.del`. `<name>.sha` beside each file holds the installed hash. More than 4 maps cannot be loaded at once. Downloaded over a real Wi-Fi network on the device; a rider far from any saved network once stayed on "Collego il Wi-Fi" (not investigated).

## Catalog
Maps are published as assets of releases in `FAKKIUZ/openvelo-maps`, one release per country (tag e.g. `europe-italy-8`), each with its own `catalog.json`; files are fetched from `base` + `name`. `index.json`, the only asset of the release tagged `index`, gives the current `catalog` address of each country: `{"version": 1, "countries": [{"path": "europe/italy", "date": "...", "catalog": "https://.../catalog.json"}]}`. `tools/maps/release.py` checks a build before it goes public and updates the index.

`python3 -B -I tools/maps/catalog.py <maps-dir> <release-tag> <YYYY-MM-DD>` writes it. `<maps-dir>` mirrors `openvelo/maps/`:

```
europe/italy/lombardia/lombardia.ovtowns
europe/italy/<region>/<region>.map
europe/italy/<region>/<region>.ovroads
europe/<country>/<country>/<country>.map  small countries (under about 300 MB), not split: folder and id repeat, e.g. europe/switzerland/switzerland
europe/<country>/<country>/<country>.ovroads, .ovtowns
```

```json
{"version": 1, "date": "2026-12-16",
 "base": "https://github.com/FAKKIUZ/openvelo-maps/releases/download/maps-2026-12/",
 "regions": [{"id": "lombardia", "name": "Lombardia", "path": "europe/italy/lombardia",
   "files": [{"name": "lombardia.map", "size": 1, "sha256": "..."},
             {"name": "lombardia.ovroads", "size": 1, "sha256": "..."}]}]}
```

The same tree continues under `asia/`, `north-america/`, `central-america/`, `south-america/` and `oceania/`; in the United States the folder above the areas is a part of the country (`us-west`, `us-midwest`, `us-northeast`, `us-south`), not the country. In `oceania/` it is `australia` or `pacific` (island areas of several countries). In `central-america/` it is `mainland` (one area per country, such as Costa Rica or Panama) or `caribbean` (one area per island or country). In `south-america/` Brazil is split into `brazil-north` and `brazil-south`, and `guianas` holds Guyana, Suriname and French Guiana.

`path` is relative to `openvelo/maps/`. Asset names are unique within a release. A file needs a download when its `sha256` differs from the installed one.

## Refresh
`refresh.yml` in `openvelo-maps` runs on the 1st of each month and rebuilds, one country at a time, the countries of that month's continents (Europe in January, April, July, October; Asia and Oceania the month after; Americas and Africa the month after that). Tried once on a month without countries; first real rebuild is 1 January (Europe). The index holds at most 160 countries (firmware limit). Versions up to 0.5.1 stop at 64 and reject a longer index: they must be updated to download maps.

## Licence
Map data: (c) OpenStreetMap contributors, ODbL. Every published map needs that credit; the build script writes it in the file comment.
