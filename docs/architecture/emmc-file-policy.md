# eMMC access and write policy

Status: **specification (T1.1)**. Binding on every future tool and on the firmware.
**This document authorises no write to any device.** Before any operation on a device there must exist a complete, verified backup, a verified restore procedure and the owner's explicit authorisation ([device-safety-and-recovery.md](device-safety-and-recovery.md)). Until then everything in this policy is design and PC-side testing only.

Facts about the eMMC (FAT volume, shared with the original firmware, which keeps writing rides and logs to it) are **[reported]** by upstream notes and must be re-verified at gate H1. The size is measured on one unit: 7.65 GB.

## 1. Goals
1. Our files can never be confused with, or damage, the original firmware's files.
2. Nothing pre-existing on the volume is modified, replaced or deleted by us, by accident or by design.
3. An interrupted operation (power loss, cable pulled, crash) leaves either the old state or the new state, or a clearly detectable partial state confined to our own area.
4. The user can see, before anything is written, exactly what will be written.
5. The original firmware keeps working afterwards.

## 2. Namespace
- **Our area is exactly one directory in the volume root: `openvelo/`.** Everything we create lives inside it.
- **Everything outside `openvelo/` is "foreign"** (original firmware data, user data): never created, modified, renamed, truncated or deleted by OpenVelo tools or firmware. The only permitted interaction is **read**, and only for explicitly listed purposes: the firmware may read original `MAP/*.map` files as an extra map source and may read the original paired-sensor list for import. Both are optional, off by default for anything beyond listing, and never written back.
- Layout inside `openvelo/` (format version 1):

```
openvelo/
  LAYOUT                 text file: "openvelo-layout 1"            (written once, never rewritten in place)
  manifest.json          list of files we manage: path, size, sha256, format, format version, installed by
  .tmp/                  atomic-write staging (section 4)
  .txn/                  transaction records for multi-file installs (section 5)
  config/  maps/  routes/  rides/  bikes/  styles/  fonts/  logs/  cache/  ble/
```
- `ble/` holds the pairing key of one phone: keep it out of backups you share. `config/` also holds the passwords of the saved Wi-Fi networks.
- **Creation of `openvelo/` is itself a write** and happens only when a user starts an install through a tool that has passed the preconditions in section 8.
- The firmware can also make `openvelo/` and `LAYOUT`, only after the owner taps "Prepara" on the screen: on the page of the first start, or in Settings > System > "Prepara la memoria". The first start asks only when the volume is mounted and has no `openvelo` entry. If making them fails halfway, the firmware removes what it has just made (`LAYOUT`, and the folder only if it is empty), so that it can be tried again. It refuses when an `openvelo` entry already exists without a valid `LAYOUT` (the collision rule below), and it writes nothing else outside `openvelo/`.
- Names: ASCII letters, digits, `.`, `-`, `_`; at most 64 characters per component and 200 per path; no leading or trailing dot or space; case-insensitive uniqueness; no Windows reserved names (`CON`, `PRN`, `AUX`, `NUL`, `COM1`..`COM9`, `LPT1`..`LPT9`) with or without extension. Reason: the volume is shared with Windows, macOS, Linux and with a firmware using FAT long names.
- Name collision with a foreign path (for example a pre-existing `openvelo` entry that is not ours, i.e. lacking a valid `LAYOUT`): **stop and report**; never merge, overwrite or "adopt".

## 3. What is never done
No formatting, no `mkfs`, no partitioning, no filesystem repair; no deletion, truncation, overwrite or rename outside `openvelo/`; no in-place edit of any file (only create-new and replace-by-rename, section 4); no automatic cleanup of anything not listed in our manifest (one exception: the technical logs, section 9); no fill-up of the volume (section 7); no write while the volume is mounted by the host (section 6); no write when the FAT dirty flag is set (section 6). A firmware or tool that cannot mount the volume **does not format it** (the firmware already refuses to; keep it so).

## 4. Atomic writes
FAT has no journal; a rename is *not* guaranteed atomic across power loss. The protocol is therefore layered and honest about it:

1. Write the new content to `openvelo/.tmp/<name>.<random>` (same volume, same directory tree).
2. Flush the file and verify its size and SHA-256 by reading it back.
3. Replace the target by rename (`.tmp/...` to final path). If the target exists, it is first renamed to `<name>.old` inside the same directory (our directory only), then the new file renamed in, then `<name>.old` removed on the next successful start.
4. Update `manifest.json` last, using the same procedure.
5. **Critical small state** (settings, active profile, counters) additionally uses **two slots** (A/B) with a sequence number and CRC; readers take the valid slot with the highest sequence, so a half-written slot is simply ignored. A slot that cannot be read (I/O error, no memory) is different from a missing or damaged one: it may be the newest, so nothing is saved until it can be read, and the rider is told that the setting was not saved.
6. On start, each tool and the firmware: removes stale files in `openvelo/.tmp/`, finishes or discards open transactions (section 5), and **never touches anything else**.

What is guaranteed: a reader never uses a file whose hash does not match the manifest. What is not guaranteed: that FAT metadata survives power loss intact; that is why verification by hash exists and why the manifest, not the directory listing, is the source of truth.

