// SPDX-License-Identifier: GPL-3.0-or-later
// Reads the phone notifications (the user grants "Notification access") and sends the chosen apps' ones to the device.
// Texts are never logged or stored: they go from the notification to the record and no further.
package it.openvelo.notify

import android.app.Notification
import android.service.notification.NotificationListenerService
import android.service.notification.StatusBarNotification

class NotifyListener : NotificationListenerService() {
    // key -> (id on the device, hash of what was sent): an unchanged re-post is not sent again, and two keys never share an id
    private class Sent(val id: Int, var hash: Int)
    private val sent = HashMap<String, Sent>()
    private var nextId = 1

    override fun onListenerConnected() { Link.startService(this) }   // Android 12+ may refuse a foreground start from here: the process is alive anyway

    override fun onListenerDisconnected() { sent.clear() }

    override fun onNotificationPosted(sbn: StatusBarNotification) {
        val n = sbn.notification
        if (sbn.packageName == packageName || sbn.packageName !in Prefs.apps(this)) return
        if (sbn.isOngoing || (n.flags and Notification.FLAG_GROUP_SUMMARY) != 0) return   // players, downloads, group headers
        val title = n.extras.getCharSequence(Notification.EXTRA_TITLE)?.toString() ?: ""
        val text = n.extras.getCharSequence(Notification.EXTRA_TEXT)?.toString() ?: ""
        val h = (title + "\u0000" + text).hashCode()
        val s = sent.getOrPut(sbn.key) { Sent(nextId++, h - 1) }
        if (s.hash == h) return
        s.hash = h
        var flags = 0
        if (n.category == Notification.CATEGORY_CALL) flags = flags or Encoder.F_CALL
        val rank = Ranking()
        if (currentRanking.getRanking(sbn.key, rank) && rank.importance < android.app.NotificationManager.IMPORTANCE_DEFAULT) flags = flags or Encoder.F_SILENT
        Link.send(this, Encoder.add(s.id, flags, sbn.packageName, title, text))
    }

    override fun onNotificationRemoved(sbn: StatusBarNotification) {
        sent.remove(sbn.key)?.let { Link.send(this, Encoder.remove(it.id)) }
    }
}
