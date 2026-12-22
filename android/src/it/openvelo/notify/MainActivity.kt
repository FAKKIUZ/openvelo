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
        button(col, tr("1. Consenti l'accesso alle notifiche", "1. Allow notification access")) { startActivity(Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS)) }
        button(col, tr("2. Permessi Bluetooth e notifiche", "2. Bluetooth and notification permissions")) { askPermissions() }
        button(col, tr("3. Collega a OpenVelo", "3. Connect to OpenVelo")) { connectNow() }
        button(col, tr("Invia una notifica di prova", "Send a test notification")) { Link.send(this, Encoder.add(1, 0, "openvelo", "OpenVelo", tr("Prova da Android", "Test from Android"))) }
        label(col, tr("Se il telefono chiude l'app in background (Xiaomi): togli le restrizioni di batteria e consenti l'avvio automatico.", "If the phone closes the app in the background (Xiaomi): remove the battery restrictions and allow autostart."))
        button(col, tr("Impostazioni batteria", "Battery settings")) { startActivity(Intent(Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS)) }
        button(col, tr("Info app (permessi e avvio automatico)", "App info (permissions and autostart)")) {
            startActivity(Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.parse("package:$packageName")))
        }
        label(col, tr("Se non si abbina: nelle impostazioni Bluetooth del telefono dimentica \"OpenVelo\", poi premi 3.", "If it does not pair: forget \"OpenVelo\" in the phone's Bluetooth settings, then press 3."))
        button(col, tr("Dimentica il GEOID", "Forget the GEOID")) { Link.stop(this); Link.forget(this) }

        label(col, tr("App da inoltrare", "Apps to forward"), 18f)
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
        status.text = tr("Stato: ", "Status: ") + Link.state
        access.text = tr("Accesso alle notifiche: ", "Notification access: ") + (if (listenerOn()) tr("consentito", "allowed") else tr("NON consentito", "NOT allowed"))
        // after two refusals Android stops asking: the way back is the app info page
        perms.text = if (Link.hasPerms(this)) tr("Permessi Bluetooth: concessi", "Bluetooth permissions: granted")
            else tr("Permessi Bluetooth: mancano. Se il telefono non li chiede più: Info app > Autorizzazioni.", "Bluetooth permissions: missing. If the phone no longer asks for them: App info > Permissions.")
    }

    override fun onResume() { super.onResume(); main.post(tick) }
    override fun onPause() { super.onPause(); main.removeCallbacks(tick) }
}