## 5. Multi-file installs (transactions)
For packages made of several files (a regional map plus its manifest, a firmware-adjacent data set):
1. Create `openvelo/.txn/<id>/txn.json` listing every file to add or replace with its expected size and SHA-256, and the state `staging`.
2. Stage all files under `openvelo/.txn/<id>/staged/`; verify hashes.
3. Set state `committing`; move files into place one by one with the rename procedure of section 4.
4. Update `manifest.json`; set state `done`; remove the transaction directory.
5. Recovery: state `staging` means discard; `committing` means finish if all staged files verify, else roll back using the `.old` files. Recovery acts **only on paths listed in `txn.json` that are inside `openvelo/`**.

## 6. Exclusive access and host-side rules (USB mass storage)
- The volume has one writer at a time. While the host has it mounted, the device has it unmounted (USB storage mode), and the reverse. The tool must confirm the mode before writing.
- Before writing from the PC the tool checks: the volume is the expected device (identity check, [multi-revision-compatibility.md](multi-revision-compatibility.md)); the **FAT dirty flag is clear**; `openvelo/LAYOUT` is valid or absent; free space satisfies section 7. If the dirty flag is set: **refuse to write** and tell the user to eject properly from the operating system and to let the original firmware or the OS tell them what to do. **No automatic filesystem repair.**
- After writing: flush, unmount through the operating system, verify by re-reading hashes where the platform allows it, then tell the user that it is safe to unplug.
- Cable pulled mid-operation: next start follows section 4/5 recovery; the tool reports what it found and what it did.

## 7. Space
The original firmware writes ride files and logs to the same volume (logs of 2-3 MB/day were reported upstream), so we must never take the space it needs.
- Our total footprint is capped by a **configurable budget** (default proposal: at most 60% of the volume).
- Every write checks that, after the write, at least **max(5% of the volume, 256 MB)** remains free. Otherwise refuse and show what could be removed (only our own files are ever offered for removal).
- Maps are the large items: an update replaces one region file at a time, and needs room for old plus new during the swap; the tool checks that before starting.

## 8. Preconditions for any device write (checked by tools, in this order)
P1. The device identity is read and the compatibility decision is `tested` ([ADR 006](../adr/006-device-identity-and-compatibility.md)).
P2. A **complete backup bundle** for this very device exists and **verified** (every inventory item marked "backed up" has a hash-verified artefact).
P3. The **restore procedure** for that bundle has been **verified** as defined in the recovery document.
P4. The owner has given **explicit authorisation** for this specific operation, after seeing the plan (section 9).
P5. The volume checks of section 6 pass.
P6. Space checks of section 7 pass.
Failing any precondition: no write, and the reason is shown. There is **no override flag** in version 1 of this policy.

## 9. Plans, dry-run, logs, removal
- Every write operation **defaults to a dry run** that prints the plan: files to create, files to replace (with old and new hash), bytes, free space after. Applying requires a separate, explicit confirmation.
- Tools keep an **operations log on the PC** (not on the device): time, plan hash, files written, hashes.
- **Removal** is limited to files listed in our manifest and located in `openvelo/`, chosen by the user, shown before deletion. "Uninstall OpenVelo data" removes only the contents of `openvelo/` after listing them, and never as a side effect of anything else. Removing the original firmware's files is never offered.
- **The one automatic deletion** (owner's decision, 27/12/2026): the technical log keeps 10 files. To make a new one, the firmware deletes the oldest one (the lowest number; after 9999 the numbers start again from 1), only among files named exactly `logNNNN.txt` in `openvelo/logs/`. If the folder cannot be read or a file cannot be deleted, it makes no new file and tries again after a minute.

## 10. Coexistence with the original firmware
Open question **[open, check at H1]**: does the original firmware scan or react to an unknown root directory such as `openvelo/`? It is expected to ignore it; this cannot be confirmed without the device. If it does not, our design is unaffected; if it does, we rename the namespace through an ADR before any release. The restore procedure must not depend on `openvelo/` being absent.

## 11. Vendor firmware and backups (repository and packages)
- OpenVelo **does not include, bundle or redistribute the proprietary GEOID firmware**, in any form (images, partial images, extracted resources, vendor OTA packages).
- A user's **backup stays with the user**: backup bundles are written to the user's chosen location on their PC and never uploaded or committed by our tools. They may contain personal data (Wi-Fi settings, ride history).
- The installer can restore only from the user's own backup. A user with no backup gets no restore from us; the documentation says so before they authorise anything.
- `tools/guard_no_vendor_firmware.py` is a safety net run by `make check` over the repository (tracked, staged and untracked-but-not-ignored files) and to be run over every release package. It is heuristic: it recognises backup-like names, ESP images that are not ours, flash dumps, filesystem images, unrecognised large binaries and vendor identifier strings. Passing it is **not proof** of compliance; review of release contents stays a human duty. The release packages never contain a bootloader or a partition table (we do not write them).
- Known limit: the guard cannot tell a redistributable map from a vendor map; we ship only maps we built.

## 12. Verification status
| Item | Status |
|---|---|
| Policy text | written, awaiting review |
| Repository guard | implemented, tested on generated fixtures (`test/policy/test_guard.py`) |
| Atomic writes of the firmware's own state files | implemented in `app/main/ov_slot.c` (temporary file, sync, rename, two copies), tested on the host (`make slot-test store-test`), not on a simulated FAT image |
| Transaction and exclusivity rules | not checked against the code in this table |
| FAT behaviour, dirty flag, coexistence with the original firmware | **not verified on a device** |
