/* openvelo: shared look values (radii, spacing). SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#define R_PANEL 16   /* every panel that floats over a page: popup, dialog, toast, strip, map card, control-centre sheet */
#define R_ROW 12     /* value / list row */
#define R_NAV 14     /* navigation row (Settings) */
#define R_BTN 14     /* button, pages and popups */
#define R_BOX 14     /* framed box or card inside a page */
#define R_CTRL 16    /* square control button (key) */
#define R_TILE 10    /* square icon tile */
#define PAD_H 12     /* horizontal padding of a row or box */
#define PAD_H_S 10   /* tighter horizontal padding (navigation rows, Home rows) */
#define GAP_XS 4     /* gaps between rows or items, small to large */
#define GAP_S 6
#define GAP 8
#define GAP_M 10
#define GAP_L 12

#define REMIND_DRINK 0x2F86EB   /* icons of the reminder window, readable on the day and the night panel */
#define REMIND_EAT 0xD9822B

/* disc colours of the navigation rows, one name per role; no colour on more than two roles, no two roles nearly alike (test_style_tokens.py) */
#define DISC_ACTIVITY 0xBF531C
#define DISC_AUDIO 0x12A5C9
#define DISC_BIKE 0x8DB600
#define DISC_CLIMB 0xD9822B
#define DISC_HEART 0xD6409F
#define DISC_KEYS 0x6B7C93
#define DISC_LANG 0x9B6BE0
#define DISC_MAP 0x2E9E57
#define DISC_POWER 0xE0A30F
#define DISC_PROFILE 0xE5484D
#define DISC_REMIND 0x0E8C7F
#define DISC_ROUTE 0x2E9E57
#define DISC_SCREEN 0xE0A30F
#define DISC_SENSOR 0x12A5C9
#define DISC_SERVICES 0x4A5FC1
#define DISC_SYSTEM 0x8A94A0
