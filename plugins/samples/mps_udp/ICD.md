# MPS UDP link: interface control document (version 2.0)

Between a mission planning station (**MPS**) and SkyTouch with the `mps_udp` plugin. The C structures are in
`mps_udp_icd.h` (include it on both sides); `tools/mps_udp_peer.py` is a working station in Python,
`console/mps_udp_send.cpp` a small C++ program that sends one fixed route and one fixed polygon and prints the
aircraft's positions (`console/build.cmd` builds it).

| Message | ID | From -> to | Payload |
|---|---|---|---|
| ROUTE | 0x0101 | MPS -> SkyTouch | `MpsRoute` + 0 or 2 .. 50 x `MpsWaypoint` |
| POLYGON | 0x0102 | MPS -> SkyTouch | `MpsPolygon` + 0 or 3 .. 150 x `MpsVertex` |
| AIRCRAFT | 0x0201 | SkyTouch -> MPS | `MpsAircraft`, periodically |
| ACK | 0x0202 | SkyTouch -> MPS | `MpsAck` |

## Transport

- UDP over IPv4, one message a datagram: **header (32 bytes) | payload | CRC-32 (4 bytes)**.
- SkyTouch receives on port **45500** and sends to **127.0.0.1:45501**; both are settings of the plugin.
- AIRCRAFT goes to the configured station. An ACK goes back to the address and port its message came from.
- A full route is 8,892 bytes and a full polygon 7,284: IP sends them as fragments, so the network must let UDP fragments through.

## Rules

- Little-endian, IEEE 754 floats, no padding.
- Degrees WGS84, feet above mean sea level, knots, NM, minutes, degrees Celsius. Times are UTC milliseconds since 1970-01-01.
- Not known: NaN for a float / double, 0 for a time. Latitude and longitude are required.
- Texts are ASCII, filled with 0 bytes. SkyTouch shows letters, digits, space and `- . / ( ) ,` and leaves out the rest.
- Reserved fields are sent as 0 and not read.
- Version 2 added the symbols (`icon`, `iconSizePx`): a waypoint was 152 bytes, a vertex 24.

## Header (every message)

| Offset | Type | Field | |
|---|---|---|---|
| 0 | u8[4] | sync | EB 90 4D 50 |
| 4 | u8 | versionMajor | 2; must be equal on both sides |
| 5 | u8 | versionMinor | 0; a minor version only adds |
| 6 | u16 | headerLength | 32; the payload starts here |
| 8 | u16 | messageId | the table above |
| 10 | u16 | flags | bit 0: ACK requested |
| 12 | u32 | payloadLength | without header and CRC |
| 16 | u32 | sequence | the sender's counter; a repeated message keeps its number |
| 20 | u16 | sourceId | the sender's station number (SkyTouch: a setting, default 1) |
| 22 | u16 | destinationId | the receiver's number, 0xFFFF = every station |
| 24 | u64 | timestampUtcMs | when it was sent |

**CRC-32** (last 4 bytes, over header + payload): IEEE 802.3 as in zlib, polynomial 0xEDB88320 reflected, start and final XOR 0xFFFFFFFF.

## ROUTE

One route is kept: a new one replaces it, `waypointCount` 0 removes it.

| Offset | Type | Field | |
|---|---|---|---|
| 0 | u64 | departureUtcMs | |
| 8 | u32 | routeId | |
| 12 | f32 | cruiseAltFt | |
| 16 | u16 | waypointCount | 0, 2 .. 50 |
| 18 | u8 | fuelUnit | 0 gal, 1 kg, 2 lb, 3 l |
| 19 | u8 + u32 | reserved | |
| 24 | char[32] | name | |

Then each waypoint (176 bytes): a nav log row, the leg that **ends** at it. The first one is the departure, with NaN for the leg's values.

| Offset | Type | Field | | Offset | Type | Field | |
|---|---|---|---|---|---|---|---|
| 0 | f64 | latDeg | required | 92 | f32 | windDirMagDeg | wind from |
| 8 | f64 | lngDeg | required | 96 | f32 | windKt | |
| 16 | u64 | etaUtcMs | | 100 | f32 | oatC | |
| 24 | char[16] | name | | 104 | f32 | distNM | leg |
| 40 | char[16] | airway | or procedure | 108 | f32 | accDistNM | from departure |
| 56 | f32 | altFt | | 112 | f32 | legMin | |
| 60 | f32 | iasKt | | 116 | f32 | accMin | from departure |
| 64 | f32 | tasKt | | 120 | f32 | fuel | leg |
| 68 | f32 | gsKt | | 124 | f32 | accFuel | from departure |
| 72 | f32 | climbFpm | descent - | 128 | f32 | fuelFlow | per hour |
| 76 | f32 | trueTrackDeg | | 132 | f32 | moraFt | |
| 80 | f32 | magTrackDeg | | 136 | f32 | msaFt | |
| 84 | f32 | magVarDeg | east + | 140 | f32 | speedLimitKt | |
| 88 | f32 | magHeadingDeg | | 144 | u8 | type | below |
| | | | | 145 | u8 | flags | bit 0 fly-over, bit 1 VFR |
| | | | | 146 | u8 | iconSizePx | 8 .. 128; 0 = 24 |
| | | | | 147 | u8[5] | reserved | |
| | | | | 152 | char[24] | icon | empty = no symbol |

