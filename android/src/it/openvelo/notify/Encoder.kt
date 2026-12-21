// SPDX-License-Identifier: GPL-3.0-or-later
// Builds the records of docs/NOTIFICHE-ANDROID.md. Pure Kotlin (no Android classes) so it runs in a plain JVM test.
package it.openvelo.notify

object Encoder {
    const val VER = 1
    const val OP_ADD = 1
    const val OP_REMOVE = 2
    const val OP_CLEAR = 3
    const val F_CALL = 1
    const val F_SILENT = 2
    const val MAX_RECORD = 185
    private const val HDR = 7
    private const val APP_BYTES = 24
    private const val TITLE_BYTES = 120
    private const val TEXT_BYTES = 150
    private const val TITLE_CHARS = 40
    private const val TEXT_CHARS = 100

    /** UTF-8 of `s`, cut on a character boundary at `maxChars` characters or `maxBytes` bytes (limits are in bytes on the device). */
    fun cut(s: String, maxChars: Int, maxBytes: Int): ByteArray {
        val out = java.io.ByteArrayOutputStream()
        var chars = 0
        var i = 0
        while (i < s.length) {
            val cp = s.codePointAt(i)
            i += Character.charCount(cp)
            if (cp in 0xD800..0xDFFF) continue   // lone surrogate: not text
            val b = String(Character.toChars(cp)).toByteArray(Charsets.UTF_8)
            if (chars + 1 > maxChars || out.size() + b.size > maxBytes) break
            out.write(b)
            chars++
        }
        return out.toByteArray()
    }

    private fun header(op: Int, id: Int, flags: Int): java.io.ByteArrayOutputStream {
        val o = java.io.ByteArrayOutputStream()
        o.write(VER); o.write(op)
        for (k in 0 until 4) o.write((id ushr (8 * k)) and 0xFF)
        o.write(flags and (F_CALL or F_SILENT))
        return o
    }

    /** ADD record, or null when there is nothing to show (title and text both empty). The text is shortened first when the record would pass 185 bytes. */
    fun add(id: Int, flags: Int, app: String, title: String, text: String): ByteArray? {
        val a = cut(app, APP_BYTES, APP_BYTES)
        val t = cut(title, TITLE_CHARS, TITLE_BYTES)
        var x = cut(text, TEXT_CHARS, TEXT_BYTES)
        if (t.isEmpty() && x.isEmpty()) return null
        val room = MAX_RECORD - HDR - 3 - a.size - t.size
        if (x.size > room) x = cut(text, TEXT_CHARS, maxOf(room, 0))
        val o = header(OP_ADD, id, flags)
        for (part in arrayOf(a, t, x)) { o.write(part.size); o.write(part) }
        return o.toByteArray()
    }

    fun remove(id: Int): ByteArray = header(OP_REMOVE, id, 0).toByteArray()
    fun clear(): ByteArray = header(OP_CLEAR, 0, 0).toByteArray()

    fun hex(b: ByteArray): String = b.joinToString("") { "%02x".format(it.toInt() and 0xFF) }
}
