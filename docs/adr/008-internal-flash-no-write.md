# ADR 008: The firmware never writes the internal SPI flash

Status: **requirements R-FLASH-1 to R-FLASH-4 approved** and the **H2 conditions accepted as prerequisites** by the project lead; the checks are **proposed**. **Nothing is implemented**: today's configuration does not meet R-FLASH-3 and no check exists. This document authorises no device operation.

## Context
The internal flash of a CC700 Pro holds the original GEOID firmware and its data. An application of ours would see the device's own partition table, not our reference CSV, so ESP-IDF's default storage (`nvs`) would resolve to the **original** `nvs` partition. With today's `sdkconfig`, enabling a radio would store PHY calibration and Wi-Fi settings there, and `nvs_flash_init()` itself can erase and rewrite pages while repairing them. See [device safety and recovery](../architecture/device-safety-and-recovery.md).

## Decision

### R-FLASH-1: no write
The running OpenVelo firmware performs **no program, erase or status-register write of the internal SPI flash**, in any region: bootloader, partition table, `nvs`, `otadata`, `phy_init`, `coredump`, `ota_0`, `ota_1`, unallocated space. No exception for "our" regions. eFuses are never written either.

### R-FLASH-2: complete isolation from the original NVS
The firmware never initialises, reads, writes, repairs or erases any NVS partition: no call to `nvs_flash_init*` or `nvs_flash_erase*`.

### R-FLASH-3: configuration
| Option | Required | Today |
|---|---|---|
| `CONFIG_ESP_PHY_CALIBRATION_AND_DATA_STORAGE` | n | **y** |
| `CONFIG_ESP_WIFI_NVS_ENABLED` | n | **y** |
| `CONFIG_ESP_PHY_INIT_DATA_IN_PARTITION` | n | n |
| `CONFIG_BT_NIMBLE_NVS_PERSIST` | n | n |
| `CONFIG_BT_CTRL_LE_LOG_STORAGE_EN` | n or absent | absent |
| `CONFIG_LWIP_DHCP_RESTORE_LAST_IP` | n | n |
| `CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH` | n | n |
| `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE` | n | n |
| `CONFIG_ESPTOOLPY_FLASHMODE_DIO` | y | y |
| `CONFIG_ESPTOOLPY_FLASHFREQ_80M` | y | y |

Wi-Fi code must also select `WIFI_STORAGE_RAM`. The two bold values do not comply; changing them is a separate task, not yet authorised.

### R-FLASH-4: scope
This rule is about the running firmware. Installing it (writing an application slot and `otadata`) is a separate operation of the installer, which stays governed by ADR 004 and the gates.

## Consequences
- No settings, counters or keys in internal flash. Persistent data goes under `openvelo/` on the eMMC (ADR 005).
- No self-update over the air, no core dump to flash, no rollback marking from the application. Each would need a new ADR.
- Full RF calibration at every radio start; its time and power cost are unmeasured.
- Wi-Fi credentials and BLE bonds do not survive a reboot unless stored on the eMMC. The configuration formats of T1.4 deliberately exclude them, so a separate decision on a secrets file is needed (readable by anyone with access to the USB volume). *Update 2026-12-22: both are now kept on the eMMC, Wi-Fi networks in `openvelo/config/` and the Bluetooth pairing key in `openvelo/ble/`.*
- The memory budget may change slightly (NVS no longer initialised); not measured.

## Source audit of the strategy (ESP-IDF 5.4.2, read only)
Nothing was built or run for this audit. "Source" means read in the sources, "binary" means symbol listing of libraries or of ELF files already built.

