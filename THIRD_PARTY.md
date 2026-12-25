# Third-party code, fonts and services

The [MIT license](LICENSE) covers the code written for MotoNav. It does not cover the items below.

## Files in this repository

| File | Origin | License |
|---|---|---|
| `firmware/MotoGPS/scr_st77916.h`, `firmware/MotoGPS/pincfg.h` | Adapted from the demo code that ships with the JC3636W518 board | The demo states no license. All rights stay with the board manufacturer |
| `firmware/MotoGPS/fonts_latin.c` | Generated from Montserrat Medium | [SIL Open Font License 1.1](licenses/Montserrat-OFL.txt) |
| `firmware/lv_conf.h` | LVGL configuration template | MIT |

## Libraries you install

| Library | License |
|---|---|
| [LVGL](https://github.com/lvgl/lvgl) 8.4 | MIT |
| [ESP32_Display_Panel](https://github.com/esp-arduino-libs/ESP32_Display_Panel) 0.1.4 and [ESP32_IO_Expander](https://github.com/esp-arduino-libs/ESP32_IO_Expander) 0.0.2 | Apache 2.0 |
| [NimBLE-Arduino](https://github.com/h2zero/NimBLE-Arduino) | Apache 2.0 |
| [TinyGPSPlus](https://github.com/mikalhart/TinyGPSPlus) | LGPL 2.1 or later |
| [JPEGDEC](https://github.com/bitbank2/JPEGDEC) (only with `COVER_ART 1`) | Apache 2.0 |
| [ChronosESP32](https://github.com/fbiego/chronos-esp32) (only with `PHONE_MODE 1`) | MIT |

## Online services

The apps use free public servers run by other people. They are meant for light, personal use and can change or stop at any time.

| Service | Used for | Note |
|---|---|---|
| [OpenStreetMap](https://www.openstreetmap.org/copyright) tiles and vector tiles | Map on the phone, streets on the display | © OpenStreetMap contributors, ODbL. See the [tile usage policy](https://operations.osmfoundation.org/policies/tiles/) |
| [Valhalla](https://valhalla.github.io/valhalla/) hosted by [FOSSGIS](https://www.fossgis.de/) | Routes (Android) and speed limits | Fair use |
| [Photon](https://photon.komoot.io/) by komoot | Address search (Android) | Fair use |
| Apple Maps | Search and routes (iPhone) | Apple's terms |
| iTunes Search | Album art, when the phone cannot supply it | Apple's terms |
| Google Maps links | Reading the position out of a place shared from Google Maps | Google's terms |

**If you publish your own version**, change the `User-Agent` text so that these services can tell your app from this one. It is in `Router.java` (Android), and in `Streets.swift` and `SharedLink.swift` (iPhone).

MotoNav is a personal project. It is not affiliated with any of the companies or projects named here.
