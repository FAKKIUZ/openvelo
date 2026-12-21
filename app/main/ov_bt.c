/* openvelo: Bluetooth switch, see ov_bt.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include "ov_bt.h"
#include "config.h"
#include "ui.h"
#ifdef OV_BLE_SPIKE
#include "ov_ble_spike.h"
#endif

#ifdef OV_BLE_SPIKE
bool ov_bt_available(void) { return true; }
void ov_bt_apply(void)
{
    /* "In carica" (switched on by the cable only): the unit looks off, so the radio stays off too */
    if (config_get()->bt_on && !ui_charge_screen_active()) ov_ble_spike_start();   /* idempotent */
    else ov_ble_spike_stop();
}
#else
bool ov_bt_available(void) { return false; }
void ov_bt_apply(void) {}
#endif
