// SPDX-License-Identifier: GPL-3.0-or-later
// Bluetooth LE client of the "OpenVelo Notify" service (docs/NOTIFICHE-ANDROID.md). Everything runs on the main thread.
package it.openvelo.notify

import android.annotation.SuppressLint
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothGattCallback
import android.bluetooth.BluetoothGattCharacteristic
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothProfile
import android.bluetooth.BluetoothStatusCodes
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanFilter
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.location.LocationManager
import android.os.Build
import android.os.Handler
import android.os.Looper
import java.util.UUID

@SuppressLint("MissingPermission")   // Link.hasPerms() is checked before anything touches the radio
class BleLink(private val ctx: Context, private val setState: (String) -> Unit) {
    companion object {
        val SVC: UUID = UUID.fromString("8015aab7-c60a-49dd-a06a-3a2631789ee1")
        val WRITE: UUID = UUID.fromString("8015aab8-c60a-49dd-a06a-3a2631789ee1")
        val CAPS: UUID = UUID.fromString("8015aab9-c60a-49dd-a06a-3a2631789ee1")
        const val NAME = "OpenVelo"   // the service UUID sits in the scan response, which a filter may not see: match the name
        private const val QUEUE_MAX = 16
        private const val AUTH = 5      // GATT_INSUFFICIENT_AUTHENTICATION
        private const val ENCRYPT = 15  // GATT_INSUFFICIENT_ENCRYPTION
    }

    private val main = Handler(Looper.getMainLooper())
    private val adapter: BluetoothAdapter? = (ctx.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager).adapter
    private var gatt: BluetoothGatt? = null
    private var write: BluetoothGattCharacteristic? = null
    private var caps: BluetoothGattCharacteristic? = null
    private var ready = false
    private var writing = false
    private var wanted = false
    private var scanning = false
    private var retryMs = 5000L
    private var bondRx: BroadcastReceiver? = null
    private val queue = java.util.ArrayDeque<ByteArray>()

    // Android 11 and older only find devices with the phone's Location switched on
    private fun locationOff(): Boolean {
        if (Build.VERSION.SDK_INT > 30) return false
        val lm = ctx.getSystemService(Context.LOCATION_SERVICE) as LocationManager
        return if (Build.VERSION.SDK_INT >= 28) !lm.isLocationEnabled
        else !(lm.isProviderEnabled(LocationManager.GPS_PROVIDER) || lm.isProviderEnabled(LocationManager.NETWORK_PROVIDER))
    }

