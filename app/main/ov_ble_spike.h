/* SPDX-License-Identifier: GPL-3.0-or-later
 * BLE spike (docs/NOTIFICHE.md, phase F0): NimBLE peripheral + ANCS client; notifications go to ov_notify, the console shows no text.
 * Compiled only with -DOV_BLE_SPIKE (BLE=1 DEV=1 tools/app_build/run.sh). Never in a release. */
#pragma once

#ifdef OV_BLE_SPIKE
/* Starts the BLE stack and advertises as "OpenVelo". 0 on success. Idempotent. */
int ov_ble_spike_start(void);
/* Stops advertising/connection and frees the stack. */
void ov_ble_spike_stop(void);
/* Prints state and heap figures on the console. */
void ov_ble_spike_status(void);
#endif
