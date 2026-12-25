# Firmware

Arduino sketch for the JC3636W518 board (ESP32-S3, round 360 × 360 touch display).

## What you need

| | Version used |
|---|---|
| ESP32 core by Espressif | 3.3.10. Core 3.1.3 fails to compile `mic.cpp` |
| lvgl | 8.4.0. Version 9 does not work |
| ESP32_Display_Panel | 0.1.4 |
| ESP32_IO_Expander | 0.0.2 |
| NimBLE-Arduino | 2.5.1 |
| TinyGPSPlus | 1.1.0 |

Install them from the Boards Manager and the Library Manager in the Arduino IDE. When it offers to install dependencies in newer versions, decline and pick the versions above.

## Set up

1. Copy `lv_conf.h` to your Arduino `libraries` folder, next to the `lvgl` folder and not inside it.
2. In `MotoGPS`, copy `config.example.h` to `config.h`. The defaults work as they are. Git ignores `config.h` because it can hold a Wi-Fi password.
3. Open `MotoGPS/MotoGPS.ino` and choose these options in the **Tools** menu:

| Option | Value |
|---|---|
| Board | ESP32S3 Dev Module |
| USB CDC On Boot | Enabled |
| Flash Size | 16MB |
| Partition Scheme | Huge APP (3MB No OTA/1MB SPIFFS) |
| PSRAM | OPI PSRAM |

4. Connect the board by USB and upload. If the board is not found, hold BOOT while you plug it in.

With `arduino-cli`:

```bash
arduino-cli compile --upload -p /dev/ttyACM0 \
  --fqbn esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=16M,PartitionScheme=huge_app,PSRAM=opi \
  firmware/MotoGPS
```

## Settings worth knowing

They are all in `config.h`, with comments.

| Setting | What it does |
|---|---|
| `LCD_INIT_MODE` | Panel start-up table. Try 0 or 2 if the picture shakes, is doubled or mirrored |
| `DISPLAY_ROTATE`, `DISPLAY_ROTATE_180` | Turn the picture to suit your mount |
| `SHOW_MESSAGE_TEXT` | 0 shows who wrote, without the message |
| `LIMIT_MARGIN` | km/h over the limit before the warning |
| `MAP_STREETS` | 0 draws only the route |
| `MIC_ON` | 0 turns the microphone off |
| `USE_GPS` | 1 adds compass and speedometer screens, with an external GPS module |

## External GPS (optional)

The board has no GPS and gets its position from the phone. You can still wire a UART GPS module to connector CN2 (GPIO 39 and 38). Set `USE_GPS 1`, the pins and `GPS_BAUD` in `config.h`. If the screens say "GPS sem dados" (no data), swap the two wires or try another speed. This option compiles but has not been tested with a real module.

## Files

| File | Role |
|---|---|
| `ancs_nav.cpp` | Bluetooth: both apps, plus iPhone notifications and music |
| `route_nav.cpp`, `phone_packets.cpp` | Decode the [packets](../docs/PROTOCOL.md) |
| `ui.cpp`, `ui_map.cpp`, `idle_anim.cpp` | Screens, map and idle animation |
| `cover.cpp`, `jpeg_rom.cpp` | Album art and contact photos |
| `mic.cpp` | Engine sound level for the idle animation |
| `scr_st77916.h`, `pincfg.h` | Display driver and pins, from the board manufacturer's demo |

The code comments are in Portuguese.
