# Device safety and recovery (fundamental requirement)

Status: **accepted requirement**, owner decision of the project lead. It outranks every feature.

## Requirement

1. The original GEOID firmware installed on a unit, and all data stored on it, must be fully restorable at any time.
2. **No modification of a device** (flash write, erase, eFuse, partition, eMMC write, nRF update) is allowed unless **all** of these hold:
   1. A complete backup exists and has been **verified** (see below).
   2. A restore procedure for that backup has been **verified** to be executable (see below).
   3. The device owner has given **explicit authorisation** for that specific operation.
3. Nothing in this repository performs any of the above today. Phase 0 contains no flashing code.

## What "complete backup" means

| Item | Content | Verification |
|---|---|---|
| Full SPI flash | All 16 MB, including bootloader, partition table, `nvs`, `otadata`, `phy_init`, `coredump`, `ota_0`, `ota_1` and any unallocated area | Read twice, identical SHA-256; image size equals flash size; partition table parsed and matches |
| Chip identity | Chip revision, MAC, flash ID, eFuse summary (read-only) | Stored with the backup, compared before any restore |
| eMMC contents | Full file-level copy of the FAT volume (maps, fonts, rides, config, logs, AGNSS, firmware packages) and, where feasible, a raw image | File list with sizes and SHA-256; raw image hash; volume re-read and compared |
| Vendor version info | Vendor firmware version string, nRF firmware version | Recorded in the backup manifest |
| Backup manifest | Machine-readable file listing every artefact, hash, tool version, date | Hashes recomputed on a second read |

Known issue to handle: reading flash with the esptool stub failed repeatedly near sector `0x5BE000` on one CC700 Pro (see upstream hardware notes). The backup tool must detect this, fall back to a slower method for the failing range, and still verify the whole image.

The eMMC holds data that is not reproducible (ride history, maps downloaded with the vendor app). The flash may hold such data too, so it is backed up whole. A backup without the eMMC is **not** a complete backup.

What is known about the original `nvs` partition (nothing was verified on a device by this project):

| Statement | Status |
|---|---|
| A partition named `nvs` at `0x9000`, size `0x4000` | **reported** by third-party notes ([hardware notes](../hardware/README.md) and the reference partition table) |
| The vendor firmware of related models (C606, C706) reads a hardware-variant flag from NVS | **reported** upstream; not stated for the CC700 Pro |
| It holds vendor configuration, RF (PHY) calibration, pairing data or other calibrations | **hypothesis**. ESP-IDF firmware often stores PHY calibration there, but we do not know that this one does |
| Namespaces, keys, free space, format version, vendor ESP-IDF version | **unknown**; to be read offline from a backup (gate H1) |

Until known, `nvs` is treated as irreplaceable: backed up and never written.

## Inventory of every memory and data holder on the device

"Complete" is judged against this inventory, not against the 16 MB flash alone. The inventory is built from upstream and third-party notes and **must be re-verified on the real unit during gate H1**; any item found there that is missing here is added before a backup is called complete.

| # | Holder | Persistent | Content | Readable (as far as known) | Restorable | Policy |
|---|---|---|---|---|---|---|
| 1 | SPI flash, 16 MB (whole chip) | yes | bootloader, partition table, `nvs` (content unknown, see above), `otadata`, `phy_init`, `coredump`, `ota_0`, `ota_1`, unallocated tail (~256 KB after `ota_1`) | yes, over USB (ROM loader / USB-JTAG); a known failing read near `0x5BE000` with the stub | yes | full 16 MB image, two reads with identical hashes |
| 2 | eMMC, 7.65 GB (measured on one unit) | yes | FAT volume: vendor maps, fonts, `FITS`, `CONFIG` (sensor list), `EPHEMERIS`, `LOG`, `APP` (vendor OTA packages), `WIFI` (Wi-Fi settings, possibly credentials), `USER`, `SEGMENT`, other vendor folders | yes, file level via USB mass-storage mode or via the firmware | yes, if copied completely | file-level copy **and** raw image where feasible; hashes; treat `WIFI` and `USER` as private data |
| 3 | eFuses (OTP) of the ESP32-S3 | yes, one-time | MAC, chip revision, flash/PSRAM and ADC calibration fields, security flags, key blocks (observed empty on one unit) | read-only summary | **no** (OTP cannot be restored) | record a read-only summary in the manifest; the project never burns eFuses |
| 4 | nRF coprocessor flash | yes | its own firmware (version seen 1.8.17), ANT+ paired-device list, barometer/IMU/magnetometer calibration (an OTP-like magnetometer calibration is referenced upstream), battery and RTC state | **no known read path** | **no known path** | not backed up; **never written** by this project; record its version; document that a vendor update may change it; unknown-version nRF is a reason to refuse install |
| 5 | GNSS receiver (Airoha AG3352Q) memory | partly | configuration, ephemeris/almanac in its own backup memory | not as a backup | not needed (re-acquired) | not backed up; our code must not leave it in a non-default configuration (baud rate, NMEA set) without restoring it |
| 6 | Touch controller (CST328) and display controller | possibly | controller configuration or firmware | unknown | unknown | not written beyond what the vendor firmware itself does |
| 7 | RTC (inside the nRF) | battery-backed | wall-clock time | via nRF protocol | not required | note: observed wrong by 79 min on one unit; the firmware must not make this worse |
| 8 | PSRAM (8 MB), internal SRAM, RTC memory of the ESP32-S3 | no (volatile) | runtime state only | n/a | n/a | not part of a backup |
| 9 | Barometer, light sensor, IMU chips | no (calibration lives in the nRF or flash) | none of their own that we know | n/a | n/a | not applicable |
| 10 | Pairing and bonding data (BLE bonds, Wi-Fi networks, ANT+ list) | yes; eMMC and nRF (reported), possibly `nvs` (hypothesis) | keys and device lists | partly (items 1, 2); the nRF part unknown | partly | after restore the user may need to re-pair; documented in the restore guide |

