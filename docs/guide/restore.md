# Go back to the original GEOID software

You need the flash copy made in [backup.md](backup.md) (`flash-A.bin`). Nothing else on the device has to change: OpenVelo writes only `ota_0` (and, at install, `otadata`), and its own files live in the `openvelo/` folder of the eMMC.

Status: the steps of this guide were followed on the project's unit: the original software came back, and OpenVelo could be installed again with [install.md](install.md). **It has been tried on that one unit only, never on a second one.** If something here does not match your unit, stop and ask before writing.

**At the end the unit will probably stay in download mode, with a black screen.** It is not broken: see [Step 3](#step-3-check-that-what-is-in-the-flash-is-the-backup) for the command that starts it.

## Before you start

- Battery at least 50 %, direct USB cable, no hub.
- `esptool` installed, port writable (see [backup.md](backup.md)).
- Do **not** run the original firmware's own update or a factory reset while OpenVelo is installed.
- Do not unplug the cable while esptool is writing.

## Step 1: cut the two pieces out of the backup

The offsets are those of the CC700 Pro (see the table in [backup.md](backup.md)): `ota_0` at `0x20000`, size `0x7D0000`; `otadata` at `0xD000`, size `0x2000`.

```sh
dd if=flash-A.bin of=restore-ota0.bin     bs=1 skip=$((0x20000)) count=$((0x7D0000))
dd if=flash-A.bin of=restore-otadata.bin  bs=1 skip=$((0xD000))  count=$((0x2000))
sha256sum restore-ota0.bin restore-otadata.bin
```

Keep these two files with the backup. If your backup shows another layout, stop.

## Step 2: write them back

Switch the device on, connect it, then:

```sh
K="--flash_mode keep --flash_freq keep --flash_size keep"
esptool.py --chip esp32s3 --port /dev/ttyACM0 --no-stub --after no_reset write_flash $K \
  0x20000 restore-ota0.bin 0xd000 restore-otadata.bin
```

Writing about 8 MB takes a few minutes. The unit stays in download mode afterwards.

## Step 3: check that what is in the flash is the backup

```sh
esptool.py --chip esp32s3 --port /dev/ttyACM0 --no-stub --before no_reset --after hard_reset verify_flash $K \
  0x20000 restore-ota0.bin 0xd000 restore-otadata.bin
```

`verify OK (digest matched)` for both.

> **The unit stays in download mode: this is expected, do one more step.** On the project's unit the screen stayed black after the last command, although it ends with `--after hard_reset` (seen both after restoring the original software and after installing OpenVelo). Nothing is broken. Run this command, which changes nothing in the flash:
>
> ```sh
> esptool.py --chip esp32s3 --port /dev/ttyACM0 --no-stub --after watchdog_reset read_mac
> ```
>
> Then wait and press a key. The port number may have changed (`/dev/ttyACM1`...).

The original firmware should then start with your settings, maps and rides.

## The unit does not start

The screen is black, the logo does not appear, or the computer shows the unit as a serial port but nothing starts. Go in this order and stop at the first step that works. What was measured on the project's unit and what was not is stated for each step.

1. **Press a key and wait a few seconds.** After a USB reset the screen stays black until a key is pressed (measured).
2. **Charge it.** Connect the charger for some time and try again. *(Not tested.)*
3. **Hardware reset.** Hold all three buttons for a few seconds. c606-oss reports that this resets the chip whatever the firmware is doing. *(Not tried by this project on a CC700 Pro.)*
4. **Is the computer seeing it?** Connect the cable directly (no hub, a data cable). On Linux `lsusb` shows `303a:1001 Espressif USB JTAG/serial debug unit` and a port `/dev/ttyACM*` appears (measured on the project's unit). If the port exists but you cannot open it, give your user access again (`sudo setfacl -m u:$USER:rw /dev/ttyACMn`).
5. **Ask the chip, changing nothing:**
   ```sh
   esptool.py --chip esp32s3 --port /dev/ttyACMn --no-stub read_mac
   ```
   If it answers, the chip is alive and the ROM download mode works (it cannot be turned off, so it works even if the application is broken). Go on with step 6.
6. **The unit is in download mode and does not start** (seen on the project's unit after a USB reset). This command leaves the download mode and starts the firmware; it worked on the project's unit (measured) and changes nothing in the flash:
   ```sh
   esptool.py --chip esp32s3 --port /dev/ttyACMn --no-stub --after watchdog_reset read_mac
   ```
   Then wait and press a key. The port number may have changed after the reset.
7. **It answers but OpenVelo does not start, or it loops:** do the restore above, Step 1 to Step 3.
8. **It does not answer at all** (`read_mac` gets no reply, or there is no USB device; black screen, charger and reset tried): **there is no tested way back.** No contact to force the download mode is known on the board, and the project has not opened a unit. Do not try to force anything or write to the flash blindly. Ask for help in an issue of this repository, with the output of `lsusb` and `dmesg | tail`, and do not send your backup files.

If power is cut while OpenVelo updates itself, `ota_0` is invalid. The unit is expected to start the original firmware from the other slot (seen once, measured, with an invalid `ota_0`; not tested with a real power cut). Use the restore above if it does not.

## If the unit does not behave

- **Black screen after a reset or USB connection:** press a key. Replug the cable.
- **Port missing or renamed** (`/dev/ttyACM1`...): the number changes after a reset. On Linux give your user access again with `sudo setfacl -m u:$USER:rw /dev/ttyACMn`.
- **esptool cannot connect:** use another cable (charge-only cables do not work) and another port, close every program that holds the serial port, replug and retry. Hold all three buttons for a few seconds to hard-reset the chip (c606-oss reports this works whatever the firmware is doing; not tried by this project on a CC700 Pro).
- **The unit stays in download mode:** `esptool.py --chip esp32s3 --port /dev/ttyACMn --no-stub --after watchdog_reset read_mac`, then check the screen.
- **A write or verify failed:** do not stop halfway and do not disconnect. Repeat step 2. The ROM download mode cannot be disabled and works even when the application does not start.
- **Verify fails, hashes differ:** repeat step 2; if it fails again, change cable and port.
- **The original firmware was updated after the backup:** the backup is stale. Restore anyway only if you accept going back to the older version.

## After the restore

- Pair your sensors again if they are missing.
- To remove OpenVelo's files, delete the `openvelo/` folder on the eMMC (USB disk mode). Never format the card.
- To install OpenVelo again later, start from [install.md](install.md).

## USB disk safety

Eject the disk from the computer **before** unplugging the cable. An abrupt unplug broke a map file once.