### Verified
| Path | Finding | Evidence |
|---|---|---|
| PHY calibration | with storage disabled, `esp_phy_load_cal_and_init` only runs a full calibration; load and store are compiled out of that path | source, `esp_phy/src/phy_init.c` |
| PHY init data partition | the only `esp_partition_erase_range`/`write` there needs init data in a partition with embedded multiple binaries; disabled | source |
| Closed radio libraries | `net80211`, `pp`, `core`, `phy`, `coexist`, `btbb`, `btdm_app` have no undefined reference to NVS, partition, flash or eFuse write symbols | binary |
| `librftest.a` | does reference ROM flash erase and write; not present in the map of the radio probe | binary |
| NVS without initialisation | `nvs_open` returns `ESP_ERR_NVS_NOT_INITIALIZED` when no partition was initialised | source, `nvs_partition_manager.cpp` |
| Hidden initialisation | in ESP-IDF components only BLE Mesh calls an `nvs_flash_init*` function; we do not use it | source search |
| BLE controller log to flash | writes a partition only with `CONFIG_BT_CTRL_LE_LOG_STORAGE_EN` | source |
| Normal start-up | the flash status register is not unlocked; in DIO mode the chip driver does not write the quad-enable bit; at 80 MHz high-performance mode is an empty function | source, `cpu_start.c`, `spi_flash_chip_generic.c`, `spi_flash_hpm_enable.c` |

### Write paths that remain
| Path | Why it remains | Covered by |
|---|---|---|
| Wi-Fi adapter table | `esp_adapter.c` references `nvs_set_*`, `nvs_commit` and `nvs_erase_key` **without any configuration guard**, so with Wi-Fi these functions stay in the image. They fail while NVS is not initialised | R-FLASH-2, checks A3, A5 |
| `esp_flash_*`, `esp_partition_*`, `nvs_*` APIs | available to any code, ours or a library's | checks A2, A3, A5 |
| Flash chip driver write functions | linked even in today's stub, through the driver's function table | cannot be excluded by symbol; A5 |
| ROM flash functions and raw flash commands | bypass the driver and its protections | A2, A3 |
| Builds running from RAM that are not "pure RAM" | start-up calls `bootloader_flash_unlock()` twice, which **writes status registers** if bits other than QE are set | section on H2 |
| Vendor bootloader | runs before our application; its behaviour is unknown | H1 analysis |

`CONFIG_SPI_FLASH_DANGEROUS_WRITE_ABORTS` protects only the bootloader, the partition table and the running application. It does **not** protect `nvs` or the rest, and does not check ROM functions.

### Not verified
- That Wi-Fi and BLE actually start and work with R-FLASH-3.
- What the closed Wi-Fi library does through the adapter table when NVS is disabled (the argument for safety is that those calls fail, not that they never happen).
- The write functions actually present in an image built with R-FLASH-3.
- Anything about behaviour on the real flash chip.

## Automatic regression checks (to be implemented when authorised)
Static checks cannot prove the absence of writes; the layers are meant to fail independently. All would run on the PC.

| ID | Check | Fails when | Runs in |
|---|---|---|---|
| A1 | Configuration: read `sdkconfig.defaults` **and** the `sdkconfig` actually produced by the build | any value of R-FLASH-3 differs or is missing | `make policy` and `make fw-build` |
| A2 | Source scan of `firmware/` | any use of the forbidden APIs below, including `WIFI_STORAGE_FLASH` | `make policy` |
| A3 | Object references: undefined symbols of every archive in the build | a forbidden symbol is referenced by an object that is not on a reviewed list of ESP-IDF objects (each entry with the symbols it may use); any reference from our components | `make fw-build` |
| A4 | Final ELF | `nvs_flash_init*`, `nvs_flash_erase*`, `nvs_flash_secure_init*`, `esp_phy_store_cal_data_to_nvs`, `esp_phy_erase_cal_data_in_nvs`, `esp_ota_begin`/`write`/`set_boot_partition`/`mark_*`/`erase_*`, `esp_efuse_write*`/`batch*`, `esp_core_dump_*` flash writers, `bootloader_flash_unlock` are present | `make fw-build` |
| A5 | Run-time barrier: linker `--wrap` of `esp_flash_write`, `esp_flash_write_encrypted`, `esp_flash_erase_region`, `esp_flash_erase_chip` and the status/protection setters, always returning an error and logging the caller | host test: the wrapper rejects every call; ELF check: the wrappers are linked | firmware code plus test |
| A6 | Repository tools | `write_flash`, `erase_flash`, `erase_region`, `write_flash_status` or `espefuse` in a script or Makefile | `make policy` |

