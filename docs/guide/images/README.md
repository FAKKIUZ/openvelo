# Screenshots used by the guides

Taken from the **simulator** (`sim/app/guide_shots.py`), not from a device: made-up rides and position, OpenStreetMap map data (© OpenStreetMap contributors). English, day theme unless the name says night. Each file is 240x320.

**When a screen below changes, retake the pictures** (`sh sim/app/build.sh && sim/app/run.sh`, stop the server, then `python3 -B -I sim/app/guide_shots.py`; 3 to 4 minutes) and look at every file before you commit. The clock and battery in the status bar are the simulator's. Also record the change in `docs/STATO.md`.

| File | Screen | Used in |
|---|---|---|
| `first-start-language.png` | first start: language | install.md |
| `first-start-storage.png` | first start: prepare the storage (card without `openvelo/`) | install.md |
| `home.png` | Home | README.md, user-guide.md |
| `history.png` | History | user-guide.md |
| `settings.png` | Settings, top of the list | user-guide.md |
| `settings-map.png`, `settings-map-end.png` | Settings > Map | maps.md |
| `ride-turn-card.png` | data page with the turn card | README.md, user-guide.md |
| `ride-map-day.png`, `ride-map-night.png` | map with route, day and night | README.md, user-guide.md, maps.md |
| `climb.png` | climb page | README.md, user-guide.md |
