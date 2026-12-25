# Interface design direction

Direction decided by the project lead (2026-12-07). **Status:** the ride screen is a prototype awaiting review; it has only run in the PC preview (`sim/preview/`). Nothing was seen on the device panel.

## Rules for every screen (ride, sensors, map, climb, menu, graphs)
- Two themes, day and night, with the **same layout** and the same colour roles. Screens use roles, never colour values.
- Large, glanceable numbers; clean icons from one set; no decoration; no meaning carried by colour alone (add an icon, arrow or word).
- Theme choice: automatic (sunrise/sunset), day, night. A change must not flash.
- Animations: few and light.

## Colour roles
Values are in `firmware/components/ui_engine/src/ov_theme.c`.

| Role | Used for |
|---|---|
| `bg`, `surface`, `line` | background, bands and bars, hairlines |
| `text`, `muted` | values, labels |
| `speed` | speed; also the selection and buttons |
| `nav` | route, destination, climb, GNSS fix |
| `sensor` | body and bike sensors |
| `warn` | alerts |
| `grade[5]` | climb profile, climbs on the route profile: < 3 %, < 6 %, < 9 %, < 12 %, steeper; all but the third are also the colours of training zones 3-6 (`theme_zone()` in `app/main/theme.c`) |

Text and accent roles keep at least 4.5:1 contrast on `bg` and `surface`; `nav`, used only for icons and the route line, at least 3:1 (`sim/preview/test_theme.c`). Contrast computed from RGB values says nothing about a transflective panel in sunlight: to be judged on hardware.

## Type and icons
Large numbers use Lato Bold (SIL OFL 1.1, `tools/fonts/`), converted to numeric-only 4 bpp fonts by `tools/gen_fonts.py` (`ov_fonts.c`). Icons are rounded strokes drawn by `ov_glyph.c`. Labels use LVGL's Montserrat 14/20, which has no accented letters.

## Theme switching
- Night when the sun is below the horizon (-0.833 degrees, dead band +-0.2 degrees), computed from the last valid position and the UTC time. Without either, the current theme is kept (day after start).
- Transition: a veil in the new background colour fades in (450 ms), the colours change, the veil fades out. Brightness moves one way only; the content is hidden for a moment at the middle.

## Not done
- The theme choice is not saved. `settings.json` and the theme schema have no automatic mode and no functional roles; changing them needs a reviewed schema change.
- Only the ride screen is designed; the other screens only follow the colours.
- Backlight level at night.
- Cost of the stroke drawing and of the full-screen fade on the ESP32-S3: **not measured** (gate H2).
