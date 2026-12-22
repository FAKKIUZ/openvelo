// SPDX-License-Identifier: GPL-3.0-or-later
// One BleLink for the whole process, and its state text for the screen.
package it.openvelo.notify

import android.content.Context
import android.content.pm.PackageManager
import android.os.Build

object Link {
    @Volatile var state: String = tr("Non collegato", "Not connected")
    private var ble: BleLink? = null

    private fun get(ctx: Context): BleLink {
        ble?.let { return it }
        val b = BleLink(ctx.applicationContext) { state = it }
        ble = b
        return b
    }

    /** Bluetooth permissions of this Android version (Android 12+: scan and connect; older: location, needed by the scan). */
    fun hasPerms(ctx: Context): Boolean {
        fun ok(p: String) = ctx.checkSelfPermission(p) == PackageManager.PERMISSION_GRANTED
        return if (Build.VERSION.SDK_INT >= 31) ok(android.Manifest.permission.BLUETOOTH_CONNECT) && ok(android.Manifest.permission.BLUETOOTH_SCAN)
        else ok(android.Manifest.permission.ACCESS_FINE_LOCATION)
    }

    /** Starts the foreground service when Android lets it start (it needs the Bluetooth permission first), else only the link. */
    fun startService(ctx: Context) {
        if (!hasPerms(ctx)) { start(ctx); return }   // the link reports "Mancano i permessi Bluetooth"
        try { ctx.startForegroundService(android.content.Intent(ctx, LinkService::class.java)) } catch (e: Exception) { start(ctx) }
    }

    fun start(ctx: Context) { get(ctx).start() }
    fun stop(ctx: Context) { get(ctx).stop() }
    fun forget(ctx: Context) { get(ctx).forget() }
    fun send(ctx: Context, rec: ByteArray?) { if (rec != null) get(ctx).send(rec) }
}
