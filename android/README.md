# MotoNav for Android

Works out the route with OpenStreetMap data and sends navigation, calls, messages and music to the board. Android 8 or later. The interface is in Portuguese.

## Install

**From GitHub:** open the **Actions** tab, choose the latest **Android** run and download **MotoNav-android**. Copy `app-debug.apk` to the phone and open it. Each build is signed with a different debug key, so uninstall the previous one first.

**With Android Studio:** open this folder, turn on USB debugging on the phone and press **Run**.

## First use

1. If you already paired MotoNav in the Android settings, unpair it.
2. Open the app and accept the permissions and the pairing request.
3. Tap **Permitir chamadas, mensagens e música** (allow calls, messages and music) and turn MotoNav on. If Android says "restricted setting", go to Settings > Apps > MotoNav > ⋮ > **Allow restricted settings**.
4. Tap **Permitir que funcione com o ecrã desligado** (allow it to work with the screen off).
5. Pick a destination and tap **Simular** (simulate) to try it without riding.

A MotoNav notification stays while the app keeps the board up to date. Tap **Fechar** (close) on it to stop everything. If the phone still stops the app, see [dontkillmyapp.com](https://dontkillmyapp.com) for your brand.

## Permissions

| Permission | Why |
|---|---|
| Nearby devices (Bluetooth) | Talk to the board |
| Location | Follow the route. **Allow all the time** is only needed for the optional iPhone control page, so that it still works if the phone restarts |
| Notification access | Read calls, messages and the current song. They go to the board over Bluetooth and nowhere else |
| Phone calls | Answer and decline from the board |
| Notifications, battery | Keep the app running with the screen off |

## Choose a destination

- Search in the app, or save places as favourites.
- In Google Maps, open a place, tap **Share** and choose MotoNav. The route is MotoNav's own, not Google's.
- On the board, swipe to **Favoritos** and tap home or work.

## Lean angle

Past 40 degrees to either side, the angle shows on the board for 2 seconds. The phone must be fixed to the motorcycle and have a gyroscope. It is ready after about 10 seconds of riding and does not measure below 15 km/h. It is an estimate, with a few degrees of error. **Do not use it to judge how far the bike can lean.** To change the threshold, edit `LIMIT` in `LeanMeter.java`.

## Control it from an iPhone (optional)

For riders who leave an Android phone on the bike and carry an iPhone. The Android app serves a page that opens in Safari, where you pick the destination.

1. Turn on the iPhone hotspot and join it from the Android phone.
2. In the app tap **Controlar a partir do iPhone** > **Ativar** and choose **Allow all the time** for location.
3. On the board, swipe to the iPhone page and scan the QR code.

The page is off until you turn it on. A 6-digit code protects it, but it is **not encrypted**. Use it only on your own hotspot or home network.

## Limits

- It needs internet to work out a route, and does not know about traffic.
- Speed limits exist only where OpenStreetMap has them and can be out of date. The road sign always wins.
- Your destination, position and route go to the public routing servers listed in [THIRD_PARTY.md](../THIRD_PARTY.md).
