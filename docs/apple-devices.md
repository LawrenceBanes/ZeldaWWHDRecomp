# Trying the Apple TV, iPhone and iPad build (team testing)

This is experimental and not part of any release. Setup can build the game for your own Apple TV, iPhone or iPad
from your game and install it there. To try it, build a test release folder from this branch, then run setup from
that folder. The app is made on your Mac from your game, so it is for your own devices only: don't share it.

## What you need

- A Mac with Apple silicon, with your game dump.
- **Xcode 26 or newer**, with the tvOS and iOS platforms (Xcode > Settings > Components; also the Simulator for
  your device, which draws the app's icon), CMake, Ninja and Python 3.
- Xcode signed in to the Apple account used for signing. Paid team provisioning is needed by the built-in
  **install on device** flow; an unsigned iOS IPA can instead be signed through a personal sideloading workflow
  (see below).
- The device **paired with the Mac** (Xcode > Window > Devices and Simulators). An Apple TV pairs over the network
  (Settings > Remotes and Devices > Remote App and Devices on the TV). An iPhone or iPad pairs with a cable and
  needs Developer Mode.
- An ARM64 Apple TV running tvOS 17 or newer, or an ARM64 iPhone/iPad running iOS/iPadOS 17 or newer. These are
  source/API requirements, not a promise that every device has enough memory or GPU performance; no model allowlist
  is enforced. Existing upstream measurements are in [tvos/README.md](../tvos/README.md).

## 1. Build the test release folder

```sh
tvos/build_test_package.sh            # into build/apple-test; or pass another folder
```

This builds the Mac runtime and the tvOS and iOS runtimes against placeholder guest code (no game is needed for
this step), then packages them into a release folder. It prints the folder's path at the end.

## 2. Set up the Mac game from that folder

In the release folder, start `Wind Waker HD` and point setup at your game, as for any release. Start the game
once, play for a bit, and switch on the code mods you want on the device. The device's shader library is made from
the shaders this Mac's game has already seen, so a game that has been played gives a much smoother start.

## 3. Build and install on the device

**In the setup window:** hold Shift while starting Wind Waker HD (or start it with `--setup`), then choose
**Apple TV, iPhone or iPad...**. The page checks Xcode, signing, the game and your mods. Choose the kind of
device, **Build the app** (a few minutes), choose the device, then **Install on the device**.

**In Terminal**, from the release folder:

```sh
python3 tools/installer/setup.py --apple-status                    # what's ready, as JSON
python3 tools/installer/setup.py --apple-device tv                 # build and install on the Apple TV
python3 tools/installer/setup.py --apple-device iphone --apple-device-id "My iPad"
python3 tools/installer/setup.py --apple-device tv --apple-no-install   # build only
python3 tools/installer/setup.py --apple-device tv --apple-install-only # install the app built last
```

Setup won't install while the game is open on the device: save and quit it there first. Saves and settings on the
device are kept when you install a new build.

## Your app identifiers and iCloud saves

The apps are `<prefix>.tv` and `<prefix>.ipad` (default prefix `org.wwhdrecomp`). Use your own: on the setup page
open **App identifiers**, or pass `--apple-bundle-prefix com.example.wwhd`. Setup remembers it.

To switch devices with one save, enter an iCloud container name of your own on the setup page (or
`--apple-icloud-container iCloud.com.example.wwhd`). The build has Xcode register the App IDs, the container and
your devices in your team, so there is nothing to set up by hand.

- **Apple TV:** the save goes through CloudKit (an Apple TV app gets no iCloud Drive).
- **iPhone and iPad:** the save lives in iCloud Drive's "Wind Waker HD" folder and also goes through CloudKit. The
  Mac's game has only the folder (Settings > Saves > Save folder:
  `~/Library/Mobile Documents/iCloud~com~example~wwhd/Documents/Wind Waker HD`) and the Apple TV only CloudKit, so
  an iPhone or iPad is what carries a save between them. Only the game's own save files (`cking*.sav`) are
  synced: iCloud Drive's conflict copies ("cking 2.sav") are left alone.
- **At start** the game compares its save with iCloud's. The side that changed since this device last synced is
  used. If both changed, you're asked which to keep, and the other goes to save-backups (the newest 10 are kept).
  A "Checking your save in iCloud..." message shows while it looks.
- **The Mac and the Apple TV** meet through an iPhone or iPad start in between, or the setup page's Saves buttons.
  After a copy through iCloud Drive, check in the Files app that it has finished syncing before you play.

Changing the prefix installs a new app next to the old one: the old app and its save stay until you delete it.
The setup page's Saves section takes the save and settings from it ("Take the save and settings from ...").

## Saves

The setup page's Saves section (or `--apple-save backup|to-device|from-device`) copies the save between this Mac
and the device's app, and backs the device up. Whatever a copy replaces is backed up on the Mac first, in the
install's `data/apple/backups`. The game must be closed on the device.

Without iCloud, back up the Apple TV now and then: tvOS keeps an app's files in a folder it may empty when the
TV runs short of space, and the save lives there.

## Mods

The code mods switched on in the Mac's game are built into the app. A mod that has never run on the Mac gets its
place in memory when the build briefly starts the Mac's game. Mods on the device that aren't in the new app are
switched off when you install, and the setup page warns you first.

## Known limits

- Shaders the Mac's game hasn't met are compiled on the device when they first appear (a stutter).
- The Apple TV's iCloud save is new: tell us how it goes.
- Provisioning profiles expire after a year: build and install again then.

## Personal signing and sideloading (experimental)

The local build can be archived as an unsigned IPA for SideStore, AltStore, or another personal signing tool. This
does not require a paid Apple Developer membership, jailbreak, or JIT. You still need a Mac with Xcode to compile
the iOS runtime, Metal shaders, and the app from your local game installation. The IPA contains your game and is
private; never upload it to Actions, issue trackers, or public releases.

From the setup release folder on that Mac:

```sh
python3 tools/installer/setup.py --apple-device iphone --apple-no-install --apple-unsigned --apple-icloud-container ""
python3 tools/installer/package_ipa.py \
  --app "<setup data directory>/apple/ios/WindWakerHD.app" \
  --output "$HOME/Documents/WindWakerHD-unsigned.ipa"
```

The app folder is under setup's `data/apple/ios/` directory; use the actual `data` path printed by setup if its
location differs. Import the IPA into your chosen sideloading app and sign/install it there. This route is
experimental: this project has not yet verified SideStore or AltStore installation or background refresh with this
app. Apple's [Personal Team limits](https://developer.apple.com/help/account/basics/about-your-developer-account/)
include 10 App IDs and 3 registered devices (each expire after 7 days), at most 3 installed apps per device, and
7-day provisioning profiles; the app must be refreshed/reinstalled after profile expiry. SideStore documents the
same three-app limit for free accounts in its [FAQ](https://docs.sidestore.io/docs/faq.html). CloudKit/iCloud
entitlements are off by default; saves remain local in the app's Application Support directory. The iOS app bundle
itself stays read-only and currently carries the game files inside `game/`; Files-based game asset import is not
implemented.

Please report what you find, with the device, the setup log and what you did. How it works:
[apple-device-installer.md](apple-device-installer.md).
