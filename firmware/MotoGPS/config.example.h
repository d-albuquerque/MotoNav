// MotoNav settings.
//
// Copy this file to "config.h" (same folder) and edit the copy.
// config.h is in .gitignore because it can hold your Wi-Fi password: never commit it.
#pragma once

// ---------------------------------------------------------------- Phone
// 2 = MotoNav apps (Android and iPhone) and iPhone notifications   <- use this one
// 1 = the third-party "Chronos" app for Android (needs the ChronosESP32 library)
// 0 = Bluetooth off
#define PHONE_MODE 2
#define BLE_DEVICE_NAME "MotoNav" // keep it at 7 characters or less, or it does not fit in the advertisement
#define BLE_TX_POWER_DBM 3

#define SHOW_CALLS 1
#define SHOW_MESSAGES 1
#define SHOW_MESSAGE_TEXT 1 // 0 = show who wrote, but not the message
#define ALERT_SECONDS 8     // how long a message stays on the screen

// ---------------------------------------------------------------- Screen
#define SCREEN_BRIGHTNESS 100 // 0 to 100
#define DISPLAY_ROTATE 90     // 0, 90 or 270 degrees; touch follows. 90 suits the author's mount
#define DISPLAY_ROTATE_180 0  // 1 = turn everything another 180 degrees
#define TOUCH_MIRROR_X 0      // set to 1 if touches land on the wrong side
#define TOUCH_MIRROR_Y 0

// How the panel is started. If the picture shakes, is doubled or mirrored, try 0 or 2.
// 0 = library default, 1 = panel maker's table (works on the author's board), 2 = "V2.0" demo table
#define LCD_INIT_MODE 1

// ---------------------------------------------------------------- Colours
#define COLOR_ACCENT 0x5F9580
#define COLOR_ALERT 0xFF3B30
#define COLOR_DIM 0x606060
// Also available, see theme.h: COLOR_TEXT, COLOR_TEXT2, COLOR_BAR, COLOR_ROUTE

// ---------------------------------------------------------------- Map
#define MAP_STREETS 1  // 0 = draw only the route, without the streets around it
#define LIMIT_MARGIN 3 // km/h over the limit before the warning

// ---------------------------------------------------------------- Microphone
// Only moves the crosses on the idle screen. Nothing is recorded or sent.
#define MIC_ON 1

// ---------------------------------------------------------------- Album art over Wi-Fi (optional)
// Leave this at 0 with the MotoNav apps: they send the cover over Bluetooth.
// With 1, the board joins your hotspot and looks the cover up in the iTunes catalogue.
// Needs the JPEGDEC library. The HTTPS certificate is not checked in this mode.
#define COVER_ART 0
#define COVER_COUNTRY "PT"
#define COVER_JPEG_BIG_ENDIAN 1 // set to 0 if red and blue are swapped
#define WIFI_SSID ""
#define WIFI_PASS ""
#define WIFI_SSID2 ""
#define WIFI_PASS2 ""

// ---------------------------------------------------------------- External GPS module (optional)
// The board has no GPS: position comes from the phone. With a UART module on
// connector CN2, set USE_GPS to 1 to get the compass and speedometer screens.
#define USE_GPS 0
#define GPS_SIMULATE 0 // 1 = fake GPS, to try those screens at a desk
#define GPS_RX_PIN 39
#define GPS_TX_PIN 38
#define GPS_BAUD 9600
#define GPS_UBLOX_5HZ 0
#define MIN_SPEED_FOR_HEADING_KMH 6
#define SPEED_GAUGE_MAX 180
#define DEFAULT_DEST_LAT 38.7223 // compass target until you save one
#define DEFAULT_DEST_LON -9.1393
#define DEFAULT_DEST_NAME "Lisboa"
#define TZ_INFO "WET0WEST,M3.5.0/1,M10.5.0"

// ---------------------------------------------------------------- Other
#define BOOT_BTN_PIN 0
// 1 = debug messages on the serial monitor. They include notification text and song
// titles, and can stall the display while nothing reads the port.
#define LOG_SERIAL 0