    @Suppress("DEPRECATION")   // the typed overload exists from Android 13
    private fun deviceOf(i: Intent): BluetoothDevice? =
        if (Build.VERSION.SDK_INT >= 33) i.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE, BluetoothDevice::class.java)
        else i.getParcelableExtra<BluetoothDevice>(BluetoothDevice.EXTRA_DEVICE)

    /** Connects to the stored device, or scans for it the first time. Safe to call again. */
    fun start() { main.post { doStart() } }

    private fun doStart() {
        wanted = true
        if (gatt != null || scanning) return
        if (adapter == null || !adapter.isEnabled) { setState(tr("Bluetooth spento", "Bluetooth is off")); return }
        if (!Link.hasPerms(ctx)) { setState(tr("Mancano i permessi Bluetooth", "Bluetooth permissions are missing")); return }
        if (bondRx == null) {
            bondRx = object : BroadcastReceiver() {
                override fun onReceive(c: Context, i: Intent) {
                    val dev = deviceOf(i)
                    val state = i.getIntExtra(BluetoothDevice.EXTRA_BOND_STATE, BluetoothDevice.BOND_NONE)
                    // bonded: read the capabilities again, they were refused while the link was not protected
                    if (state == BluetoothDevice.BOND_BONDED && dev?.address == Prefs.addr(ctx)) main.post { gatt?.let { if (!ready) readCaps(it) } }
                }
            }
            ctx.registerReceiver(bondRx, IntentFilter(BluetoothDevice.ACTION_BOND_STATE_CHANGED))
        }
        connect()
    }

    fun stop() {
        main.post {
            wanted = false
            stopScan()
            bondRx?.let { try { ctx.unregisterReceiver(it) } catch (e: IllegalArgumentException) { } }
            bondRx = null
            ready = false
            gatt?.let { it.disconnect(); it.close() }
            gatt = null
            queue.clear()
            setState(tr("Fermo", "Stopped"))
        }
    }

    /** Forgets the stored device: the next start scans again. */
    fun forget() { Prefs.setAddr(ctx, null) }

    /** Sends a record now; dropped when the link is not ready (an old notification is worth nothing). */
    fun send(rec: ByteArray) {
        main.post {
            if (!ready) return@post
            if (queue.size >= QUEUE_MAX) queue.poll()
            queue.add(rec)
            flush()
        }
    }

    private fun connect() {
        val addr = Prefs.addr(ctx)
        if (addr == null) { scan(); return }
        setState(tr("Connessione...", "Connecting..."))
        gatt = adapter!!.getRemoteDevice(addr).connectGatt(ctx, true, cb, BluetoothDevice.TRANSPORT_LE)
    }

    private val scanTimeout = Runnable {
        if (scanning) { stopScan(); setState(tr("OpenVelo non trovato", "OpenVelo not found")); retry() }
    }

    private val scanCb = object : ScanCallback() {
        override fun onScanResult(callbackType: Int, r: ScanResult) {
            stopScan()
            Prefs.setAddr(ctx, r.device.address)
            setState(tr("Trovato, connessione...", "Found, connecting..."))
            gatt = r.device.connectGatt(ctx, false, cb, BluetoothDevice.TRANSPORT_LE)
        }
        override fun onScanFailed(errorCode: Int) { scanning = false; setState(tr("Ricerca fallita ($errorCode)", "Search failed ($errorCode)")); retry() }
    }

    private fun scan() {
        val sc = adapter?.bluetoothLeScanner
        if (sc == null) { setState(tr("Bluetooth spento", "Bluetooth is off")); return }
        if (locationOff()) { setState(tr("Accendi la Posizione del telefono: serve per cercare il Bluetooth", "Turn on the phone's Location: the Bluetooth search needs it")); retry(); return }
        scanning = true
        setState(tr("Ricerca di OpenVelo...", "Searching for OpenVelo..."))
        val filters = listOf(ScanFilter.Builder().setDeviceName(NAME).build())
        sc.startScan(filters, ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build(), scanCb)
        main.postDelayed(scanTimeout, 20000)
    }

    private fun stopScan() {
        if (!scanning) return
        scanning = false
        main.removeCallbacks(scanTimeout)
        adapter?.bluetoothLeScanner?.stopScan(scanCb)
    }

    private fun retry() {
        if (!wanted) return
        main.postDelayed({ if (wanted && gatt == null && !scanning) connect() }, retryMs)
        retryMs = minOf(retryMs * 2, 60000L)   // 5 s, 10 s ... 60 s: no battery drain while the device is away
    }

    private fun readCaps(g: BluetoothGatt) {
        val c = caps ?: return
        if (!g.readCharacteristic(c)) setState(tr("Lettura non riuscita", "Read failed"))
    }

    private fun capsRead(g: BluetoothGatt, value: ByteArray, status: Int) {
        when {
            status == 0 && value.size >= 4 && value[0].toInt() == Encoder.VER -> { ready = true; setState(tr("Collegato", "Connected")); flush() }
            status == 0 -> setState(tr("Versione del protocollo non supportata", "Protocol version not supported"))
            status == AUTH || status == ENCRYPT -> setState(tr("Abbinamento: confronta il codice sul telefono e sul GEOID", "Pairing: compare the code on the phone and on the GEOID"))
            else -> setState(tr("Errore di lettura ($status)", "Read error ($status)"))
        }
    }

    private fun written(status: Int) {
        writing = false
        if (status == 0) queue.poll()
        else if (status == AUTH || status == ENCRYPT) { ready = false; setState(tr("Abbinamento: confronta il codice sul telefono e sul GEOID", "Pairing: compare the code on the phone and on the GEOID")); return }
        else { queue.poll(); setState(tr("Errore di scrittura ($status)", "Write error ($status)")) }
        flush()
    }

    @Suppress("DEPRECATION")   // the API 33 overload does not exist below
    private fun flush() {
        val g = gatt
        val w = write
        if (!ready || writing || g == null || w == null) return
        val rec = queue.peek() ?: return
        writing = true
        val ok = if (Build.VERSION.SDK_INT >= 33) {
            g.writeCharacteristic(w, rec, BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT) == BluetoothStatusCodes.SUCCESS
        } else {
            w.writeType = BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
            w.value = rec
            g.writeCharacteristic(w)
        }
        if (!ok) { writing = false; queue.poll(); setState(tr("Scrittura non riuscita", "Write failed")) }
    }

    private val cb = object : BluetoothGattCallback() {
        override fun onConnectionStateChange(g: BluetoothGatt, status: Int, newState: Int) {
            main.post {
                if (newState == BluetoothProfile.STATE_CONNECTED) {
                    retryMs = 5000L
                    setState(tr("Collegato, preparo...", "Connected, getting ready..."))
                    g.requestMtu(247)
                } else {
                    ready = false; writing = false; write = null; caps = null
                    queue.clear()
                    g.close()
                    if (gatt === g) gatt = null
                    setState(tr("Scollegato", "Disconnected"))
                    retry()
                }
            }
        }

        override fun onMtuChanged(g: BluetoothGatt, mtu: Int, status: Int) { main.post { g.discoverServices() } }

        override fun onServicesDiscovered(g: BluetoothGatt, status: Int) {
            main.post {
                val s = g.getService(SVC)
                write = s?.getCharacteristic(WRITE)
                caps = s?.getCharacteristic(CAPS)
                if (write == null || caps == null) setState(tr("Servizio OpenVelo non trovato", "OpenVelo service not found")) else readCaps(g)   // the read also starts the pairing
            }
        }

        // API 33+ calls this one ...
        override fun onCharacteristicRead(g: BluetoothGatt, c: BluetoothGattCharacteristic, value: ByteArray, status: Int) {
            main.post { capsRead(g, value, status) }
        }

        // ... older versions the one below
        @Suppress("DEPRECATION", "OVERRIDE_DEPRECATION")
        override fun onCharacteristicRead(g: BluetoothGatt, c: BluetoothGattCharacteristic, status: Int) {
            val v = c.value ?: ByteArray(0)
            main.post { capsRead(g, v, status) }
        }

        override fun onCharacteristicWrite(g: BluetoothGatt, c: BluetoothGattCharacteristic, status: Int) { main.post { written(status) } }
    }
}
