# openvelo: Bluetooth (on by default; BLE=0 in tools/app_build/run.sh leaves it out; the bt component is linked below)
set(OV_BLE_SRCS "")
if(OV_BLE)
    set(OV_BLE_SRCS "ov_ble.c" "ov_blebond.c" "ov_ancs.c")
endif()
# openvelo: our screens and what they need, shared with the PC preview
set(OV "${CMAKE_CURRENT_LIST_DIR}/../../firmware/components")
idf_component_register(
    SRCS "main.c" "lcd.c" "backlight.c" "nrf_link.c" "ui_port.c" "ui.c" "gps.c" "sdcard.c" "tracklog.c" "fit.c" "utc.c" "usb_msc.c" "touch.c" "ant.c" "sensor_list.c" "stats.c" "units.c" "fields.c" "config.c" "datapage.c" "ov_cell.c" "devcon.c" "theme.c" "ride.c" "trip.c" "mapfile.c" "mapview.c" "mapnames.c" "route.c" "trail.c" "sun.c" "fitread.c" "history.c" "health.c" "shifting.c" "dbglog.c" "ov_logfiles.c" "wifi_aid.c" "ov_slot.c" "ov_store.c" "ov_ride.c" "ov_climb.c" "ov_profile.c" "ov_actpages.c" "ov_climbpage.c" "ov_grid.c" "ov_fieldfmt.c" "ov_towns.c" "ov_townsign.c" "ov_turns.c" "ov_nav.c" "ov_turncell.c" "ov_router.c" "ov_back.c" "ov_recover.c" "ov_totals.c" "ov_totcache.c" "ov_goal.c" "ov_beep.c" "ov_upload.c" "ov_keys.c" "ov_keyflow.c" "ov_form.c" "ov_t9.c" "ov_scan.c" "ov_calib.c" "ov_tr.c" "ov_wifi.c" "ov_wifi_store.c" "ov_upload_name.c" "ov_mapfiles.c" "ov_mapdl.c" "ov_mapdl_esp.c" "ov_mapnet.c" "ov_sha256.c" "ov_update.c" "ov_update_sig.c" "ov_update_write.c" "ov_update_flash.c" "ov_home.c" "ov_bikes.c" "ov_autobl.c" "ov_pages.c" "ov_lock.c" "ov_power.c" "ov_icons.c" "ov_lvmem.c" "ov_button.c" "ov_notify.c" "ov_notify_wire.c" "ov_bt.c" "ov_conn.c" "ov_conn_esp.c" "ov_net.c" "ov_net_esp.c" "ov_netkeep.c" "ov_netkeep_esp.c" "ov_autosync.c" "ov_autosync_esp.c" "ov_newver.c" "ov_clock.c" "ov_vroute.c" "ov_boot.c" "ov_season.c" "ov_climbauto.c" "ov_eta.c" "ov_hist.c" "ov_zonebar.c" "ov_graph.c" ${OV_BLE_SRCS}
         "${OV}/ui_engine/src/ov_screen.c" "${OV}/ui_engine/src/ov_style.c" "${OV}/ui_engine/src/ov_mini.c" "${OV}/ui_engine/src/ov_theme.c"
         "${OV}/ui_engine/src/ov_glyph.c" "${OV}/ui_engine/src/ov_fonts.c"
         "${OV}/core/src/datasource.c" "${OV}/nav/src/ovclimb.c" "${OV}/nav/src/ovgpx.c" "${OV}/nav/src/ovutil.c" "gps_aid_protocol.c"
         "map_zoom.c" "map_header.c" "agnss.c" "epo.c" "l10n.c" "ui_fonts.c" "font_cyrillic_8.c" "font_cyrillic_14.c"
         "font_cyrillic_20.c" "font_cyrillic_28.c" "font_cyrillic_48.c" "font_latin_12.c" "font_latin_14.c" "font_latin_18.c" "font_latin_20.c" "font_latin_28.c"
    LDFRAGMENTS "linker.lf"
    PRIV_REQUIRES esp_http_client esp_http_server mbedtls app_update spi_flash esp_partition
    INCLUDE_DIRS "." "${OV}/ui_engine/include" "${OV}/ui_engine/src" "${OV}/core/include" "${OV}/nav/include"
    REQUIRES esp_lcd esp_driver_gpio esp_driver_ledc esp_driver_uart esp_timer esp_app_format fatfs sdmmc esp_driver_sdmmc vfs hal esp_driver_i2c json esp_driver_usb_serial_jtag esp_wifi esp_event esp_netif lwip lvgl esp_tinyusb tinyusb
)

# openvelo: LVGL calls the allocator in ov_lvmem.c
idf_component_get_property(lvgl_lib lvgl COMPONENT_LIB)
target_link_libraries(${lvgl_lib} PRIVATE ${COMPONENT_LIB})

# Development build (tools/app_build/run.sh, DEV=1): the developer console and the screen copy for `shot`. Never in a release.
if(OV_DEV)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE OV_DEVCON=1 OV_SCREEN_MIRROR=1)
    target_sources(${COMPONENT_LIB} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/ov_routeprobe.c")   # `route`: router measurements
endif()
if(OV_BLE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE OV_BLE=1)
    target_link_libraries(${COMPONENT_LIB} PRIVATE idf::bt)   # REQUIRES is read before -D variables exist, so it is added here
endif()

# The map reader and rasteriser are the hot loops of a map render: -O2 there
# (the rest of the firmware stays -Os).
set_source_files_properties(mapfile.c mapview.c PROPERTIES COMPILE_OPTIONS "-O2")
set_source_files_properties(mapnames.c PROPERTIES COMPILE_OPTIONS "-O2")
