/* openvelo: Bluetooth switch (Settings > Services). The radio is in every build except BLE=0
 * (tools/app_build/run.sh, docs/NOTIFICHE.md); there ov_bt_available() is false and the setting is not shown.
 * Call from the UI task. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>

bool ov_bt_available(void);   /* this firmware has a Bluetooth radio driver */
void ov_bt_apply(void);       /* starts or stops the radio to match config bt_on, and off while the "In carica" screen is up (no-op without a driver) */
