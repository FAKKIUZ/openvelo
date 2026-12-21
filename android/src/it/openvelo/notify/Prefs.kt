// SPDX-License-Identifier: GPL-3.0-or-later
// The only things the app keeps: the apps to forward and the address of the device. Never a notification text.
package it.openvelo.notify

import android.content.Context

object Prefs {
    private fun sp(c: Context) = c.getSharedPreferences("openvelo", Context.MODE_PRIVATE)
    fun apps(c: Context): Set<String> = sp(c).getStringSet("apps", emptySet()) ?: emptySet()
    fun setApps(c: Context, s: Set<String>) { sp(c).edit().putStringSet("apps", HashSet(s)).apply() }
    fun addr(c: Context): String? = sp(c).getString("addr", null)
    fun setAddr(c: Context, a: String?) { sp(c).edit().putString("addr", a).apply() }
}
