# `.ovroute` v1: implementation and test results (T1.6)

Date: 2026-12-07 (figures of T1.6; later runs in [climb-detection.md](climb-detection.md)). Everything below ran **on the PC** (host, or the approved ESP-IDF container for sanitizers). Nothing ran on a device or was built for the ESP32-S3.

## Implementation
| Part | Where |
|---|---|
| Generator and Python verifier | `tools/ovroute.py` |
| Windowed C reader | `firmware/components/nav/{include/ovroute.h, src/ovroute.c}` |
| GPX fallback (index over the GPX, read only) | `firmware/components/nav/{include/ovgpx.h, src/ovgpx.c}` |
| Shared types, CRC, UTF-8, integer geometry | `firmware/components/nav/{include/ovroute_types.h, include/ovutil.h, src/ovutil.c}` |

`nav/` has no `CMakeLists.txt`: the firmware build does not include it. `caps.json` is unchanged.

## Reference files
Synthetic GPX in `test/fixtures/route/`; expected outputs and `SHA256SUMS` in `test/golden/ovroute/`. `annotated.ovroute` carries turns and climbs supplied through the writer input. Rewrite them only on purpose: `python3 -B -I test/nav/test_route.py --update-golden`.

## Results
| Run | Result |
|---|---|
| `make check` | pass: C tests, 22 route tests, 124 policy tests, 92/92 schema examples, simulator golden |
| `make san` (ASan, UBSan; TSan for the registry) | pass in the last complete run, after one intermittent failure (below) |

**Intermittent TSan anomaly.** The first run of `make san` after the review fixes failed in its `tsan` step (the concurrency test of the data-source registry, whose sources T1.6 does not change). The output was not saved: **cause unknown**. The following runs passed: the `tsan` step three times on its own, then a complete `make san`.

Seen again on 2026-12-22, this time with the output: the test built with the lock passed, and the negative control (`tsan_ds_nolock`) stopped on its own torn-sample assertion (`test_datasource_mt.c:87`) before ThreadSanitizer printed a report, which is the only outcome the Makefile accepts. It did not happen again in 60 repeated runs of that control (measured on PC). This may explain the first failure, but cannot be confirmed without its output. If `tsan` fails this way, the locked code is not at fault.

On 2026-12-23 the waypoint control (`tsan_climb_nolock`) once ended without any report, while other builds ran on the PC; alone it passed 6 times out of 6. Since then `make tsan` runs a negative control up to 5 times and accepts one race report; the tests with the lock still have to pass at the first run.

| Covered | By |
|---|---|
| Round trip writer to C reader, exact; waypoint fields | `test/nav/test_route.py` |
| Determinism: references, repeated runs, two processes with different hash seed and locale | same |
| `cos_q30`, distance and subdivision, C equal to Python (410 pairs, extremes included) | same |
| Fallback equal to the Python reference on every point, box and waypoint | same |
| All sections at maximum (4111696 bytes) accepted; one over a limit refused by writer and both readers | same |
| Each rule of 6.1 violated alone with CRCs recomputed; hostile GPX | same |
| Totals unchanged after reading the blocks repeatedly | `test/test_ovroute.c` |
| Point limits over several segments; element inside a text field; the XML cases of section 8; same field lengths in both | `test/nav/test_route.py` |
| Truncations, byte and word mutations (stale and recomputed CRC), random changes, read failures, change after open | `test/test_ovroute.c` |

The mutation tests are a fixed, deterministic set, not coverage-guided fuzzing.

## State size (`sizeof` on the PC, 64-bit)
| Structure | Bytes |
|---|---|
| `ovr_t` (reader) | 36504 |
| `ovg_t` (GPX fallback) | 369520 |

The fallback is below the 435744 estimated in section 8 of the specification. These are structure sizes, not heap or stack measurements on the device.

## Limits and differences found
- Distance-to-box search for off-route and rejoin, and "next turn" lookup, are navigation logic: **not part of T1.6**. The reader provides blocks, boxes and indexed records.
- The fallback XML reader is not a complete parser: beyond the checks of section 8, it may accept some ill-formed XML that the generator refuses. The generator's parser (expat) applies older name rules and can refuse a few non-ASCII names that the fallback accepts.
- The fallback counts the points it produces, not repeated input points, and applies its limits to `rtept` read before the first `trkpt`; the generator differs in these two edge cases.
- Records read again after open (turns, waypoints, breaks, strings) are not checked against their section CRC a second time.
- Generator time and memory near 2000000 input points are not measured; a hostile track can make simplification very slow.
- The 64 MiB GPX limit is not tested.
- `caps.json` does not list `openvelo.route` yet (section 5): deliberately left unchanged.
- **Not verified on hardware:** memory use and performance on the ESP32-S3 are unknown (gate H2/H4). **Not compiled for Xtensa:** the `nav/` sources have only been built for the PC.
