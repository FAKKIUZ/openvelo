# Data sources and capabilities

Decision records: [ADR 002](../adr/002-data-sources-and-events.md), [ADR 007](../adr/007-schema-framework.md). Task T1.3. **Specification only: it authorises no device operation.** Nothing here has run on a device.

## 1. Registry
The set of sources is fixed at compile time in `firmware/components/core/include/datasource_defs.h`; the API is in `datasource.h`. Producers publish, consumers read snapshots. There is no subscription and no event bus yet (ADR 002, later work). No producer or consumer is connected yet: the imported `stats` module is unchanged and uses its own units.

| Type | C value | Notes |
|---|---|---|
| `number` | `double` | finite only, in the canonical unit |
| `bool` | `bool` | |
| `enum` | index into the value list | files carry the value **name** |
| `text` | UTF-8, at most 47 bytes | cut at a character boundary; the encoding is not otherwise checked |

## 2. Units
Values are stored in SI units; the UI converts for display. `decimals` is a hint for the **displayed** unit (for example km/h), not for the canonical one.

| `quantity` | `unit` |
|---|---|
| `speed`, `vertical_speed` | `m/s` |
| `distance`, `altitude` | `m` |
| `duration` | `s` |
| `ratio` (gradient, battery level) | `1` (0.05 = 5 %) |
| `count` (gear position) | `1` (a whole number) |
| `angle` (latitude, longitude, heading) | `rad` (heading clockwise from true north) |
| `frequency` (heart rate, cadence) | `Hz` (shown as bpm / rpm) |
| `power` | `W` |
| `temperature` | `K` |

## 3. Validity and age
The time base is `esp_timer_get_time()`: monotonic, microseconds since boot, **independent of GNSS and RTC**. Ages are not comparable across a reboot and are never stored in files.

- **invalid:** never published, invalidated, or reset. There is no value; `age_ms` is 0.
- **valid:** published and `age_ms < stale_ms`, or `stale_ms == 0`.
- **stale:** `age_ms >= stale_ms`. The last value is available but must not be shown as current.
- `age_ms` = time since the last publish, in whole milliseconds, saturating at `UINT32_MAX`.
- Publishing a value that cannot be represented (non-finite, enum index out of range, null text) invalidates the source. A type mismatch or unknown id changes nothing.
- `stale_ms == 0` is for totals and averages. The `stale_ms` figures are **provisional**: not measured, to be reviewed with the real producers.

### Concurrency
Every publish, invalidate and read copies one slot inside a single `portMUX` critical section, and the timestamp is taken inside it. A sample is therefore never torn and its age belongs to its value.

Limits of the guarantee:
- **One source at a time.** There is no snapshot of several sources: latitude and longitude read one after the other may belong to different fixes, and `ds_reset` clears sources one by one. A consumer that needs a consistent group needs a new API (not in T1.3).
- Not for interrupt handlers.

Host verification: the shim maps the critical section to a recursive mutex. `test_datasource_mt` runs concurrent publishers, invalidation, reset, clock and readers and checks for torn samples (`make test`, and under ASan/UBSan). `make san` also runs it under ThreadSanitizer, with a negative control built without the lock that must report a data race. That control can rarely stop on its own torn-sample assertion first, and `make tsan` then fails: see "Intermittent TSan anomaly" in `ovroute-test-results.md`. The waypoint list read by the map (`app/main/ov_climb.c`) has the same pair of checks.

**Not verifiable without hardware** (gate H2): the real spinlock between the two cores, interrupt masking, task priorities and priority inversion, time spent with interrupts disabled (a slot copy of a few tens of bytes; not measured), cost of `esp_timer_get_time()` inside the section, and behaviour under real producer rates. A mutex on the PC shows that the code takes the lock where needed, not that the target performs acceptably.

### Power-on self-test and link check
`ds_selftest` (`datasource_selftest.h`) checks the table, lookup and one publish/read round trip per type, then resets the registry. `app_main` runs it before anything else. It has run on the PC only.

The linker drops functions that nothing calls, so a successful build does not show that code is in the image. `tools/check_fw_link.py`, run by `make fw-build`, fails unless every source of `activity`, `core` and `geo` is compiled and every function of the registry headers is in `openvelo.elf` (`ds_type_name` excepted: host generator only). `stats`, `activity`, `geo` and the drivers have no caller yet and are **not** in the image.

## 4. Id stability
- Id syntax: `segment(.segment)+`, segment `[a-z][a-z0-9_]*`, at most 47 characters.
- For a released id, `type`, `quantity` and `unit` never change, and the meaning does not change. A different meaning needs a new id.
- Enum values are append-only. Readers must ignore a value they do not know.
- `decimals` and `stale_ms` may change.
- Removing or changing an id is a breaking change: new major of `openvelo.datasources` and of the configuration schemas that name sources, with a migration.
- C symbols and numeric `ds_id_t` values are not stable and never leave the firmware.
- `test/golden/datasource_ids.txt` records ids, types, units and enum values. The test fails on a removal, a change, a reorder, or an unrecorded addition. It is edited by hand. Until the first release a breaking edit is allowed if it is reviewed.

## 5. Generated files
`tools/gen_caps.c` compiles the same table as the firmware and writes `generated/datasources.json` and `generated/caps.json`. `make gen` rewrites them; `make gen-check` (part of `make check` and `make san`) fails if they differ. The output has no timestamps or machine data. The firmware version is read from `PROJECT_VER` in `firmware/CMakeLists.txt`.

## 6. `caps.json`
What a build offers: board model, build version, format majors (defined and supported), data-source major and count (the list is in `datasources.json`), widget types and limits.

- **Identity is board model and build only.** No serial number, MAC address, pairing data or other per-unit or personal datum. The closed schema rejects extra fields.
- It makes **no compatibility claim**; that is `compat/compat.json` (ADR 006).
- `widgets` and `limits` have `status: "provisional"`. No widget is implemented. The limits are placeholders, not estimates from a model and not measurements; they were reviewed in T1.5, left unchanged ([budget](memory-performance-budget.md), section 9) and are to be confirmed on hardware (gate H2).
- `formats`: for each format, `defined_majors` are specified in `schemas/`; `supported_majors` are those the firmware handles (reads or writes the file, or compiles in what it describes). Today only `openvelo.datasources` is supported; see [config-formats.md](config-formats.md).
- `limits` also bound the screen grid (`max_grid_columns`, `max_grid_rows`). The change to `openvelo.caps` v1 was made in place because nothing is released.

## 7. Schemas
`schemas/datasources/` and `schemas/caps/`. The validator subset (ADR 007) cannot express per-type field rules or uniqueness of ids; `ds_table_check` and `test/policy/test_caps.py` enforce them.