Forbidden APIs for A2 and A3: `nvs_*`, `esp_partition_write*`, `esp_partition_erase*`, `esp_partition_register_external`, `esp_flash_write*`, `esp_flash_erase*`, `esp_flash_set_*`, `spi_flash_write*`, `spi_flash_erase*`, `esp_rom_spiflash_write*`/`erase*`/`unlock*`, `bootloader_flash_write*`/`erase*`/`unlock`/`execute_command*`, `bootloader_execute_flash_command`, `esp_ota_begin`/`write*`/`set_*`/`mark_*`/`erase_*`, `esp_phy_store_*`/`erase_*`, `esp_efuse_write*`/`batch*`, `esp_core_dump_*` flash writers, flash file systems (`wl_*`, `spiffs`, `littlefs`).

Each check needs a negative control (a planted violation that it must catch), as for the vendor-firmware guard. A5 limits: `--wrap` does not intercept calls inside the same object file, ROM functions or raw commands.

The radio probe in `tools/budget_probe/` calls `nvs_flash_init()`. It is a size measurement that is never run; it must stay outside the firmware and be listed as an explicit exception, or lose that call.

## Gate H2: running from RAM

Source and binary reading only (ESP-IDF 5.4.2, esptool 4.9.0). Nothing was built, executed or connected.

### When `bootloader_flash_unlock()` runs
It tries to remove the flash chip's write protection so that later writes work.

| Caller | When | Applies to |
|---|---|---|
| `bootloader_init_spi_flash` (`bootloader_flash_config_esp32s3.c`) | every start of an ESP-IDF second-stage bootloader | the device's own bootloader, **if** it is unmodified ESP-IDF (hypothesis, not verified) |
| `bootloader_flash_hardware_init` (same file), from `cpu_start.c` | start of a RAM app that is not "pure RAM" | RAM tests |
| `cpu_start.c`, end of external memory set-up | the same case: a **second** call | RAM tests |
| `bootloader_flash_write` | before each bootloader-level write | writing code only; forbidden by R-FLASH-1 |

A normal application booted from flash does not call it. A pure RAM app does not call it.

### What it can write
It first reads the status registers and writes only if the new value differs. The reported flash ID `c8/4018` selects the GigaDevice branch of the code.

| Register | Read with | New value | Written with, only if different |
|---|---|---|---|
| SR1 | `0x05` | `0x00` | `0x06` (write enable), `0x01` with 8 bits |
| SR2 | `0x35` | only the QE bit (bit 1) kept | `0x06`, `0x31` with 8 bits |

These are ordinary (non-volatile) status writes. So: if SR1 is `0x00` and SR2 has no bit other than QE, **nothing is written**; any other bit set (block protection, register protection, complement protection, according to usual GigaDevice datasheets, not checked for this part) makes the code try to clear it. SR3 is not touched here. Other chip families take other branches, so the flash ID of the unit must be confirmed first.

If the vendor bootloader is ESP-IDF's, the same function already runs at every normal start and the registers would already be in that state. This is a hypothesis to check at H1, not a safety argument.

### Is there a RAM mode that avoids it?

**Option P: pure RAM app (`CONFIG_APP_BUILD_TYPE_PURE_RAM_APP`).** In the sources, every flash set-up block of `cpu_start.c` and the `init_flash` start-up function are compiled out. Our application would issue no flash command at all. Limits:
- no flash, **no PSRAM**, no cache or MMU set-up;
- components depending on `spi_flash` are unavailable (REPORTED by the Kconfig help). `esp_phy` depends on `nvs_flash`, so **Wi-Fi and BLE are expected not to build**; whether our LCD and eMMC drivers build is unknown;
- marked with the build type "EXPERIMENTAL"; never built by this project.

**Option O: RAM app with an overriding no-op `bootloader_flash_unlock()`.** The function is declared weak, so a strong definition of ours would replace both calls. Flash and PSRAM stay usable. It still attaches the flash and sends non-writing commands. In this build type `CONFIG_SPI_FLASH_DANGEROUS_WRITE` defaults to **allowed** and would have to be set to abort. Not built or checked: that the override takes effect must be shown on the binary.

**Size limit for both (CALCULATED).** A RAM app has to fit code, constants and data in internal RAM (about 358,000 bytes for everything). From the flash builds: platform + LVGL needs about 571,000 bytes and the radio probe about 1,017,000. **Neither can run from RAM.** The platform alone (about 338,000) would leave almost no heap. The current stub (about 189,000) fits. Only small tests of one subsystem are realistic.

