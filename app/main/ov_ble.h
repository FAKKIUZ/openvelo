/* SPDX-License-Identifier: GPL-3.0-or-later
 * Bluetooth (docs/NOTIFICHE.md): NimBLE peripheral + ANCS client; notifications go to ov_notify, the console shows no text.
 * Compiled when OV_BLE is set (default; BLE=0 tools/app_build/run.sh leaves it out). */
#pragma once

#ifdef OV_BLE
/* Starts the BLE stack and advertises as "OpenVelo". 0 on success. Idempotent. */
int ov_ble_start(void);
/* Drops the connection and stops advertising. The stack stays up (stopping and restarting it panics): RAM is kept until reboot. */
void ov_ble_stop(void);
/* Prints state and heap figures on the console. */
void ov_ble_status(void);
#endif
