/* openvelo: Bluetooth switch (Settings > Services). The radio is in every build except BLE=0
 * (tools/app_build/run.sh, docs/NOTIFICHE.md); there ov_bt_available() is false and the setting is not shown.
 * Call from the UI task. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>

bool ov_bt_available(void);   /* this firmware has a Bluetooth radio driver */
void ov_bt_apply(void);       /* starts or stops the radio to match config bt_on, and off while the "In carica" screen is up (no-op without a driver) */

typedef enum { OV_BT_PHONE_NONE, OV_BT_PHONE_PAIRED, OV_BT_PHONE_LINKED, OV_BT_PHONE_UNKNOWN } ov_bt_phone_t;
/* The paired phone. The stored keys are read when the radio starts: UNKNOWN before that, or if the radio did not start or the
 * eMMC was not ready. */
ov_bt_phone_t ov_bt_phone(void);

typedef enum { OV_BT_FORGET_IDLE, OV_BT_FORGET_BUSY, OV_BT_FORGET_DONE, OV_BT_FORGET_FAILED } ov_bt_forget_t;
/* Deletes the pairing, in RAM and on eMMC. Returns at once, the radio task does the work: poll ov_bt_forget_state().
 * It may take seconds if the phone is out of range. FAILED: the phone is still paired. */
void ov_bt_forget(void);
ov_bt_forget_t ov_bt_forget_state(void);
