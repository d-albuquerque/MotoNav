# Bluetooth protocol

The board is a Bluetooth LE peripheral and accepts one phone at a time. Multi-byte numbers are little-endian. Text is UTF-8.

| | UUID |
|---|---|
| Service | `7A1E0001-5C0B-4E6F-9B52-4D4F544F4E56` |
| Phone → board (write, needs an encrypted link) | `7A1E0002-5C0B-4E6F-9B52-4D4F544F4E56` |
| Board → phone (notify) | `7A1E0003-5C0B-4E6F-9B52-4D4F544F4E56` |

Each write is one packet of up to 244 bytes. The first byte is the packet type. Data that does not fit is split into parts that must arrive in order. If one is lost, the board drops the whole set.

With an iPhone, notifications and music do not use this service. The board reads them straight from iOS through Apple's ANCS and AMS services.

## Phone → board

| Type | Meaning | Layout after the type byte |
|---|---|---|
| 1 | Navigation state, once per second | See below |
| 2 | Street or instruction | text |
| 3 | Route line | route id, part, parts, then `int16 x, int16 y` per point |
| 4 | Call or message | kind, flags, `app\0title\0text` |
| 5 | Music | flags, volume, `u32` duration, `u32` position (tenths of a second), `app\0title\0artist` |
| 6 | Nearby streets | origin id, id, part, parts, then `int16 x, int16 y, u8 width` per point. Width 0 starts a new line |
| 7 | Hello from Android, with the time | reserved, hour, minute, second |
| 8 | Album art | id, part, parts, JPEG data. 360 × 360 px, at most 48 KB |
| 9 | Contact photo | id, part, parts, BC1 blocks. 92 × 92 px |
| 10 | Hello from iPhone | reserved |
| 11 | Which favourites exist | bit 0 home, bit 1 work |
| 12 | Short notice | text |
| 13 | Phone control page | state, QR side (29), QR bits, `address\0code\0` |
| 14 | Phone Wi-Fi state | 1 on, 0 off |
| 15 | Lean angle | `int8` degrees, positive to the right |
| 16 | Speed without a route | km/h, 255 for none |

In types 8 and 9, `parts` = 0 clears the picture.

**Type 4.** Kind: 0 call ended, 1 incoming call, 2 missed call, 3 message. Flags: bit 0 can answer, bit 1 can decline.

**Type 5.** Flags: bit 0 a player exists, bit 1 playing. A volume above 100 means unknown.

### Type 1, navigation state

Positions, here and in types 3 and 6, are in metres from an origin that the app chooses, with x to the east and y to the north. The app moves the origin on long trips, and then changes the origin id.

| Offset | Type | Value |
|---|---|---|
| 1 | u8 | flags: 1 active, 2 rerouting, 4 arrived, 8 on route, 16 no GPS |
| 2 | u8 | manoeuvre: 0 straight, 1 turn, 2 roundabout, 3 U-turn, 4 arrive, 5 start |
| 3 | u8 | roundabout exit, 0 if unknown |
| 4 | i16 | turn angle in degrees, negative to the left |
| 6 | u32 | metres to the manoeuvre |
| 10 | u32 | reserved |
| 14 | u32 | metres to the destination |
| 18 | u32 | seconds to the destination |
| 22 | u16 | trip progress, 0 to 1000 |
| 24 | u16 | speed, km/h × 10 |
| 26 | u16 | arrival, minutes after midnight |
| 28 | u16 | heading, degrees × 10 |
| 30 | u8 | route id that the position belongs to |
| 31 | i16 | x |
| 33 | i16 | y |
| 35 | u8 | speed limit in km/h, 0 if unknown (optional) |
| 36 | u8 | origin id, to match the streets in type 6 (optional) |

The board ends the route if no state arrives for 60 seconds.

## Board → phone

| Type | Meaning | Layout after the type byte |
|---|---|---|
| 1 | Answer or decline the call | 1 answer, 0 decline |
| 2 | Music command (Android) | 0 play or pause, 1 next, 2 previous, 3 volume up, 4 volume down |
| 3 | Ask for the album art (iPhone) | id, `text\0text` |
| 4 | Ask for the contact photo (iPhone) | id, `text\0text` |
| 5 | Start a route to a favourite | 0 home, 1 work |
| 6 | End the route | 1 |

The reference code is in [`route_nav.cpp`](../firmware/MotoGPS/route_nav.cpp), [`phone_packets.cpp`](../firmware/MotoGPS/phone_packets.cpp) and [`ancs_nav.cpp`](../firmware/MotoGPS/ancs_nav.cpp) on the board, and in [`Packets.java`](../android/app/src/main/java/pt/motonav/Packets.java) and [`Packets.swift`](../ios/Sources/Packets.swift) on the phones.
