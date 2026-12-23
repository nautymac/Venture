# Venture on a PICO headset (unofficial fork)

The public `venture-psp` branch is an unofficial PICO fork of [Venture](https://github.com/Villagers654/Venture) 0.3.0. Please report issues with this build to the fork.

Upstream Venture runs Meta Quest games on a PC and shows them in a PC VR headset. This branch adds a second way: the Venture Android app runs the games inside the headset itself, with no PC and no streaming.

## What is different from upstream

- **Games run from their unchanged APKs.** The app loads a game into its own process. It does not modify, re-sign or repackage the game.
- **Sign-in happens inside the app.** The PICO browser cannot hand the result back to an app, so Venture shows the Meta sign-in page itself.
- **PICO corrections.** Layer colours of Vulkan games, video that showed upside down, frames the runtime rejected, passthrough, eyes drawn parallel with the full field of view, and an image leak that ended Photon after a minute and a half.
- **Free hands.** The hand ray and the pinch follow PICO's own signals (XR_EXT_hand_interaction), the ones its menus use. Venture works them out from the finger joints only when those signals are missing. CHZZK XR defaults to hand pointing. Open your thumb and index finger, pinch to press the trigger, then move your hand while pinching to drag. Photon uses hand pointing.
  Gaze aiming is under Controls > Play without controllers. If you have never changed this setting, Eyes and hands already looks selected, but CHZZK still uses hand pointing, so selecting it again changes nothing. Select Hands, then Eyes and hands.
- **Permissions.** Venture asks for a game's permissions in its own window before the game enters VR. The system's permission dialog cannot appear in VR, so if a game asks there, Venture answers with the current state without a dialog. Quest-only permissions that PICO does not define are reported as granted.
- **Joy-Con.** After pairing with the headset, press a button or move a stick to use the two halves as separate Touch controllers. Grip follows the palm and aim follows the index finger. ZL/ZR operate the triggers and L/R operate the grips. The gyroscopes bridge gaps in direction tracking for up to 0.4 seconds. Position tracking requires the headset cameras to see your hands. Disconnect both halves or restart the game to return to free hands.
- **Other gamepads.** A single pad such as an Xbox controller supplies both controllers' buttons. Aim uses gaze or head direction depending on settings. See Eyes and gamepad under Controls for button mappings.

## Tested

### 0.3.0-pico.2

On PICO Space Pro (B3110, PICO OS 6.3.1), Photon and CHZZK XR were played by hand on a debug build with the same hand code as 0.3.0-pico.2. The logs show that both apps received PICO's own hand ray and pinch. The wearer found hand control clearly easier than in the previous build. In the logs, PICO's pinch reached 1.0 as the fingers closed and fell to 0.5–0.6 as the hand opened. The earlier fingertip-gap calculation sometimes missed a pinch or kept an open hand pinched. Selection, dragging and scrolling were not measured separately. Angry Birds VR and Joy-Con input were not retested on this build.

### 0.3.0-pico.1

On PICO Space Pro (B3110, PICO OS 6.3.1), all three apps reached focus and submitted projection frames on a debug build with the same executable code as 0.3.0-pico.1. These per-eye sizes reflect the test headset and each app's own rendering. CHZZK used its original setting. For the other two apps, Venture requested 1.5 times the recommended width and height. These settings are local to the test device.

| App | First projection in this build | Earlier device tests |
|---|---|---|
| Photon | 3552x3552 | Video playback and gamepad or Joy-Con input worked on an earlier PICO build. |
| Angry Birds VR | 3840x3552 | Played using hand tracking on an earlier PICO build. |
| CHZZK XR | 3630x3360 | Before the palm correction, a worn session logged both index directions and right trigger presses and releases. |

That build's palm correction still needs a worn test for aim, selection, dragging and scrolling. Photon playback and Angry Birds VR hand gameplay have yet to be retested on this build. Theater Elsewhere also displayed content and accepted gamepad input on an earlier PICO build. A game that asks for a permission while in VR has not been tried on this build.

## Known problems

- Photon crashed in the graphics driver on wake while the headset was unworn. This also occurred with the earlier installation.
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
