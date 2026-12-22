// SPDX-License-Identifier: GPL-3.0-or-later
// Plain JVM test of Encoder against samples/notify-records.txt (the same file test/app/test_ov_notify_wire.c parses).
import it.openvelo.notify.Encoder
import it.openvelo.notify.tr
import java.io.File

fun check(ok: Boolean, what: String) { if (!ok) { println("FAIL: $what"); System.exit(1) } }

fun main(args: Array<String>) {
    var n = 0
    for (line in File(args[0]).readLines(Charsets.UTF_8)) {
        if (line.startsWith("#") || line.isBlank()) continue
        val f = line.split("\t")
        val rec = Encoder.add(f[0].toLong().toInt(), f[1].toInt(), f[2], f[3], f[4])
        check(rec != null && Encoder.hex(rec) == f[5], "golden case ${f[0]}")
        n++
    }
    check(Encoder.hex(Encoder.remove(9)) == "01020900000000", "remove")
    check(Encoder.hex(Encoder.clear()) == "01030000000000", "clear")
    check(Encoder.add(1, 0, "a", "", "") == null, "empty record is not sent")
    check(Encoder.add(1, 0xFF, "a", "t", "x")!![6].toInt() == 3, "unknown flag bits are dropped")
    val emoji = Encoder.add(1, 0, "a", "Ciao \uD83D\uDE00", "ok")!!   // 4-byte character kept whole
    check(emoji.size == 7 + 1 + 1 + 1 + 9 + 1 + 2, "emoji record length")
    val lone = Encoder.add(1, 0, "a", "x\uD83Dy", "")!!               // lone surrogate dropped, no crash
    check(String(lone, 10, 2, Charsets.UTF_8) == "xy" && lone[9].toInt() == 2, "lone surrogate")
    for (len in 0..400) {                                               // never above 185 bytes, never an invalid cut
        val r = Encoder.add(1, 0, "p".repeat(len), "\u0416".repeat(len), "\u0416".repeat(len)) ?: continue
        check(r.size <= Encoder.MAX_RECORD, "record size at $len")
    }
    for ((lang, want) in listOf("it-IT" to "si", "it-CH" to "si", "en-US" to "yes", "de-DE" to "yes", "ru-RU" to "yes")) {
        java.util.Locale.setDefault(java.util.Locale.forLanguageTag(lang))
        check(tr("si", "yes") == want, "language $lang")
    }
    println("PASS: Encoder ($n golden cases)")
}
