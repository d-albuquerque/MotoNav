# MotoNav for iPhone

Works out the route with Apple Maps and sends it to the board. iOS 17 or later. The interface is in Portuguese.

> [!WARNING]
> **This app has not been tested.** It has never run on a real iPhone, so expect problems. The Android app is the one used on the road.
>
> You can use your iPhone without this app: keep an old Android phone on the motorcycle and [control it from Safari](../README.md#use-it-with-an-iphone).

## Get the app

GitHub builds it on a Mac, so you do not need one.

1. Open the **Actions** tab, choose the latest **iOS** run and download **MotoNav-ios**. It contains `MotoNav.ipa`, not signed.
2. Install it with a sideloading tool that signs it with your Apple ID, such as [iloader](https://github.com/nab138/iloader). With a free Apple ID the app expires after 7 days.
3. On the iPhone turn on **Developer Mode** and trust your Apple ID in **VPN & Device Management**.

With a Mac, run `brew install xcodegen && xcodegen generate` in this folder and open `MotoNav.xcodeproj`.

## First use

1. In Settings > Bluetooth, if MotoNav is listed, choose **Forget This Device**. The iPhone remembers old versions of the board's services.
2. Open the app and accept Bluetooth, location and pairing.
3. Pick a destination and tap **Simular viagem** (simulate trip) to try it at home.

Set location to **Always** if you want to start routes from the board while the iPhone is locked.

## Choose a destination from Google Maps

Open the place, tap **Share**, copy the link and tap **Colar do Google Maps** (paste from Google Maps) in MotoNav. A Shortcut in the share sheet can do the same by opening `motonav://ir?u=` followed by the link.

## Differences from Android

- Calls, messages and music come from iOS itself, so they work without the app.
- iOS does not share album art or notification photos. The app looks the cover up in the iTunes catalogue and the photo in your contacts, so it has to be open, even in the background.
- There is no lean angle.
