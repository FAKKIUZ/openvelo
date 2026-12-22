// SPDX-License-Identifier: GPL-3.0-or-later
// The two languages of the app: Italian on an Italian phone, English on every other one (as the phone page of the device).
package it.openvelo.notify

import java.util.Locale

fun tr(it: String, en: String): String = if (Locale.getDefault().language == "it") it else en
