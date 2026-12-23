# Maps

OpenVelo draws offline vector maps in the Mapsforge format. Maps are published in a separate project:

**[openvelo-maps](https://github.com/FAKKIUZ/openvelo-maps)**: pick your country and region, download three files per region (`.map`, `.ovroads`, `.ovtowns`), and copy them to the device. The project's page has the up-to-date list of countries, the install steps and how to build a region yourself.

Maps are built from OpenStreetMap data (© OpenStreetMap contributors, ODbL) and refreshed on a rotation, so check the "Updated" column. They contain roads, cycleways, water, railways, place names and points useful on a ride (drinking water, food, shops, bike shops, toilets, pharmacies, stations). Buildings, land use and sidewalks are left out to keep files small.

## The three files

| File | Used for |
|---|---|
| `<region>.map` | the map you see |
| `<region>.ovroads` | street names and finding a way back to your route |
| `<region>.ovtowns` | the town name sign above the map |

A region works without the last two, with less: no street names and no rejoin guidance.

## Where they go

On the device's eMMC, inside OpenVelo's own folder:

```
openvelo/maps/<continent>/<country>/<region>/<region>.map
                                              <region>.ovroads
                                              <region>.ovtowns
```

Never put files outside `openvelo/`. OpenVelo reads, but never writes, the original firmware's `MAP/` folder.

## Three ways to get maps onto the device

1. **Over Wi-Fi from the device.** Settings > Map > Manage maps. Pick a region; every file is checked with SHA-256 and the download can resume. It needs a Wi-Fi network you saved in Settings > Connections > Wi-Fi networks, and time. From the next version the ride key does nothing during the download: leave the page first to start a ride. Used on a real unit; if it does not work for you, use USB.
2. **From the phone.** Settings > Map > Manage maps, then "Get from phone" (the device creates a Wi-Fi network, you open the page it shows).
3. **Over USB.** Turn on Settings > System > USB drive, connect the cable, copy the region folder into `openvelo/maps/`. **Eject the disk from the computer before unplugging.** Pulling the cable can corrupt a map.

Restart the device after adding or removing a map.

## Remove or update

- Over USB: delete or replace the region folder, eject, restart.
- On the device: Manage maps, swipe a map to the left to delete it. A deleted map disappears at the next restart.

## Layers and labels

| | |
|:--:|:--:|
| ![Settings > Map](images/settings-map.png) | ![Settings > Map, end of the list](images/settings-map-end.png) |

*Simulator screenshots.*

Settings > Map has:
- **Map layers**: choose what the map shows.
- **Useful places**: which kinds of points appear. (Also a quick on/off tile in the pause menu.)
- **Street names**, **Place names** and the **Town sign** (needs `.ovtowns`), **Rejoin**, **Directions**.
- **Auto zoom**: brings the map back to the 100 m scale about a minute after you change it by hand.

## Limits

- Guidance back to your route (Rejoin) uses one roads file at a time: it cannot find a way that crosses from one region into another.
- Large regions use a lot of memory and storage. Italy is 20 regions, about 1.6 GB.
- Missing country? See "Build on your PC" in the openvelo-maps README.
