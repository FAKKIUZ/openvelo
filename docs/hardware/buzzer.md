# Buzzer (CC700 Pro)

Status: **tried on a device 2026-12-21**: every tone 0-27 was sent with the dev console and recorded, and the
tones of the original V1.716 were heard on the unit. Tones 0-18, 20-23 sound; 19 and 24-27 are silent.

The ESP32 does not drive the buzzer: it asks the nRF, with the usual frame
(`[A5][len+4][6F][F1][type][cmd][payload][crc16]`), type 2, cmd 0x10, payload

    E2 01 <tone> 00 00 00 00 00      tone <= 27

This is `nrf_link_send_ctrl(2, 0x01, tone, 0)`.

## How it was found
Read-only analysis of the original firmware V1.716 on the maintainer's own unit,
nothing copied into this repository. One routine builds
that payload after two settings checks, and is called from about fifty places.

Tone numbers by the place that sends them (meaning **inferred**, not heard):

| tone | sent by |
|---|---|
| 0 | button callbacks, map zoom buttons, most dialogs |
| 1, 3, 4, 5 | ride state changes |
| 2 | route planning done |
| 8, 9 | notification, firmware update failed |
| 20 | off the planned route |
| 21, 22 | a notification timer |
| 23 | start-up |
| 24, 25 | one of two, chosen by a setting |

## What to check on the device (needs a written authorisation)
That `E2 01 00` makes a short click, then how each tone in `ov_beep.h` sounds.
Some ids may drive something other than the buzzer (c606-oss calls group 1
"LED/misc" on the C606).

## What the original plays (heard by the user, 2026-12-21)
| tone | event | tone | event |
|---|---|---|---|
| 0 | click, pause, resume, auto pause | 7 | power off |
| 1 | ride start, turn directions | 8 | notification of other apps |
| 2 | arrival (proposed) | 9 | call |
| 3 | ride end | 20 | off route |
| 4 | notification | 23 | GPS fix |
| 6 | power on (played by the device itself) | 5, 10-19, 21, 22 | not used |

Shape of each tone (recording at 20 cm, phone mic, lossy): duration 100 ms to 3 s, pitch 2.5 to 8 kHz, tone 18 is a
3 s continuous sound, tones 5 and 15 are three beeps, 11, 12, 16, 17 two. Volume is not set by the frame.
OpenVelo uses the same numbers (`app/main/ov_beep.h`); tone 5 for "GPS or sensor lost" is our own choice.
