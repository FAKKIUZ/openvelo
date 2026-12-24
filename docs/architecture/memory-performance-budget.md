# Memory and performance budget (T1.5)

Status: **approved at R1 as a design baseline** (2026-12-07). Except where a line says so, nothing here was measured on a CC700 Pro. A budget is a plan with limits, not a proof that the product fits or is fast; the approval does not certify compatibility with the real device and authorises no installation or hardware test.

Explicitly **open**: the internal RAM budget of the Wi-Fi and BLE scenarios (section 4), the measurements that cannot be taken on the device (section 10), and verification of the real hardware specification ([hardware notes](../hardware/README.md)). No planned feature is dropped because of these open points.

## 1. How to read the numbers

| Basis | Meaning |
|---|---|
| MEASURED-BUILD | read from an ELF, map file, archive or image produced on the PC by the Xtensa toolchain |
| MEASURED-QEMU | heap or stack figure from the probe running in `qemu-system-xtensa`; sizes only, **never times** |
| MEASURED-HOST | file or data size on the PC |
| CALCULATED | arithmetic on constants in our code or configuration, or a sum/difference of measured figures |
| ESTIMATED | engineering assumption for something not written or not measurable here |
| REPORTED | third-party statement, not verified by this project |
| PROPOSED | a target or ceiling to be agreed, not a property of anything |
| HYPOTHESIS | a what-if about an optimisation **not applied and not verified**; never part of a budget total |

Column **HW**: `-` no hardware needed for the figure itself; `H2` / `H4` the gate that would allow confirmation ([gates](device-safety-and-recovery.md)). No gate is open.

Kinds are exclusive, so nothing is counted twice: **static** (`.data`, `.bss`, code placed in internal RAM; fixed at link time), **stack** (task stacks, allocated from the heap but listed only as stacks), **buffer** (large named I/O and display buffers, listed only here), **heap** (all other dynamic allocations), **reserve** (space held for something not designed yet), **image** (flash).

Reproduce the PC measurements with `make budget` (container, no network, no device; output in `build/budget/`). `make policy` checks the sums of the six marked tables only; the other tables are not machine-checked.

**Not reproducible with `make budget`:** the per-variant radio figures (Wi-Fi only, BLE only, TLS, IRAM options, PSRAM allocation options) in sections 3, 4 and 6 come from one-off builds of a modified probe kept outside the repository. Same toolchain and project `sdkconfig` with the stated overrides; MEASURED-BUILD, link size only, never run.

## 2. Configuration measured
ESP-IDF 5.4.2, `-Os` (`mapfile.c` `-O2`), the project's current `sdkconfig`, **not modified**: CPU **160 MHz**, instruction cache 16 KB, data cache **32 KB**, octal PSRAM 80 MHz.

**160 MHz is the reference configuration.** 240 MHz is a possibility to verify on hardware, not applied: the hardware notes report a 240 MHz part ([hardware notes](../hardware/README.md), REPORTED) and `sdkconfig.defaults` does not set the frequency. The clock would be 50 % higher (CALCULATED); the real speed gain (M11) and power cost (M12) are unknown. Fix the frequency of each performance measurement before taking it. A 64 KB data cache would take 32 KB more internal RAM from the tables below.

## 3. Build measurements

Probe images link the drivers and modules (and LVGL, or Wi-Fi station + NimBLE) only to keep them in the ELF. They are **not firmware** and must never be flashed.

| Image | `.bin` bytes | Flash code + rodata | Static D/IRAM | Basis |
|---|---|---|---|---|
| Current firmware (stub) | 202,160 | 135,720 | 53,775 | MEASURED-BUILD |
| Platform probe | 349,168 | 272,868 | 65,235 | MEASURED-BUILD |
| Platform + LVGL probe | 581,568 | 505,180 | 65,803 | MEASURED-BUILD |
| Platform + radio probe | 1,009,152 | 878,320 | 138,855 | MEASURED-BUILD |

- The "platform + radio" probe above links Wi-Fi station and a minimal NimBLE, without TLS and without most BLE roles. The variants below supersede it for planning.