Consequences for the procedure:
1. The backup manifest has one entry per item above, marked *backed up*, *recorded only* or *not accessible*, so that nobody mistakes a partial backup for a complete one.
2. The installer refuses to proceed if an item marked *backed up* in this table lacks a verified artefact.
3. For items that cannot be backed up (3, 4, 5, 6) the project's defence is to **not write them**, and to document the limit to the user in plain language before they authorise anything.
4. Restore verification covers items 1 and 2 end to end, and checks that after a restore the unit shows the original vendor version and its data (maps, rides, settings) intact.

## What "verified restore procedure" means

A restore is verified when the following has been demonstrated, in this order of preference:

1. On a **spare or sacrificial board** with the same flash layout, by restoring a backup image and booting it; or
2. By a documented dry run on the owner's device that **writes nothing** (comparison of the backup against the live flash, and a check that the restore tool recognises the chip, the layout and the image), **plus** a written description of the fallback if the first restore attempt fails (ROM download mode over USB, reset procedure, last resort).

The procedure includes the case where the new firmware does not boot and USB is not usable. The way back must not depend on the new firmware working.

## Boot and slot strategy (to be verified, not assumed)

The preferred design installs this firmware in `ota_1` and leaves the vendor firmware in `ota_0` untouched. That depends on facts that are **not yet verified** on a real unit:

- the vendor bootloader selects the slot from `otadata` as ESP-IDF's does;
- the effect of an invalid or erased `otadata`;
- whether the vendor bootloader enables app rollback;
- how the unit recovers if the new image crashes before USB is up;
- whether the vendor OTA mechanism writes or relies on `ota_1`.

Until these are verified by reading a real backup (read-only, with the owner's authorisation), the project's tools must default to refusing to install.

## Rules for code and tools

- Installer and flasher code is **read-only by default**; every write path requires an explicit, separate confirmation and a manifest of a verified backup.
- Tools never touch `bootloader`, partition table, eFuses, `nvs` of the vendor, or the nRF unless a specific, reviewed ADR allows it.
- The firmware writes only inside its own directory on the eMMC. It never formats the volume. (The vendor code sets `format_if_mount_failed`; ours must not.)
- Every release states which vendor firmware and hardware revisions it was tested on. Unknown versions are refused by default.
- A "factory reset to vendor firmware" path must exist in documentation and in the installer before the first public release.

## Gate list (hardware work)

| Gate | Scope | Needs |
|---|---|---|
| H0 | Documentation and source study, no device | nothing |
| H1 | Read-only: full flash dump, eFuse read, eMMC copy | owner authorisation, written procedure |
| H2 | Run from RAM or equivalent without changing boot | authorisation, verified backup and restore |
| H3 | Write to the inactive slot and switch boot | authorisation, verified backup and restore |
| H4 | Field tests (sensors, GNSS, barometer, performance) | authorisation, working restore |

No gate is open at the time of writing.

**H2 does not by itself prevent flash writes.** A program run from RAM can still write the internal flash, including its status registers, during start-up. The prerequisites for H2 in [ADR 008](../adr/008-internal-flash-no-write.md) are accepted.

Current decision of the project lead:
- **H2 and H3 are not authorised**, nor any other operation that writes the flash. H2 prerequisite 6 cannot be met without additional hardware, and none is bought.
- **H1 (read only) is not authorised either**; it needs its own written procedure and authorisation.
- A restore can at most be checked by the dry run that writes nothing (option 2 above), and only after H1.

What can be verified meanwhile is listed in the phase 1 plan, section 6.

## Build output warning

`idf.py build` prints a ready-made `esptool write_flash` line that includes the **bootloader** (`0x0`) and the **partition table** (`0x8000`). Those must never be written to a device. Our build script (`tools/build_podman.sh`) passes no device into the container and never calls flash. The reference partition table in `firmware/partitions/` is for size checks only and is marked as such.
