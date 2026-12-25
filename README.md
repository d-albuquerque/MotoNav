<div align="center">

# MotoNav

**A small round display for your motorcycle that shows navigation, music and calls, while the phone stays in your pocket.**

<img src="docs/images/on-the-bike.jpg" alt="MotoNav mounted on a motorcycle handlebar, showing the next turn" width="800">

[Features](#features) · [Use it with an iPhone](#use-it-with-an-iphone) · [How it works](#how-it-works) · [Build your own](#build-your-own) · [Limitations](#limitations) · [Video (57 s)](docs/media/demo.mp4)

</div>

## The idea

MotoNav keeps the phone away and puts only the essentials on a 1.85-inch round screen: the next turn, the road ahead and who is calling.

The display is an ESP32-S3 board. The phone does the heavy work (GPS, routes, notifications) and sends it over Bluetooth, so the board needs no SIM card, no account and no subscription.

<div align="center">
<img src="docs/media/navigation.gif" alt="Navigation through a roundabout, with streets, speed and speed limit" width="360">
<img src="docs/media/idle.gif" alt="Start-up light sweep, then crosses that move with the engine sound around the clock" width="360">
</div>

## Features

| | |
|:---:|---|
| <img src="docs/media/navigation.gif" width="200" alt="Navigation screen"> | **Navigation.** Next manoeuvre, distance, street name, arrival time, the route and the streets around you. The speed turns red when you go over the limit. |
| <img src="docs/media/favourites.gif" width="200" alt="Favourites screen"> | **Favourites.** Tap home or work on the display and the phone starts the route. The buttons are large enough for gloves. |
| <img src="docs/media/music.gif" width="200" alt="Music screen"> | **Music.** Album art fills the screen, with play, skip and volume. It works with Spotify and other players. |
| <img src="docs/media/message.gif" width="200" alt="Message screen"> | **Messages.** Who wrote and what, with their photo when the phone has it. |
| <img src="docs/media/call.gif" width="200" alt="Incoming call screen"> | **Calls.** Answer or decline from the handlebar. |
| <img src="docs/media/lean.gif" width="200" alt="Lean angle screen"> | **Lean angle** (Android). Shows for 2 seconds when you pass 40 degrees. |
| <img src="docs/media/idle.gif" width="200" alt="Idle screen"> | **Idle screen.** With no route you get the clock, and a field of crosses that moves with the sound of the engine. The microphone only drives this animation. Nothing is recorded or sent. |

<sub>These animations come from the real display code (v1.5, unchanged in v1.6), run on a PC with made-up data.</sub>

### On the motorcycle

<img src="docs/media/on-the-board.gif" alt="Swiping between screens and starting a route on the real display" width="360">

An early version, filmed on the real display. The colours have changed since. The [57-second video](docs/media/demo.mp4) goes through every screen.

> [!WARNING]
> **The iPhone app has not been tested.** It has never run on a real iPhone, so expect problems. The Android app is the one used on the road.
>
> **Have an iPhone?** Keep an old Android phone on the motorcycle and [control it from Safari](#use-it-with-an-iphone).

## Use it with an iPhone

You do not need the iPhone app. Leave an old Android phone (Android 8 or later) on the motorcycle: it runs MotoNav, follows the route and talks to the display. On the iPhone you open a page in Safari, with nothing to install, and choose where to go.

<div align="center">
<img src="docs/images/iphone-page.png" alt="The control page: destination search with home, work and recent places, and the trip in progress with a stop button" width="620">
<br><sub>The page with made-up data. The interface is in Portuguese.</sub>
</div>

```mermaid
flowchart LR
    iphone[iPhone<br>Safari page] -->|your hotspot| android[Old Android on the bike<br>GPS, route, MotoNav app]
    android -->|Bluetooth LE| display[MotoNav display]
```

- **From the page** you can search for a place, paste a Google Maps or Apple Maps link, start home, work or a favourite, and end the route.
- **The internet** comes from the iPhone hotspot, so the Android phone needs no SIM card.
- **Calls, messages and music** on the display are those of the Android phone, not of the iPhone.
- **To open it**, scan the QR code that the display shows.

Set it up once with [these steps](android/README.md#control-it-from-an-iphone-optional). The page has a 6-digit code but no encryption, so use it only on your own hotspot or home network.

## How it works

```mermaid
flowchart LR
    maps[Map and routing services] -->|internet| phone
    subgraph phone [Phone]
        app[MotoNav app<br>GPS, route, speed limits]
        notif[Calls, messages, music]
    end
    phone -->|Bluetooth LE| board[ESP32-S3<br>round touch display]
    board -->|taps: favourites, calls, music| phone
```

- **The phone** works out the route and follows your position. Once per second it sends the state of the trip: next turn, distance, speed and position along the route.
- **The board** draws the map itself from the route line and the nearby streets, so motion stays smooth between updates.
- **The link** is a small binary protocol, described in [docs/PROTOCOL.md](docs/PROTOCOL.md).

| | Android | iPhone |
|---|---|---|
| Routes | OpenStreetMap data (Valhalla) | Apple Maps |
| Calls, messages, music | Through the app | Straight from iOS |
| Speed limits and nearby streets | Yes | Yes |
| Share a place from Google Maps | Yes | Copy and paste the link |
| Lean angle | Yes | No |
| Status | In use on the road | **Not tested** |

## Build your own

**You need**

- A **JC3636W518** board: ESP32-S3, 1.85-inch round 360 × 360 touch display, 16 MB flash, 8 MB PSRAM. The pins and the display driver are specific to this board.
- 5 V over USB on the motorcycle, and a mount. The board is not waterproof.
- An Android 8+ phone. An old one is enough, and an iPhone can [control it](#use-it-with-an-iphone). The untested iPhone app needs iOS 17+.

**1. Load the firmware.** Install the libraries listed in [firmware/README.md](firmware/README.md), then:

```bash
cp firmware/MotoGPS/config.example.h firmware/MotoGPS/config.h
```

Open `firmware/MotoGPS/MotoGPS.ino` in the Arduino IDE, choose the board options from that guide and upload.

**2. Install the app.** Follow the guide for [Android](android/README.md) or [iPhone](ios/README.md). GitHub Actions builds both, so you can download them from the **Actions** tab.

**3. Pair.** Open the app near the board and accept the pairing request. Pick a destination and tap **Simular** (simulate) to try it on your desk.

## Repository

| Folder | Contents |
|---|---|
| [`firmware/`](firmware) | Arduino sketch for the board |
| [`android/`](android) | Android app, in Java, with no third-party libraries |
| [`ios/`](ios) | iPhone app, in SwiftUI (not tested) |
| [`docs/`](docs) | Protocol, photos and animations |

The interface and the code comments are in Portuguese.

## Limitations

- The iPhone app has not been tested on a real iPhone.
- Speed limits and streets come from OpenStreetMap. They can be missing or out of date.
- The Android app does not know about traffic.
- Working out a route needs internet. The apps rely on free public servers with no guarantee of service.
- The board connects to one phone at a time.
- The lean angle is an estimate, with a few degrees of error.

## Privacy and security

- There is no MotoNav account or server, and no analytics.
- Your position, destination and route go to the map and routing services in [THIRD_PARTY.md](THIRD_PARTY.md). The iPhone app also sends the artist and title to Apple to find album art.
- **Pairing has no PIN.** While no phone is connected, someone nearby could pair with the board and show false information on it. Keep this in mind if you leave it powered.
- The optional page that controls the Android app from an iPhone uses a 6-digit code but no encryption. Use it only on your own hotspot or home network. It is off by default.
- With `COVER_ART 1`, an option for boards used without the apps, the firmware downloads album art without checking the server certificate. It is off by default.
- Messages appear on a screen that others can see. Set `SHOW_MESSAGE_TEXT` to 0 to show only the sender.

## Safety

This is a hobby project, not a certified instrument. Set your route before you ride, keep your eyes on the road and follow the signs, not the screen. You are responsible for how you mount and use it.

## Credits

Most of the code was written by [Claude](https://claude.com), Anthropic's AI model.

## License

[MIT](LICENSE) for the code written for this project. Two display driver files come from the board manufacturer's demo and are not covered. See [THIRD_PARTY.md](THIRD_PARTY.md).

Map data © [OpenStreetMap](https://www.openstreetmap.org/copyright) contributors.