| Variant (one-off build) | `.bin` bytes | Static D/IRAM, probe `.bss` included | Added to the platform probe (67,859) | Basis |
|---|---|---|---|---|
| Wi-Fi | 835,328 | 116,087 | 48,228 | MEASURED-BUILD / CALCULATED |
| Wi-Fi + TLS (HTTP client) | 942,912 | 117,639 | 49,780 | MEASURED-BUILD / CALCULATED |
| BLE (GAP, GATT client and server calls) | 644,320 | 106,351 | 38,492 | MEASURED-BUILD / CALCULATED |
| Wi-Fi + BLE | 1,017,984 | 141,775 | 73,916 | MEASURED-BUILD / CALCULATED |
| Wi-Fi + BLE + TLS | 1,125,072 | 143,327 | 75,468 | MEASURED-BUILD / CALCULATED |

- Probe D/IRAM figures exclude the probe's own 2,624 bytes of `.bss`.
- The separate 16,384-byte IRAM region is full in every image (16,383 used); further IRAM code is already inside the D/IRAM figures.
- D/IRAM capacity for static data and heap with this configuration: **341,760** bytes (MEASURED-BUILD, `esp_idf_size`). The ROM and the start-up code take part of it at run time; the real free heap needs H2.

### LVGL 9.2.2: before and after the linker

| Quantity | Bytes | Basis |
|---|---|---|
| Archive `liblvgl9.a`, all objects, before the linker (text+rodata / data / bss) | 457,642 / 80 / 476 | MEASURED-BUILD |
| Kept by the linker in the probe (flash code / rodata / RAM) | 171,898 / 55,079 / 552 | MEASURED-BUILD |
| Image growth of the probe caused by LVGL | 232,400 | CALCULATED |
| **Included in the current firmware** | **0** | MEASURED-BUILD |

The probe uses labels, bars, charts and fonts 14 and 28. A product that uses more of LVGL keeps more. Fonts before the linker: Montserrat 14 = 13,645, 20 = 21,799, 28 = 37,297, 48 = 96,725 bytes. Proprietary and unverified fonts stay disabled (guard in `tools/budget_probe/gen_lv_conf.sh`).

### LVGL heap and stack in QEMU

Model widgets (container plus labels, bar or chart), not product widgets. No PSRAM, C library allocator, one 240x60 partial buffer. All MEASURED-QEMU.

| Case | Held after first render | Peak |
|---|---|---|
| `lv_init` / display object | 2,104 / 4,168 | |
| 1 number | 872 | 1,480 |
| 12 number | 7,400 | 8,056 |
| 12 text | 4,768 | 5,220 |
| 12 bar | 7,504 | 7,952 |
| 12 icon | 4,768 | 5,328 |
| 12 shape | 2,016 | 2,472 |
| 1 graph, 60 / 240 points | 1,112 / 1,832 | 1,564 / 2,284 |
| 12 graph, 60 points | 11,052 | 11,524 |
| 12 graph, 240 points | 19,692 | 20,144 |
| 6 / 12 / 32 mixed | 3,212 / 6,248 / 16,328 | 3,820 / 6,932 / 17,012 |

- 200 screen switches: 0 bytes lost, largest free block unchanged (278,528). This does not exclude fragmentation with the real mix of allocations (H2).
- Stack used by the UI task: 4,272 bytes. Real widgets, themes and input handling will use more.
- Registry: 28 sources, 1,792 bytes of static slots, `ds_sample_t` 56 bytes (MEASURED-BUILD / QEMU).

## 4. Internal RAM budget
Capacity 341,760 bytes. Safety margin **68,352** bytes (20 %), kept free for fragmentation, interrupt-time allocations and errors in the estimates. `CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL` (65,536) is a pool **inside** this capacity from which DMA and internal-only buffers are served; it is not an extra line.

