// SPDX-License-Identifier: GPL-3.0-or-later
// One screen: grant access, connect, choose the apps. Built in code (no resource files).
package it.openvelo.notify

import android.app.Activity
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.provider.Settings
import android.widget.Button
import android.widget.CheckBox
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView

class MainActivity : Activity() {
    private lateinit var status: TextView
    private lateinit var access: TextView
    private lateinit var perms: TextView
    private val main = Handler(Looper.getMainLooper())
    private val tick = object : Runnable {
        override fun run() { refresh(); main.postDelayed(this, 1000) }
    }

    private fun dp(v: Int) = (v * resources.displayMetrics.density).toInt()

    private fun button(parent: LinearLayout, text: String, action: () -> Unit) {
        val b = Button(this)
        b.text = text
        b.isAllCaps = false
        b.setOnClickListener { action() }
        parent.addView(b)
    }

    private fun label(parent: LinearLayout, text: String, size: Float = 14f): TextView {
        val t = TextView(this)
        t.text = text
        t.textSize = size
        t.setPadding(0, dp(8), 0, dp(4))
        parent.addView(t)
        return t
    }

    override fun onCreate(b: Bundle?) {
        super.onCreate(b)
        val col = LinearLayout(this)
        col.orientation = LinearLayout.VERTICAL
        col.setPadding(dp(16), dp(16), dp(16), dp(16))
        val scroll = ScrollView(this)
        scroll.addView(col)
        setContentView(scroll)

        label(col, "OpenVelo Notify", 22f)
        status = label(col, "")
        access = label(col, "")
        perms = label(col, "")
        button(col, "1. Consenti l'accesso alle notifiche") { startActivity(Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS)) }
        button(col, "2. Permessi Bluetooth e notifiche") { askPermissions() }
        button(col, "3. Collega a OpenVelo") { connectNow() }
        button(col, "Invia una notifica di prova") { Link.send(this, Encoder.add(1, 0, "openvelo", "OpenVelo", "Prova da Android")) }
        label(col, "Se il telefono chiude l'app in background (Xiaomi): togli le restrizioni di batteria e consenti l'avvio automatico.")
        button(col, "Impostazioni batteria") { startActivity(Intent(Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS)) }
        button(col, "Info app (permessi e avvio automatico)") {
            startActivity(Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.parse("package:$packageName")))
        }
        label(col, "Se non si abbina: nelle impostazioni Bluetooth del telefono dimentica \"OpenVelo\", poi premi 3.")
        button(col, "Dimentica il GEOID") { Link.stop(this); Link.forget(this) }

        label(col, "App da inoltrare", 18f)
        val chosen = HashSet(Prefs.apps(this))
        val launcher = Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER)
        val apps = packageManager.queryIntentActivities(launcher, 0)
            .map { Pair(it.loadLabel(packageManager).toString(), it.activityInfo.packageName) }
            .distinctBy { it.second }
            .filter { it.second != packageName }
            .sortedBy { it.first.lowercase() }
        for ((name, pkg) in apps) {
            val c = CheckBox(this)
            c.text = name
            c.isChecked = pkg in chosen
            c.setOnCheckedChangeListener { _, on ->
                if (on) chosen.add(pkg) else chosen.remove(pkg)
                Prefs.setApps(this, chosen)
            }
            col.addView(c)
        }
    }

    private fun neededPermissions(): Array<String> {
        val p = ArrayList<String>()
        if (Build.VERSION.SDK_INT >= 31) { p.add(android.Manifest.permission.BLUETOOTH_CONNECT); p.add(android.Manifest.permission.BLUETOOTH_SCAN) }
        else p.add(android.Manifest.permission.ACCESS_FINE_LOCATION)
        if (Build.VERSION.SDK_INT >= 33) p.add(android.Manifest.permission.POST_NOTIFICATIONS)
        return p.toTypedArray()
    }

    private fun askPermissions() {
        val missing = neededPermissions().filter { checkSelfPermission(it) != PackageManager.PERMISSION_GRANTED }
        if (missing.isNotEmpty()) requestPermissions(missing.toTypedArray(), 1)
    }

    private var connectAfterAsk = false

    private fun connectNow() {
        val missing = neededPermissions().filter { checkSelfPermission(it) != PackageManager.PERMISSION_GRANTED }
        if (missing.isEmpty()) { Link.startService(this); return }
        connectAfterAsk = true   // the service needs the permission: start it from the answer
        requestPermissions(missing.toTypedArray(), 1)
    }

    override fun onRequestPermissionsResult(code: Int, perms: Array<String>, res: IntArray) {
        if (connectAfterAsk) { connectAfterAsk = false; Link.startService(this) }
        refresh()
    }

    private fun listenerOn(): Boolean =
        (Settings.Secure.getString(contentResolver, "enabled_notification_listeners") ?: "").contains(packageName)

    private fun refresh() {
        status.text = "Stato: " + Link.state
        access.text = "Accesso alle notifiche: " + (if (listenerOn()) "consentito" else "NON consentito")
        // after two refusals Android stops asking: the way back is the app info page
        perms.text = if (Link.hasPerms(this)) "Permessi Bluetooth: concessi"
            else "Permessi Bluetooth: mancano. Se il telefono non li chiede più: Info app > Autorizzazioni."
    }

    override fun onResume() { super.onResume(); main.post(tick) }
    override fun onPause() { super.onPause(); main.removeCallbacks(tick) }
}
