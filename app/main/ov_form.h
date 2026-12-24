/* openvelo: one text field of a form sent by the phone. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stddef.h>

/* Looks for `key` in a URL-encoded body ("a=1&name=Mario%20R") and writes its value to `out`, decoded and cleaned:
 * only printable ASCII and the letters the screen font has (UTF-8 U+00A1..U+00FF, Czech) are kept, spaces are
 * trimmed, the text is cut at `size`-1 bytes on a character boundary. Returns true when the key is there and
 * the cleaned text is not empty. `out` is always a valid string. */
bool ov_form_get(const char *body, const char *key, char *out, size_t size);

/* The value exactly as it was typed, for what must match somewhere else (a network name, a password): any UTF-8 character,
 * spaces at the ends too. An absent field gives an empty text and true. false, with an empty text: more than `size`-1 bytes,
 * a control character or broken UTF-8. */
bool ov_form_whole(const char *body, const char *key, char *out, size_t size);
