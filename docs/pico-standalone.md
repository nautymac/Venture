# Venture on a PICO headset (unofficial fork)

This branch (`pico-standalone`) is an unofficial fork of [Venture](https://github.com/Villagers654/Venture), based on 0.3.0-rc.7. It is not made or supported by the Venture project. Please do not report problems with it to the upstream project.

Upstream Venture runs Meta Quest games on a PC and shows them in a PC VR headset. This branch adds a second way: the Venture Android app runs the games inside the headset itself, with no PC and no streaming.

## What is different from upstream

- **Games run from their unchanged APKs.** The app loads a game into its own process. It does not modify, re-sign or repackage the game.
- **Sign-in happens inside the app.** The PICO browser cannot hand the result back to an app, so Venture shows the Meta sign-in page itself.
- **PICO corrections.** Layer colours of Vulkan games, video that showed upside down, frames the runtime rejected, passthrough, eyes drawn parallel with the full field of view, and an image leak that ended Photon after a minute and a half.
- **Play without controllers.** The Controls screen has "Play without controllers": Off, Hands, or Eyes and hands. Games that understand hands keep their own hands.
- **A gamepad as the Touch controllers.** A connected gamepad (an Xbox pad, a pair of Joy-Con) acts as both controllers, which point where you look. The buttons are listed in the Controls screen as "Eyes and gamepad".
- **On a PC too.** The same gamepad mode ("A gamepad plays as" in Controls) and the parallel eyes option ("Eyes" in Settings) exist in the PC build of this branch. No PC binaries are published from this fork; build them from source.

## Tested

On a PICO Space Pro (PICO OS 6.3.1), by one person:

| Game | Result |
|---|---|
| Photon | Video plays. Controlled with a gamepad or Joy-Con. |
| Angry Birds VR | Playable with hands. |
| Theater Elsewhere | Shows. Controlled with a gamepad. |

Nothing else has been tried. Other headsets have not been tried.

## Known problems

- Eye and hand control is hard to use. A gamepad is the comfortable way for now.
- A game sometimes crashes when it is resumed a second time.
- Apps that need Widevine DRM do not play their video. This fork does not work around DRM.
- 64-bit ARM only.

## Install

1. Turn on developer mode and USB debugging on the headset.
2. If another Venture APK is installed (upstream's, or one signed with a different key), uninstall it first. Its sign-in and settings are lost.
3. `adb install -r Venture-PICO-<version>-arm64.apk`
4. Open Venture in the headset, sign in with your own Meta account, and download a game you own.

The published APK is signed with a development key, not a store key.

## Build

The Android APK comes from the CMake preset `windows-android-arm64` (or `linux-android-arm64`): configure it, then build; the APK is written to the build folder's `apk` directory. `-DVENTURE_ANDROID_DEBUGGABLE=ON` builds a development APK that adb can attach to; releases leave it off.

## Rules of this fork

Only games you bought, on your own account. No DRM circumvention, and no modified copies of other companies' apps.