### 4.1 Riding, radio code not linked
<!-- budget id=ride capacity=341760 margin=68352 total=264171 expect=fits -->
| Line | Kind | Bytes | Basis | Source | HW |
|---|---|---|---|---|---|
| Platform + LVGL static | static | 65803 | MEASURED-BUILD | section 3 | - |
| IDF tasks (IPC x2, idle x2, timer service, esp_timer) | stack | 11264 | CALCULATED | `sdkconfig` stack sizes | H2 |
| GNSS and nRF link tasks | stack | 10240 | CALCULATED | `gps.c` 6144, `nrf_link.c` 4096 | H2 |
| UI, map, activity and control tasks | stack | 24576 | ESTIMATED | 3 x 8 KB; UI probe used 4,272 | H2 |
| Task control blocks | heap | 4096 | ESTIMATED | about a dozen tasks | H2 |
| Two display draw buffers, 240x60 RGB565 | buffer | 57600 | CALCULATED | `LCD_BUF_LINES`, 2 x 28,800 | H2 |
| UART rings (GNSS 4096+1024, nRF 1024+1024) | buffer | 7168 | CALCULATED | `uart_driver_install` arguments | - |
| Map tile read buffer | buffer | 8192 | CALCULATED | `MAPFILE_IO_BUF` | H2 |
| FIT reader I/O buffer | buffer | 4096 | CALCULATED | `fitread.c`; small enough to stay internal | - |
| SDMMC and LCD DMA descriptors, bounce buffers | buffer | 8192 | ESTIMATED | FATFS caches prefer PSRAM | H2 |
| LVGL core and display | heap | 6272 | MEASURED-QEMU | 2,104 + 4,168 | H2 |
| LVGL objects, two cached screens, worst case measured | heap | 40288 | MEASURED-QEMU | 2 x 20,144 (12 graphs, 240 points) | H2 |
| Driver objects, mutexes, queues, VFS, NVS | heap | 16384 | ESTIMATED | not measurable without hardware | H2 |

Total 264,171; with the margin 332,523: **fits, with 9,237 bytes to spare.**

### 4.2 Riding, radio code linked but switched off
Wi-Fi and BLE are not active while riding, but linking them still costs static RAM all the time.
<!-- budget id=ride-radio-linked includes=ride capacity=341760 margin=68352 total=339639 expect=over -->
| Line | Kind | Bytes | Basis | Source | HW |
|---|---|---|---|---|---|
| Static RAM added by Wi-Fi + BLE + TLS | static | 75468 | CALCULATED | difference of two builds, section 3 | - |

Total 339,639: **does not fit with the 20 % margin** (over the usable 273,408 by 66,231). Without any margin 2,121 bytes would remain, which is not acceptable.

With only one radio linked (CALCULATED from 4.1 and section 3): Wi-Fi + TLS 313,951; BLE 302,663. Neither fits with the margin.

#### Where the static RAM goes
| Section | Minimal radio probe (73,620) | Wi-Fi + BLE + TLS (75,468) | Basis |
|---|---|---|---|
| Code in internal RAM (D/IRAM area) | 45,340 | 45,340 | CALCULATED from measured sections |
| `.data` | 9,200 | 9,488 | CALCULATED |
| `.bss` | 19,080 | 20,640 | CALCULATED |
| Separate 16 KB IRAM region, RTC memory | no difference in the minimal probe | IRAM region unchanged (full) | MEASURED-BUILD |
| Heap | not a link-time quantity | not a link-time quantity | |

By library, for Wi-Fi + BLE + TLS (CALCULATED from the map files): Wi-Fi 32,210; BLE 24,624; RF PHY and coexistence 7,394; network and TLS 4,504; other 4,708. **These add up to 73,440, not 75,468**, because they are taken against a different base:

| Figure | Subtraction | Base used |
|---|---|---|
| 75,468 (used in the budget) | 143,327 - 67,859 | platform probe of `make budget`; it does not use NVS |
| 73,440 (library breakdown) | 143,327 - 69,887 | one-off probe without radio, which already calls `nvs_flash_init()` |

The difference, 2,028 bytes (69,887 - 67,859), is therefore the static RAM brought in by that NVS call, before any radio code:

| Contribution | Bytes | Basis |
|---|---|---|
| `libspi_flash.a`, all in `esp_flash_api.c` (1,698 code in internal RAM, 208 `.data`) | 1,906 | MEASURED-BUILD, difference |
| `libfreertos.a` | 65 | MEASURED-BUILD, difference |
| `libstdc++.a` | 21 | MEASURED-BUILD, difference |
| `libnvs_flash.a` | 12 | MEASURED-BUILD, difference |
| `libpthread.a` | 12 | MEASURED-BUILD, difference |
| Not attributed to any library (taken as alignment padding) | 12 | CALCULATED remainder; the cause is inferred |
| **Total** | **2,028** | |

The budget keeps 75,468 because the current platform does not link NVS and the radio needs it. If the firmware links NVS for another reason, those bytes belong to the platform and the radio increment is 73,440; the totals of section 4 would not change.