### Can we guarantee no write?
For our own code, Option P gives the strongest argument: the code that would write is not in the program. It is **not an absolute guarantee**: the chip's ROM loader is not auditable here, and the loading tool also runs on the device.

Loading tool (`esptool.py load_ram`, source read): it connects, reads chip information and MAC, disables watchdogs, reads the flash ID and, only for XMC chips, sends a start-up sequence. No status-register or content write is in that path. By default it first uploads a flasher stub, a binary not audited here; `--no-stub` avoids it (the ROM loader then only attaches the flash).

### Alternatives for H2
| Alternative | What it can answer | Limit |
|---|---|---|
| ESP32-S3 development board, same flash family and PSRAM type | RAM-app behaviour, status registers before and after, most CPU, memory and radio measurements | not the CC700 PRO: no display, eMMC or board wiring; needs the owner's decision to obtain one |
| Spare or sacrificial CC700 PRO | everything, with real hardware | availability unknown; same gate rules |
| QEMU, flash image hashed before and after | content writes by our code paths | no radio; status-register behaviour not verified; not hardware |
| Option P on the target unit | small peripheral bring-up | no radio, no PSRAM, no product-like load |
| Install in an inactive slot (gate H3) and run normally | product-like measurements and radio, with R-FLASH checks in force | writes the flash on purpose (slot, `otadata`); depends on the unverified boot behaviour |

**Project lead's decision:** no additional hardware is bought, so the development board and the spare unit above are not available; H3 is not authorised. What remains is QEMU and PC work. Most of the H2 measurements of the [memory budget](../architecture/memory-performance-budget.md) are deferred; the classification is in the phase 1 plan, section 6.

### Conditions to authorise H2 (accepted as prerequisites)
Accepted by the project lead. They are necessary, not sufficient: **no H2 test is authorised.** All of them, in writing, for one specific test binary:
1. Verified backup and verified restore procedure (already required).
2. From H1, read only: flash ID, SR1, SR2 and SR3 recorded; the vendor bootloader examined for the unlock behaviour.
3. Build type P. Option O only if P cannot do the test **and** condition 2 shows SR1 = `0x00` and SR2 with at most QE, so that even a failed override would write nothing.
4. `sdkconfig` of the binary: DIO, 80 MHz, R-FLASH-3; for Option O also dangerous writes set to abort.
5. Checks on that exact binary on the PC: A1 to A4, plus: Option P has no `spi_flash`, `esp_flash`, `nvs` or unlock symbols; Option O resolves `bootloader_flash_unlock` to our no-op at both call sites. Option O also needs A5.
6. The same binary rehearsed on a development board, with status registers and flash hash unchanged.
7. A written loading procedure using only `load_ram` with `--no-stub`; no other subcommand.
8. After the test: status registers and the full flash hash identical to the values before. Any difference stops all hardware work until explained.

**Condition 6 cannot be met with the available hardware**, so H2 cannot be authorised as things stand. QEMU does not satisfy it (no verified status-register behaviour). Replacing or relaxing it would need a new, explicit decision.

Still unknown: whether the unit stays powered and behaves while the coprocessor (nRF) gets no answer from a minimal program, and how to enter and leave download mode safely on this device.

## Alternatives rejected or deferred
- **Own NVS in the unallocated tail**, registered at run time: still writes the vendor's flash, tail content unknown. Not before H1, and only with a new ADR.
- **Own partition in the partition table:** rewrites the table; forbidden.
- **Own namespaces in the original `nvs`:** consumes its space and does not avoid repairs or erases.
- **Rely on backup and restore only:** allows recovery, does not prevent damage.

## Decisions
Taken by the project lead:
- R-FLASH-1, R-FLASH-2 and R-FLASH-4 approved as requirements; R-FLASH-3 is a mandatory configuration constraint.
- The H2 conditions are accepted as prerequisites.
- No H2 test on the CC700 PRO is authorised for now; neither H3 nor any other operation that writes the flash.
- No development board or other device is bought.

Still open:
1. Authorise, as a separate task, the configuration change and checks A1-A6.
2. Where credentials and bonds may be stored. *Closed: on the eMMC, see the update under "Consequences".*
