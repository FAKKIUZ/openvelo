/* openvelo: Bluetooth switch, see ov_bt.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include "ov_bt.h"
#include "config.h"
#include "ui.h"
#ifdef OV_BLE
#include "ov_ble.h"
#endif

#ifdef OV_BLE
bool ov_bt_available(void) { return true; }
void ov_bt_apply(void)
{
    /* "In carica" (switched on by the cable only): the unit looks off, so the radio stays off too */
    if (config_get()->bt_on && !ui_charge_screen_active()) ov_ble_start();   /* idempotent */
    else ov_ble_stop();
}
ov_bt_phone_t ov_bt_phone(void) { return ov_ble_phone(); }
void ov_bt_forget(void) { ov_ble_forget(); }
ov_bt_forget_t ov_bt_forget_state(void) { return ov_ble_forget_state(); }
#else
bool ov_bt_available(void) { return false; }
void ov_bt_apply(void) {}
ov_bt_phone_t ov_bt_phone(void) { return OV_BT_PHONE_NONE; }
void ov_bt_forget(void) {}
ov_bt_forget_t ov_bt_forget_state(void) { return OV_BT_FORGET_IDLE; }
#endif