- **Permanent:** all the static bytes above, also with the radio off.
- **Only while in use:** task stacks, driver buffers and radio heap, released by de-initialisation.
- **BLE exception, not counted:** `esp_bt_mem_release` returns BLE memory to the heap, after which BLE cannot be enabled again until reboot. The ESP-IDF header states about 70 KB (REPORTED); not verified here, and it does not match our static figures.

### 4.3 Riding with on-device routing (only if T1.11 goes ahead)
<!-- budget id=ride-routing includes=ride-radio-linked capacity=341760 margin=68352 total=405175 expect=over -->
| Line | Kind | Bytes | Basis | Source | HW |
|---|---|---|---|---|---|
| Routing internal RAM ceiling | reserve | 65536 | PROPOSED | go/no-go criterion of the phase 1 plan | H4 |

Total 405,175: **does not fit**, over the usable amount by 131,767. With only Wi-Fi + TLS linked: 379,487; only BLE: 368,199.

### 4.4 Radio in use (not while riding)

**None of the analysed radio scenarios fits the budget with the 20 % margin** (usable 273,408 bytes), with or without routing, with one or both radios linked.

Map and activity tasks are assumed stopped and their buffers freed. Totals mix measured, calculated and estimated lines, so they are forecasts. Peaks are theoretical ceilings with the current buffer settings, not observed values.

#### Wi-Fi + BLE + TLS, routing off
<!-- budget id=radio-peak capacity=341760 margin=68352 total=515719 expect=over -->
| Line | Kind | Bytes | Basis | Source | HW |
|---|---|---|---|---|---|
| Platform + LVGL + radio static | static | 141271 | CALCULATED | 65,803 + 75,468 | - |
| IDF tasks | stack | 11264 | CALCULATED | as in 4.1 | H2 |
| GNSS and nRF link tasks | stack | 10240 | CALCULATED | as in 4.1 | H2 |
| UI task | stack | 8192 | ESTIMATED | as in 4.1 | H2 |
| Wi-Fi, TCP/IP, event and BLE tasks | stack | 20480 | ESTIMATED | driver and `sdkconfig` defaults | H2 |
| Task control blocks | heap | 4096 | ESTIMATED | | H2 |
| Two display draw buffers | buffer | 57600 | CALCULATED | as in 4.1 | H2 |
| UART rings | buffer | 7168 | CALCULATED | as in 4.1 | - |
| SDMMC and LCD DMA | buffer | 8192 | ESTIMATED | as in 4.1 | H2 |
| LVGL core and display | heap | 6272 | MEASURED-QEMU | as in 4.1 | H2 |
| LVGL objects, one screen | heap | 20144 | MEASURED-QEMU | worst case measured | H2 |
| Driver objects | heap | 16384 | ESTIMATED | as in 4.1 | H2 |
| Wi-Fi static RX buffers | buffer | 16000 | CALCULATED | 10 x 1,600 (size REPORTED by ESP-IDF docs) | H2 |
| Wi-Fi dynamic RX buffers, all in use | buffer | 51200 | CALCULATED | 32 x 1,600 | H2 |
| Wi-Fi dynamic TX buffers, all in use | buffer | 51200 | CALCULATED | 32 x 1,600 | H2 |
| TLS record buffers, one connection | buffer | 20480 | CALCULATED | 16,384 + 4,096, internal allocation | H2 |
| BLE controller and host heap | heap | 65536 | ESTIMATED | no measurement available | H2 |

Total 515,719: **does not fit, even without margin** (over capacity by 173,959).

#### Comparison, firmware with both radios linked
| Bytes | Wi-Fi only | BLE only | Wi-Fi + BLE | Basis |
|---|---|---|---|---|
| Base without radio (4.4 table minus radio lines) | 215,355 | 215,355 | 215,355 | measured and estimated lines |
| Static radio | 75,468 | 75,468 | 75,468 | CALCULATED |
| Temporary while active: radio task stacks | 12,288 | 8,192 | 20,480 | ESTIMATED |
| Temporary while active: static RX buffers | 16,000 | 0 | 16,000 | CALCULATED |
| Heap peak: Wi-Fi dynamic buffers and TLS | 122,880 | 0 | 122,880 | CALCULATED ceiling |
| Heap peak: BLE controller and host | 0 | 65,536 | 65,536 | ESTIMATED, no measurement |
| **Total, routing off** | **441,991** | **364,551** | **515,719** | |
| **Total, routing on** (+65,536, PROPOSED ceiling) | **507,527** | **430,087** | **581,255** | |

