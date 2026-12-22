# Vendor route files (`NAVIGATION/route_<id>.bin`)

Observed on 11 files from one CC700 Pro backup (vendor firmware V1.716), read on a PC from the copy. No real route data is stored in this repository. OpenVelo only reads these files; it never writes or deletes them (`emmc-file-policy.md`).

`reroute_use.bin` in the same folder was not analysed.

## Header (little endian)

| Offset | Type | Meaning | Confidence |
|---|---|---|---|
| 0 | u32 | creation time, Unix seconds | dates plausible |
| 4 | char[32] | route name, NUL terminated (longer names are cut at 31 bytes) | verified |
| 36 | u32 | estimated duration, seconds | inferred (3.3 s per metre in every file) |
| 40 | u32 | length, metres | verified against the points |
| 44 | i32 | climb, metres | inferred, not checked |
| 48 | i32 | unknown | |
| 52 | u16 x3 | elevation in decimetres: unknown, max, min | max and min match the points in one file; a file with 2500, 2500, 2500 does not |
| 124 | 4 bytes | marker `A5 5A 55 AA` | verified |

## Blocks

From offset 128: `u32 length` followed by `length` bytes of protobuf, repeated. The chain ends at a length of `0xFFFFFFFF`. Some data of unknown meaning (about 30 to 80 bytes) follows; ignore it.

Block message:

| Field | Type | Meaning |
|---|---|---|
| 1 | message | turn instruction (start point, end point, road name, more); not decoded |
| 2 | varint | unknown |
| 3 | repeated message | track points of this block |

Point message:

| Field | Type | Meaning | Confidence |
|---|---|---|---|
| 1 | sint32 | latitude, semicircles (x 180 / 2^31) | verified |
| 2 | sint32 | longitude, semicircles | verified |
| 3 | sint32 | elevation, decimetres | matches the header range |
| 4 | varint | 0 in every point | |
| 5 | varint | distance from the start, centimetres | last value equals the header length |
| 8 | float | heading, degrees 0..360 | inferred |
| 9 | | unknown | |

Concatenating field 3 of all blocks gives the whole track: points at most 75 m apart, and the summed distance is within 0.5 % of the header length (checked on one file).
