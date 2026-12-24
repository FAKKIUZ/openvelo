# Hardware notes (CC700 Pro)

Status: mostly a summary of facts taken from upstream documentation. The only facts this project verified on a device are the **USB descriptors** in the section below. **Nothing in the "reported" table was verified.**
Each reported item must be re-verified (read-only, with the device owner's consent) before it is relied on by an installer.

## Verified on a device: USB identification (2026-12-07)

One CC700 PRO unit, connected to a Linux PC. Read from the descriptors the operating system had already obtained (`lsusb`, `lsusb -v` without root, system journal). The serial port was not opened; no `esptool`, OpenOCD or serial program was used. The device serial number is **deliberately not recorded**. This was not gate H1.

| Field | Value |
|---|---|
| VID:PID | `303a:1001` |
| Manufacturer / product strings | "Espressif" / "USB JTAG/serial debug unit" |
| USB version / device release (`bcdDevice`) | 2.00 / 1.01 |
| Speed | full speed, 12 Mbit/s |
| Device class | `EF/02/01` (composite, interface association) |
| Configurations | 1, with 3 interfaces; attributes `0xC0` (declares self-powered), 500 mA maximum |
| Serial number string | present |

| Interface | Class | Endpoints (64 bytes each) | Role |
|---|---|---|---|
| 0 | `02/02/00` CDC ACM | `0x82` IN, interrupt | serial control |
| 1 | `0A/02/00` CDC data | `0x01` OUT, `0x81` IN, bulk | serial data (`/dev/ttyACM0` on the PC) |
| 2 | `FF/FF/01` vendor specific | `0x02` OUT, `0x83` IN, bulk | JTAG |

Observed on the PC during that connection (about 23 s):
- **No mass-storage device** appeared and nothing was mounted.
- **No `fwupd` entry** in the journal. Absence of a log entry does not prove that nothing queried the device.
- `mtp-probe` checked it ("not an MTP device") and the `cdc_acm` driver bound to it.

An earlier connection the same day (about 90 s, without the automount precaution) showed the same VID:PID and no storage; no endpoint data was collected then.

### What this does not identify
- **The SoC model.** `303a:1001` is the identifier of Espressif's built-in USB Serial/JTAG unit and is shared by several chips; it does **not** establish that this is an ESP32-S3.
- Chip revision, flash (size, JEDEC id), PSRAM, security settings.
- The eMMC: it was not exposed, so its presence, size and content are unverified.
- The vendor firmware version, and whether the firmware or the download mode was running.
- Behaviour in other device states, which may expose different USB functions.
- Whether the connection had any effect inside the device: this cannot be seen from the PC.

One unit and one state: it is not a compatibility result, and `compat/compat.json` is unchanged.

## Verified on a device: chip and flash (2026-12-07, gate H1 step 1)
`esptool.py` 4.9.0, `flash_id`, ROM loader only. One unit.

| Field | Value |
|---|---|
| SoC | ESP32-S3 (QFN56), revision v0.2, 40 MHz crystal, Wi-Fi and BLE |
| PSRAM | 8 MB embedded (AP_3v3), as declared by the chip; mode and speed not tested |
| Flash | JEDEC `c8/4018`, 16 MB, quad per eFuse, 3.3 V |
| USB mode | USB-Serial/JTAG |

Not read: security settings, partition table, firmware version, anything in the flash, eMMC, nRF. The MAC address is not recorded here.
The statements above about what the USB identification does not establish are superseded for the SoC and flash.

## Verified on a device: security eFuses (2026-12-07, gate H1 step 2)
`espefuse.py summary`, read only. Secure boot **disabled**, flash encryption **disabled** (`SPI_BOOT_CRYPT_CNT` 0), download mode, USB Serial/JTAG download and JTAG **not disabled**, no read or write protection set (`RD_DIS`, `WR_DIS` 0), all key purposes `USER`.

## Verified on a device: flash contents (2026-12-07, gate H1 step 3)
Offline analysis of the maintainer's own dump. One unit.
- Partition table equal to the reported layout (`nvs`, `otadata`, `phy_init`, `coredump`, `ota_0`, `ota_1`).
- `ota_0`: `CC700Pro_V1.715-dirty` (built Jul 21 2026). `ota_1`: `CC700Pro_V1.716-dirty` (built Aug 24 2026). **`ota_1` is not empty**, unlike the third-party report.
- `otadata`: entries seq 3 and 4, both valid CRC, state undefined: the selected slot is **`ota_1` (V1.716)**.
- Consequence: the vendor update mechanism evidently uses both slots, so the plan "install in `ota_1`, keep the vendor in `ota_0`" **does not hold as written** and must be reviewed before any install design.
- The on-screen menu shows **1.717** (maintainer: same before the dump, no update since) while the active app descriptor says V1.716: the menu number is not the descriptor string. The unit powers on normally with its key.
- V1.715 and V1.716 are not in `compat/compat.json` (unchanged).

## Working specification (provisional, **not verified on our device**)
Used for development on PC and QEMU, by decision of the project lead: **ESP32-S3, 16 MB flash, 8 MB PSRAM**. These values come from the reported table below; the USB identification above does not confirm them. They must be verified before anything is installed.

## Reported by others (not verified)

| Item | Value (source) |
|---|---|
| SoC | ESP32-S3 (QFN56, rev v0.2), 240 MHz (c606-oss docs; chip, flash and PSRAM confirmed on our unit, see above) |
| Flash | 16 MB, quad, JEDEC `c8/4018` (same) |
| PSRAM | 8 MB octal (same) |
| Security | secure boot and flash encryption disabled at the time of one unit's dump; download mode and USB-JTAG enabled (same; a USB Serial/JTAG unit was seen on our unit, see above) |
| Vendor partitions | `ota_0` @ 0x20000, `ota_1` @ 0x7F0000, 0x7D0000 bytes each; `nvs` 0x9000, `otadata` 0xD000, `phy_init` 0xF000, `coredump` 0x10000 (same; `ota_1` reported empty) |
| Display | ST7789 240x320 on an 8-bit i80 bus, transflective |
| Touch | CST328 (I2C 0x5A) |
| Coprocessor | nRF on UART2 (GPIO41/42, 115200): keys, power, ANT+ radio, barometer/temperature, RTC |
| GNSS | Airoha AG3352Q; baud 115200 observed on the CC700 Pro (upstream auto-probes) |
| Storage | on-board eMMC, 7.65 GB (measured on one unit), FAT, SDMMC 4-bit |
| Vendor firmware versions seen | V1.710, V1.712, V1.905/V1.906 (different projects) |

## Open questions (needed before any install design is final)
1. Does the vendor bootloader choose the app from `otadata` as ESP-IDF's does? Is app rollback enabled?
2. What happens with an invalid `otadata`, and with a crash loop before USB is up?
3. Does the vendor update mechanism use `ota_1`?
4. Is there a reachable BOOT/GPIO0 contact for a last-resort recovery?
5. Can the nRF firmware change with a vendor update, and does the nRF protocol change with it?
6. IMU and magnetometer: readable at all?

Sources: upstream `docs/HARDWARE.md` and `docs/FLASHING.md`.
