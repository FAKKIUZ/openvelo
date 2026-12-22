// SPDX-License-Identifier: GPL-3.0-or-later
// Foreground service: keeps the process (and the Bluetooth link) alive while the phone is idle.
package it.openvelo.notify

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.IBinder

class LinkService : Service() {
    override fun onBind(i: Intent?): IBinder? = null

    override fun onStartCommand(i: Intent?, flags: Int, startId: Int): Int {
        val nm = getSystemService(Context.NOTIFICATION_SERVICE) as NotificationManager
        nm.createNotificationChannel(NotificationChannel("link", tr("Collegamento OpenVelo", "OpenVelo link"), NotificationManager.IMPORTANCE_MIN))
        val n = Notification.Builder(this, "link")
            .setContentTitle("OpenVelo Notify")
            .setContentText(tr("Inoltra le notifiche al ciclocomputer", "Forwards notifications to the bike computer"))
            .setSmallIcon(android.R.drawable.stat_sys_data_bluetooth)
            .setOngoing(true)
            .build()
        try {
            if (Build.VERSION.SDK_INT >= 29) startForeground(1, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE)
            else startForeground(1, n)
        } catch (e: Exception) {   // Android 14 refuses the type without the Bluetooth permission: stop, do not crash
            Link.start(this)
            stopSelf()
            return START_NOT_STICKY
        }
        Link.start(this)
        return START_STICKY
    }
}