#### Firmware with a single radio linked
| Total bytes | Wi-Fi only | BLE only | Basis |
|---|---|---|---|
| Routing off | 416,303 | 327,575 | mixed, as above |
| Routing on | 481,839 | 393,111 | mixed, as above |

BLE alone with routing off is within the raw capacity but not within the margin.

Measured on a CC700 Pro on 2026-12-20 (development build of `app/`, one unit, about 27 minutes): free internal RAM at rest, with Home, map and GPS, was 146.5 KB without BLE and 107.3 KB with a phone connected, so BLE took about 39 KB at run time, less than the 65,536 bytes estimated above. Static memory is not included. The BLE host stack was raised from 4 to 8 KB afterwards; not measured again since.

#### Coexistence
- The ESP32-S3 has one 2.4 GHz RF module shared by Wi-Fi and BLE by time division (REPORTED, ESP-IDF 5.4 coexistence guide). Software coexistence is enabled in the radio probe configuration.
- The guide lists Wi-Fi station with BLE scanning, advertising or connected as supported, and Wi-Fi SoftAP with connected clients plus BLE as supported with unstable performance (REPORTED).
- Limits: while one transmits or receives, the other waits; with both connected the guide describes 50 % of the time each (REPORTED).
- Throughput, latency, power and the antenna of the CC700 Pro cannot be obtained with the current tools (H2, H4).
- Excluding simultaneous use is **not** decided.

### 4.5 Options to recover internal RAM (none applied)

#### Wi-Fi IRAM optimisations
| Option disabled | Static RAM recovered | Basis |
|---|---|---|
| `CONFIG_ESP_WIFI_IRAM_OPT` | 7,240 | MEASURED-BUILD, difference |
| `CONFIG_ESP_WIFI_RX_IRAM_OPT` | 9,672 | MEASURED-BUILD, difference |
| Both | **16,968** | MEASURED-BUILD, difference |

Measured with Wi-Fi + BLE + TLS linked. The code moves to flash (about 16 KB more). ESP-IDF states that Wi-Fi performance drops (REPORTED); by how much on this product is unknown. An earlier draft of this document said "about 31,000": that was wrong.

#### Allocation in PSRAM
| Item | Feasibility | Notes |
|---|---|---|
| LVGL objects | possible with a dedicated allocator, not written | today allocations up to 4,096 bytes stay internal; 46,560 bytes while riding (CALCULATED from QEMU) |
| Display draw buffers | possible, not recommended for now | 57,600 bytes; see below |
| Map canvases and scratch | already planned in PSRAM | section 5 |
| Map tile read buffer | better kept internal | `mapfile.c` notes that reads into PSRAM go one sector at a time |
| DMA descriptors | no | cannot be placed in PSRAM (REPORTED) |
| Wi-Fi, lwIP, TLS, NimBLE host heap | configuration options exist and build (+260 bytes static, MEASURED-BUILD) | how much heap really moves cannot be obtained without hardware; some buffers must stay internal |

Draw buffers in PSRAM would need:
- **Alignment:** the LCD driver rejects an unaligned address or size for a PSRAM buffer. Partial LVGL areas would have to be rounded; `lcd.c` aborts on the error (`ESP_ERROR_CHECK`).
- **DMA:** supported by the driver, but ESP-IDF warns that DMA bandwidth to PSRAM is very limited when the CPU also uses it (REPORTED).
- **Performance:** slower rendering is likely; the amount cannot be measured on the PC or in QEMU.

#### Other options
| Option | Possible saving, bytes | Basis | Cost or risk |
|---|---|---|---|
| Draw buffers of 40 lines instead of 60 | 19,200 | CALCULATED | more flushes per frame, effect unmeasured |
| Smaller Wi-Fi buffer counts | proportional to the count | CALCULATED | lower throughput |
| Wi-Fi and BLE not active together | 73,728 compared with Wi-Fi only | ESTIMATED | feature restriction; not decided |
| Radio code left out of the riding firmware (separate image or mode) | 75,468 static | CALCULATED | product, boot and update design, not studied |

