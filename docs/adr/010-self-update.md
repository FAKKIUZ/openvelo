# ADR 010: Self-update from a GitHub Release

Status: **design approved** by the project lead on 2026-12-16. **Implemented**; verified on the PC, in QEMU and once on a CC700 Pro (see Verification). This document authorises no device operation: every test on the device and every write of `ota_0` from the computer still needs its own explicit OK.

## Context
OpenVelo is going to be released publicly. Riders should be able to update it without a computer, over Wi-Fi, as they already do for maps.

A CC700 Pro has two application slots: OpenVelo in `ota_0`, the original GEOID firmware in `ota_1`. A standard ESP-IDF OTA update writes the inactive slot, which would destroy the original firmware.

## Decision

### Exception to ADR 008
R-FLASH-1 gets one exception: after the rider confirms «Installa», the running firmware may erase and program **the `ota_0` partition, and nothing else**. Still never written: bootloader, partition table, `nvs`, `otadata`, `phy_init`, `coredump`, `ota_1`, unallocated space, eFuses. R-FLASH-2 (no NVS) is unchanged. A4-A6 of ADR 008, when implemented, must allow only the reviewed writer object.

### Flow
1. **Check**, when the rider presses «Cerca aggiornamenti» and, since 0.3.0, once a day by itself out of a ride with Wi-Fi linked (`ov_autosync*`; Settings > Connections > Automatic updates turns it off). The automatic check only gives notice: it never downloads or installs a version. Source: `update.json` of the latest Release of `FAKKIUZ/openvelo`.
2. **Show** the new version and what it contains. Ask before downloading.
3. **Download** to `openvelo/update/` on the eMMC, resumable.
4. **Verify**, before the flash is touched: signature, sha256, board, size within the partition, ESP image header.
5. **Confirm** with the rider. Refused when the battery is low and no charger is connected (threshold set with the screens). From here to the restart the Wi-Fi radio is off and reserved, so that no other function can turn it on during the write; if it cannot be reserved, nothing is written (since 2026-12-23, checked on the PC only).
6. **Write** from code and data that do not need the flash cache (IRAM, DRAM), the image being fully in PSRAM or otherwise readable by that code. The first sector is erased first and programmed **last**, so that an interrupted write leaves no valid image in `ota_0`.
7. **Read back and compare**, then restart. `otadata` already selects `ota_0` and is not touched.

### Where the writer may write
- Offset and size of `ota_0` come from the partition table **of the device**, never from `app/partitions.csv` (on the known unit `ota_0` is at `0x20000`, the CSV says `0x10000`).
- It refuses to start unless the running partition is `ota_0` and `otadata` selects it.
- Every erase and program call goes through one bounds check against that range.

### Release format
- `update.json`: version, board, file name, size, sha256, and the release notes to show on the device (`notes`, one short text per language: `it`, `en`, `ru`; `en` is the fallback). Only characters the device font can draw.
- The manifest is signed with a private key held by the project lead, outside the repository; the public key is compiled into the firmware. The signature covers the whole manifest, hence the sha256 of the image and the notes.
- Layout: `update.json` (at most 4 KiB; `"format": 1`, `"board": "cc700pro"`, `"file"` always `openvelo-cc700pro-<version>.bin`, `en` notes required, each text at most 600 bytes) and a detached signature `update.json.sig` (ECDSA P-256 over SHA-256, DER). The image is downloaded from the Release tagged `v<version>`; the manifest contains no address.
- The version in the image's own description must equal the version of the manifest.

### Versions
Semantic, starting at `0.1.0`: patch for fixes only, minor when there is at least one new feature. An update is offered only if its version is higher than the installed one. The project lead decides when a Release is published; commits and pushes publish nothing.

## Consequences and accepted risks
- **Power loss during the write** leaves `ota_0` invalid. The device is expected to start the original firmware from `ota_1` (observed once, 2026-12-16, with an invalid `ota_0`; not tested with a write interrupted by power loss). Returning to OpenVelo needs a computer.
- **A validly written release that crashes at start** has no automatic rollback: it needs a computer. A release is tried on a real unit before it is published.
- **A bug in the writer** could damage flash outside `ota_0`. Mitigations: the bounds check, host tests, and device tests only with a verified backup, followed by a comparison of the full 16 MB against it.
- **Loss of the signing key** means installed devices accept no further updates over the air; a computer install with a new public key is needed.
- Flash write protection (status registers) and the behaviour of the vendor bootloader after a self-written image are **not verified** on hardware.

## Verification
- `make test`: manifest, download and image checks (`test_ov_update.c`); the write order with power cut at every erase and program, a locked chip and bad sectors (`test_ov_update_write.c`); release files (`test_release_fw.py`); the radio off and reserved from the confirmation to the write (`test_ov_radio.c`).
- `tools/update_qemu/run.sh` (not in `make check`, about 10 minutes): the unmodified writer on an emulated ESP32-S3. Self-install and restart; a different image over itself, with every byte outside `ota_0` unchanged; missing header and damaged body both start `ota_1`.
- Limits of the emulator: it does not implement the full system reset the writer uses first (the run goes through the fallback, a reset of the CPUs), and after a warm reset it serves stale cached flash, so a different version is started from power off. No PSRAM, no display, no card, IDF's bootloader and not the vendor's.
- On the CC700 Pro, 2026-12-17: test build 0.1.0 written to `ota_0` from the computer (read back equal). Test Release v0.1.1 on the public repository (since deleted): the device found it, showed the notes, downloaded, installed, restarted by itself and showed 0.1.1; `ota_0` read back byte-equal to the Release image (measured, 2209376 bytes). Not read back after the install: `ota_1` and `otadata` (the install code does not touch them; shown only in QEMU). Not tried: power cut during the write.
- On the same unit, with the published Releases: 0.1.0 to 0.1.1 on 2026-12-18, 0.1.1 to 0.2.0 on 2026-12-22 and 0.2.0 to 0.3.0 on 2026-12-24 (reported by the owner; `ota_0` not read back after the last two). 0.4.0 on 2026-12-27, from a test build that called itself 0.3.0, and 0.5.0 on 2026-12-29, from a test build that called itself 0.4.0 (both reported by the owner; `ota_0` not read back). 0.5.1 on 2026-12-30, from a test build that called itself 0.5.0: `ota_0` read back byte-equal to the Release image, `ota_1` and `otadata` equal to the backup (measured).

## Alternatives rejected
- **Standard OTA into the inactive slot:** overwrites the original firmware.
- **Download on the device, install from the computer:** safe, but does not remove the need for a computer.
- **sha256 without signature:** whoever controls the GitHub account could install firmware on every device.
- **Automatic check:** battery, RAM, and Wi-Fi is not stable yet. (Changed in 0.3.0: check and notice only, see point 1; automatic install stays rejected.)
