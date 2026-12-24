# Install OpenVelo on a GEOID CC700 Pro

OpenVelo replaces only the application slot `ota_0` (and clears `otadata`, the small table that says which slot starts). The bootloader, the partition table, `nvs`, the other slot, the nRF coprocessor and everything on the eMMC outside `openvelo/` are not written.

**Read first:**
1. [backup.md](backup.md): a verified backup is **required**. Do not continue without it.
2. [restore.md](restore.md): know the way back before you leave.

Status of this procedure: the write method (image into `ota_0`, `otadata` cleared) is the one documented by c606-oss for the CC700 Pro. The project's own unit was installed with an equivalent sequence (image into `ota_0`, `otadata` written, then read back equal). The steps of this guide were then followed on that unit, after putting the original software back with [restore.md](restore.md): it worked. **It has been tried on that one unit only, never on a second one.** You use it at your own risk; this is why the backup comes first. The authors accept no responsibility or liability for any damage to your device or data (see the README and the licence).

This project is not affiliated with GEOID, Magene or Onelap. Installing third-party firmware may void your warranty.

**At the end the unit will probably stay in download mode, with a black screen.** It is not broken: see [Step 4](#step-4-check-and-start) for the command that starts it.

## What you need

- Everything listed in [backup.md](backup.md) (cable, battery at least 50 %, `esptool`, port access).
- The OpenVelo image from the [Releases page](https://github.com/FAKKIUZ/openvelo/releases): `openvelo-cc700pro-<version>.bin`, and `update.json` next to it.
- Your backup, finished and kept on a second medium.

## Step 1: check the image

`update.json` holds the size and SHA-256 of the image. Compare:

```sh
sha256sum openvelo-cc700pro-<version>.bin
grep -E '"(sha256|size)"' update.json
ls -l openvelo-cc700pro-<version>.bin
```

They must match. The image must be smaller than `0x7D0000` (8 192 000 bytes).
The device itself checks the signature of `update.json` before it installs an update. From the computer you check only the hash, so download only from the official Releases page.

## Step 2: check the unit

Switch the device on, connect it, and read the partition table (reads only):

```sh
esptool.py --chip esp32s3 --port /dev/ttyACM0 --no-stub read_flash 0x8000 0xC00 ptable.bin
python3 -c "import sys; d=open('ptable.bin','rb').read(); [print(d[i+12:i+28].rstrip(b'\0').decode(), hex(int.from_bytes(d[i+4:i+8],'little')), hex(int.from_bytes(d[i+8:i+12],'little'))) for i in range(0,len(d)-32,32) if d[i:i+2]==b'\xaa\x50']"
```

You must see `ota_0 0x20000 0x7d0000`, `otadata 0xd000 0x2000`, `ota_1 0x7f0000 0x7d0000`. Anything else: **stop**. Do not use the `0x10000` shown in some source files: on the CC700 Pro `ota_0` is at `0x20000`. (Writing at `0x10000` once overwrote the `coredump` partition during the project's own tests; it was put back from the backup.)

## Step 3: write

```sh
K="--flash_mode keep --flash_freq keep --flash_size keep"
esptool.py --chip esp32s3 --port /dev/ttyACM0 --no-stub --after no_reset write_flash $K \
  0x20000 openvelo-cc700pro-<version>.bin
esptool.py --chip esp32s3 --port /dev/ttyACM0 --no-stub --before no_reset --after no_reset erase_region 0xd000 0x2000
```

The first command takes a few minutes (erase about 20 s, then the write). Do not unplug.

Never use the `write_flash` line printed by `idf.py build`: it also writes the bootloader and the partition table.

## Step 4: check and start

```sh
esptool.py --chip esp32s3 --port /dev/ttyACM0 --no-stub --before no_reset --after hard_reset verify_flash $K \
  0x20000 openvelo-cc700pro-<version>.bin
```

Expect `verify OK (digest matched)`.

> **The unit stays in download mode: this is expected, do one more step.** On the project's unit the screen stayed black after the last command, although it ends with `--after hard_reset` (seen both after restoring the original software and after installing OpenVelo). Nothing is broken. Run this command, which changes nothing in the flash:
>
> ```sh
> esptool.py --chip esp32s3 --port /dev/ttyACM0 --no-stub --after watchdog_reset read_mac
> ```
>
> Then wait and press a key. The port number may have changed (`/dev/ttyACM1`...).

The unit then shows the OpenVelo logo.

If the logo does not appear, or the unit loops, follow "The unit does not start" in [restore.md](restore.md).

## After the first start

**Prepare the storage first.** Until you do, OpenVelo saves nothing: rides, settings, language and Wi-Fi networks are lost. Preparing creates the folder `openvelo/` on the eMMC and touches nothing else. Do it before you copy maps over USB.

### From the next version *(not yet tried on the device)*

The first start asks for everything, in this order:

1. **Language.** The list opens on Italiano: choose yours and tap **Next**.
2. **Prepare the storage.** Tap **Prepare**: the first start does not go on without it. Only if that fails ("Storage not writable") a second button appears, **Go on without saving**. Try **Prepare** again first; if you go on, nothing is kept and the next start asks again.
3. **About you:** some personal data, used for calories and zones.

![First start: language](images/first-start-language.png) ![First start: prepare the storage](images/first-start-storage.png)

*Simulator screenshots.*

No restart is needed. If the storage is already prepared, step 2 does not appear.

If you update from an older version without having prepared the storage, these pages appear at the first start after the update.

### Up to version 0.2.0

A message at the start says "Memoria non preparata" (Storage not ready). These versions start in Italian, so the steps give the Italian names first.

1. Open **Impostazioni > Sistema** (Settings > System).
2. Tap **Prepara la memoria** (Prepare the storage) and confirm with **Prepara** (Prepare). These two stay in Italian even if you change the language. If the row is not there, the storage is already prepared.
3. When the device says "Memoria preparata" (Storage ready), restart it. Settings changed before this step may be lost: check them after the restart. *(this sequence is not yet tried on the device)*

After the restart, the first screens ask for your language and some personal data. If they do not appear, set both in Settings.

### In every version

If the device says "An openvelo folder already exists" ("Esiste già una cartella openvelo"), or the message "Storage not ready" stays, see [Storage](user-guide.md#storage).

- Language, theme and activity: Settings.
- Maps: [maps.md](maps.md). Without a map the page shows only your track.
- Everything else: [user-guide.md](user-guide.md).
- **Updates** need no computer: Settings > System > Update > Check for updates (over Wi-Fi). OpenVelo shows the new version and what changed, downloads it, checks the signature, asks you to confirm, writes `ota_0` and restarts. Use it with a charged battery or a charger. A power cut in the middle of an update leaves `ota_0` invalid; the unit is then expected to start the original firmware from the other slot (seen once, not tested with a real power cut). To come back to OpenVelo you then need the computer.
- Do **not** update the original firmware or do a factory reset of the original while OpenVelo is installed.
- Eject the USB disk from the computer before unplugging.

## If something goes wrong

See [restore.md](restore.md): "The unit does not start" (black screen, a unit stuck in download mode) and the full return to the original software.