`type`: 0 user point, 1 airport, 2 VOR, 3 NDB, 4 fix, 5 TOC, 6 TOD. With "Use as flight plan", types 1 .. 4 are looked up by
name in SkyTouch's database, a user point is taken by its position (to 1 arc second) and TOC / TOD are left out.

## POLYGON

At most 32 polygons are kept, each by its `polygonId`: the same number again replaces it, `vertexCount` 0 removes it
(`polygonId` 0xFFFFFFFF with 0 vertices: all).

| Offset | Type | Field | |
|---|---|---|---|
| 0 | u32 | polygonId | |
| 4 | u8 x 3 | red, green, blue | outline and fill |
| 7 | u8 | fillAlpha | the fill's opacity 1 .. 255 (at least 5 % is used); 0 = 35 % |
| 8 | u16 | vertexCount | 0, 3 .. 150 |
| 10 | u8 | flags | bit 0: filled |
| 11 | u8 | lineWidthPx | 1 .. 20; 0 = 3 |
| 12 | u32 | reserved | |
| 16 | char[32] | name | written at the first vertex |

Then each vertex (48 bytes); the first one is not repeated:

| Offset | Type | Field | |
|---|---|---|---|
| 0 | f64 | latDeg | required |
| 8 | f64 | lngDeg | required |
| 16 | f32 | altFt | |
| 20 | u8 | iconSizePx | 8 .. 128; 0 = 24 |
| 21 | u8[3] | reserved | |
| 24 | char[24] | icon | empty = no symbol |

The 2D map draws the polygon flat; the 3D view at the vertices' altitudes (NaN = on the ground).

## Symbols (icon, iconSizePx)

A waypoint or vertex with an `icon` gets that picture, `iconSizePx` wide and high on the screen; its label stands under it. An
empty `icon` = no symbol, whatever the size.

`icon` is the name of a picture in the plugin package's `images` folder: `flag` = `flag.svg`, or with its ending
(`tank.png`; svg, png, jpg, jpeg). In the package: `airport`, `waypoint`, `circle`, `vor`, `flag`, `target`, `warning`, `tower`.
Your own: put a square picture (at most 256 KB) in `samples/mps_udp/images` and build and install the package again.

- Characters `A-Z a-z 0-9 _ . -` only, else the message is refused with result 7.
- A name that is not in the package: a dot is drawn in its place.
- At most 64 different pairs of icon and size at a time, over the route and all polygons; the pilot is told when there are more.

## AIRCRAFT

Sent at the plugin's rate (default once a second, 0.1 .. 10 Hz, 0 = off), also without a position: the station sees that the link works.

| Offset | Type | Field | |
|---|---|---|---|
| 0 | u32 | valid | bit 0 position, 1 altitude, 2 heading, 3 pitch and roll, 4 speed, 5 course |
| 4 | u32 | ageMs | since SkyTouch gave the plugin this position; 0xFFFFFFFF = never. Over 10 s: not valid |
| 8 | f64 | latDeg | |
| 16 | f64 | lngDeg | |
| 24 | f32 | altFt | GPS altitude |
| 28 | f32 | trueHeadingDeg | |
| 32 | f32 | pitchDeg | nose up + |
| 36 | f32 | rollDeg | right wing down + |
| 40 | f32 | groundSpeedKt | |
| 44 | f32 | trueCourseDeg | |

## ACK

Sent only for a message with header flag bit 0. Without one within a second, send the same message again (same `sequence`): it changes nothing if it had arrived.

| Offset | Type | Field | |
|---|---|---|---|
| 0 | u32 | ackedSequence | |
| 4 | u16 | ackedMessageId | |
| 6 | u8 | result | below |
| 7 | u8 | reserved | |
| 8 | i32 | detail | -1 = none |

The header and the ACK are the same in every version: read an ACK whatever its `versionMajor` is, it may say "bad version".

`result`: 0 ok, 1 bad version, 2 unknown message, 3 bad length, 4 bad count, 5 bad position (`detail` = its index from 0),
6 no room (`detail` = the most kept), 7 bad icon name (`detail` = its index from 0). Only 0 changes anything in SkyTouch.

A datagram with wrong sync bytes, lengths or CRC, or from an address that is not allowed, is dropped without an answer
(counted as "refused" in Settings / Plugins).

## Security

The link has no encryption and no sign-in. By default SkyTouch takes data only from the station's IP address, which protects
against mistakes, not against someone who fakes that address: use it on a network you trust. A received route is only drawn;
the flight plan changes when the pilot chooses "Use as flight plan" and confirms.