#### Optimistic combination: HYPOTHESIS, not a result
Assumes that all Wi-Fi dynamic buffers and TLS (122,880) and the LVGL heap (26,416 in radio mode) move to PSRAM, and that both Wi-Fi IRAM options are off (16,968). None of this is verified, and the first assumption is probably too generous.

| Firmware with both radios linked, routing off | Wi-Fi only | BLE only | Wi-Fi + BLE |
|---|---|---|---|
| Total under the hypothesis | 275,727 | 321,167 | 349,455 |

Even so, none fits with the margin, and both radios together do not fit at all.

Proposal for R1, to be decided: plan with the radio code linked, and study LVGL objects in PSRAM, the Wi-Fi IRAM options and a separate radio mode before making any of them a requirement.

## 5. PSRAM budget
Capacity 8 MB (REPORTED; the heap actually offered needs H2). Margin 2 MB (25 %).
<!-- budget id=psram capacity=8388608 margin=2097152 total=4399616 expect=fits -->
| Line | Kind | Bytes | Basis | Source | HW |
|---|---|---|---|---|---|
| Map reader scratch, one map (way, string, point arrays) | buffer | 25088 | CALCULATED | `mapfile.h` constants | - |
| Map header and tag tables | heap | 65536 | ESTIMATED | no regional map yet (T1.9) | H2 |
| Map canvases, two of 480x640 RGB565 | buffer | 1228800 | ESTIMATED | renderer not written | H2 |
| File system caches | heap | 65536 | ESTIMATED | `FATFS_ALLOC_PREFER_EXTRAM` | H2 |
| Loaded route | heap | 524288 | ESTIMATED | allowance for one route source: GPX fallback (`ovg_t` 369,520, the larger) or `.ovroute` reader (`ovr_t` 36,504); `sizeof` on the PC, heap use not measured | H2 |
| Configuration parsing and model | heap | 262144 | ESTIMATED | parser not written | H2 |
| Activity history for graphs | heap | 131072 | ESTIMATED | | H2 |
| Routing working set ceiling | reserve | 2097152 | PROPOSED | phase 1 go/no-go criterion | H4 |

Total 4,399,616: fits. Moving LVGL objects here (4.5) changes little. Bandwidth, not capacity, is the likely PSRAM limit (display, map rendering and code share the cache) and needs H2.

## 6. Flash budget
One application slot of 8,192,000 bytes (`0x7D0000`; layout REPORTED). Margin 2,048,000 (25 %).
<!-- budget id=flash capacity=8192000 margin=2048000 total=3088137 expect=fits -->
| Line | Kind | Bytes | Basis | Source | HW |
|---|---|---|---|---|---|
| Platform probe image | image | 349168 | MEASURED-BUILD | section 3 | - |
| LVGL as linked by the probe | image | 232400 | CALCULATED | section 3 | - |
| Wi-Fi + BLE + TLS | image | 775904 | CALCULATED | one-off variant 1,125,072 minus platform probe 349,168 | - |
| Fonts 20 and 48 | image | 118524 | MEASURED-BUILD | before the linker | - |
| Rest of LVGL not kept by the probe | image | 112141 | ESTIMATED | ceiling: flash content (without `.bss`) of the archive, 457,722, minus the linked part, 227,057, and fonts 20/48, 118,524 | - |
| Application code and assets not written | image | 1500000 | ESTIMATED | | - |

## 7. eMMC I/O and storage

| Item | Figure | Basis | HW |
|---|---|---|---|
| Bus ceiling, 4-bit at 40 MHz / 20 MHz fallback | 20 / 10 MB/s | CALCULATED, not a throughput | H2 |
| Real sequential and small random read, write, `fsync` latency | unknown | | H2 |
| Capacity | 7.65 GB (14,942,208 sectors of 512 bytes, one unit; upstream notes say about 3.6 GB) | measured on the device, 2026-12-07 | done |
| Free space reserve for our writes | max(5 %, 256 MB) | PROPOSED ([file policy](emmc-file-policy.md)) | - |
| Sample configuration, 7 files | 3,433 bytes, largest 946 | MEASURED-HOST | - |
| Activity recording at 1 record/s | at most 64 B/s of payload | ESTIMATED | H4 |
| Interval between activity `fsync` | 30 s | PROPOSED | H4 |
| Map bytes read per redraw | unknown until a regional map exists (T1.9); ceiling 256 KB | PROPOSED | H2 |

Reads and writes must not block the UI task. Configuration is read at start-up and profile change only.

## 8. Timing

| Item | Figure | Basis | HW |
|---|---|---|---|
| Full frame on the display bus, 153,600 bytes at 15 MHz x 8 bit | at least 10.24 ms | CALCULATED, bus only | H2 |
| One 60-line buffer | at least 1.92 ms | CALCULATED | H2 |
| GNSS receive ring at 921,600 baud fills in | 44 ms | CALCULATED | H2 |
| nRF receive ring at 115,200 baud fills in | 89 ms | CALCULATED | - |
| City map redraw on a C606 | about 190 to 240 ms | REPORTED | H2 |
| Target: input to visible change | 100 ms | PROPOSED | H2 |
| Target: screen switch | 200 ms | PROPOSED | H2 |
| Target: data refresh | 5 Hz | PROPOSED | H2 |
| Target: map redraw | 500 ms, without blocking input | PROPOSED | H2 |

No rendering or CPU time was measured. QEMU and PC times say nothing about the ESP32-S3.

## 9. Widget and grid limits
`caps.json` is **unchanged** and stays `provisional`: 4x8 grid, 8 profiles, 8 screens, 12 widgets per screen. In QEMU the object heap of 12 model widgets is small next to the buffers, so memory does not by itself call for a lower limit; that is not a reason to raise it. Rendering time, readability on a 240x320 panel and real widgets decide, at H2.

## 10. Measurements only hardware can give
**None is performed, and none can be performed at present:** H2 and H3 are not authorised and no additional hardware is bought (phase 1 plan, section 6). None can be obtained by reading the device only. All are **deferred**; they do not block PC work. Until then every "H2"/"H4" tag in this document means "unconfirmed", not "scheduled".

"Risk" is the impact on the plan if the result is bad. "Partial on PC/QEMU" is not a substitute for the measurement. A program run from RAM could not hold the product UI or the radio, and a pure RAM build has no PSRAM ([ADR 008](../adr/008-internal-flash-no-write.md), gate H2).

| ID | Measurement | Risk | Partial on PC/QEMU | Needed in the future | Instrumentation |
|---|---|---|---|---|---|
| M1 | Free internal heap, largest block and low-water mark, per mode | high | allocation sizes of emulated code | installed image | periodic `heap_caps_get_info` log |
| M2 | Stack high-water mark of every task | high | tasks that run in QEMU | installed image | `uxTaskGetStackHighWaterMark` report |
| M3 | Frame render and flush time per screen type | high | none (times are not transferable) | installed image | `esp_timer` around render and flush |
| M4 | Screen switch time and heap after many switches | medium | heap and leaks only | installed image | scripted switching, M1 log |
| M5 | Map redraw time, ways skipped, bytes read | high | ways skipped and bytes read, once a map exists | installed image | timers and `mapfile` counters |
| M6 | eMMC throughput and latency, `fsync` tail, under UI load | high | none | installed image; writes only under `openvelo/` with their own authorisation | read and write tests |
| M7 | PSRAM bandwidth contention between display, map and code | medium | none | installed image | M3 and M5 with and without load |
| M8 | DMA-capable memory exhaustion | high | none for real drivers | installed image | allocation-failure hook |
| M9 | UART overruns (GNSS, nRF) while rendering and writing | medium | none | installed image | UART event counters |
| M10 | Real heap use of Wi-Fi, TLS and BLE, and coexistence | high | static size only; BLE at rest measured on 2026-12-20 (section 4) | installed image | M1 during association, transfer and pairing |
| M11 | CPU load per core at 160 MHz, and the effect of 240 MHz | high | none | installed image | FreeRTOS run-time statistics |
| M12 | Battery current: riding, backlight, radio, 160 vs 240 MHz | high | none | installed image and a power meter | external meter, long runs |
| M13 | Long ride stability: leaks, fragmentation, resets | high | leaks under replayed input | installed image, field tests (H4) | multi-hour log with reset reason |
| M14 | Routing latency and UI effect, if built | medium | node expansions and working set | installed image, field tests (H4) | timers around queries |
