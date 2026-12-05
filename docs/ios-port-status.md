# iPhone and iPad port status

This work starts from `fayep/ZeldaWWHDRecomp` branch `apple-devices-setup`, commit
`c59415fdc3df3549ae76600639d327dc44c26bbe` (the setup PR includes the runtime-port PR). The public fork
preserves the upstream source, MPL-2.0 license, and notices. The Apple device work remains experimental.

## Existing implementation audit

| Area | Source evidence | Status and limits |
|---|---|---|
| UIKit and Metal host | `runtime/src/gfx/host_tvos.mm`, `metal_main.mm`, `display.mm` | Shared UIKit host is compiled for tvOS and iOS. A `CAMetalLayer` follows view bounds and native display scale; device drawable dimensions are not hardcoded. Minimum deployment target is iOS/iPadOS 17.0 and the bundle requires ARM64. |
| Touch and text | `host_tvos.mm` | iPhone/iPad touch reaches the game's GamePad screen and the in-game settings/text overlay; the system keyboard is used for text. There is no Android-style virtual stick/button overlay or touch-layout editor in this host. |
| Controllers | `GameController.framework`, `runtime/src/gfx/input.mm`, `ipados/Info.plist.in` | Extended gamepads are declared and routed through Apple's framework. The source handles the host platform's controller events; Xbox, PlayStation, Nintendo, and MFi hardware were not individually validated in this work. |
| Saves and settings | `host_tvos.mm`, `docs/apple-device-installer.md` | iOS/iPadOS defaults to local `Application Support`; save-copy migration is present. CloudKit and iCloud Drive are opt-in at build time and need entitlements. |
| Thermal management | `host_tvos.mm` | Uses `ProcessInfo.thermalState` and eases graphics load at high thermal states. Existing periodic memory/thermal diagnostics are documented for tvOS; an iOS device-specific memory ceiling is not assumed. |
| Shaders and mods | `tools/installer/apple_device.py`, `tvos/bundle_mods.py` | Local build prepares a Metal shader library and can compile enabled code mods into the app. Runtime loading of unsigned executable modules is not part of the design. |
| Display settings | `runtime/src/gfx/display.mm`, UIKit layer in `host_tvos.mm` | Existing aspect, resolution scale, interpolation and graphics options are reused. Dynamic layer sizing and `UIScreen.maximumFramesPerSecond` reporting are present; per-device performance settings still need real-device measurement. |

## Texture capability path

`runtime/src/gfx/formats.mm` asks the current `MTLDevice` for `supportsBCTextureCompression` (available on the
declared iOS 17 minimum). Capable GPUs retain BC1–BC5 texture formats. When BC sampling is unavailable,
`FormatInfo` marks source blocks for decode. With `WWHD_ETCPAK` enabled, BC1–BC3 are decoded and re-encoded to
ETC2/EAC RGBA blocks; BC4 and BC5 are decoded to R8 and RG8 (signed formats use the corresponding signed pixel
formats). `metal_surfaces.mm` performs the fallback during upload. The target's tvOS/iOS configuration builds
etcpak, while other platform builds keep their existing behavior.

The source now logs the selected BC path when the texture formats are initialized; the Metal device name is also
logged at renderer startup. This is a source diagnostic, not a GPU test: fallback selection and decoded image
results have not been exercised on an iOS device or simulator as part of this mission. The app also logs periodic
process footprint, remaining process memory, and thermal state through the existing host monitor.

## Hardware and compatibility

The project sets an OS minimum of 17.0 and requires ARM64; it does not gate on a model name or screen resolution.
UIKit sizes the Metal drawable from the active view and screen scale. The oldest *practical* device cannot yet be
claimed from source inspection: the game has a large fixed guest-memory map and high graphics/memory demands, and
the iOS per-process memory budget varies by device and OS. Keep the app's runtime diagnostics and settings
adaptive; do not turn the current test devices into a model allowlist.

Upstream PR #590 reports gameplay tests on an Apple TV 4K (A15), an iPhone and an iPad Pro. The setup branch's
`tvos/README.md` reports Apple TV 4K A15 and iPad Pro 11-inch (2nd generation, A12Z) measurements. These are
upstream-reported results, not validation by this fork. No physical iPhone/iPad gameplay test, controller matrix,
thermal run, or oldest-device test was performed for this mission.

## Game-free build and private inputs

`tools/recomp/stubgen.py` creates placeholder guest symbols. The existing `tvos/build_test_package.sh` compiles
Mac, tvOS and iOS runtimes against those placeholders, then `tools/release/package.py --apple-build` packages the
runtime objects and link recipes. The new `apple-ios.yml` workflow runs this on GitHub's Apple Silicon `xcode-27`
runner, applies the repository's release guard, and uploads the game-free Mac setup package containing the iOS
runtime SDK. That package can be used on a Mac with a local dump to avoid rebuilding the placeholder runtime. No
game input, extracted assets, game-derived shader cache, or completed IPA is uploaded by the workflow.
The workflow and artifact guard passed on commit `639e8a8f` (run [47496172960](https://github.com/LawrenceBanes/ZeldaWWHDRecomp/actions/runs/47496172960)).

For a private local build, supported primary inputs are a user-provided USA, European or Japanese version 0
Wind Waker HD disc/eShop dump, as `.wud`, `.wux`, `.wua`, Cemu archive, or extracted game folder, subject to the
documented key requirements for encrypted disc images. The accepted title IDs are USA `00050000-10143500`,
Europe `00050000-10143600`, Japan `00050000-10143400`; updates are not the supported base input. See
[`docs/builds.md`](builds.md) and [`tools/installer/README.md`](../tools/installer/README.md). Game files remain
local; the public CI workflow does not receive them.

The Linux cross-compilation path was exercised against the private USA v0 translation. LLVM 23 compiled all 78
translated C files plus the generated import and function-table files into ARM64 iOS Mach-O objects; the object
set defined all 39,713 translated functions. A private static archive was produced, and LLD emitted both a
dynamic-library probe and a dummy-entry executable probe. These probes establish object-format and linker
feasibility, not a usable game binary: the freestanding compile used local declaration shims rather than Apple
SDK headers, and the link probes still had 475 unresolved runtime/system symbols. No IPA was produced.

The game-free Xcode 27 job builds the runtime objects and records per-platform link recipes, but it does not
export Apple's SDK or system framework stubs. Apple's Xcode/SDK terms restrict SDK use to Apple-branded
computers, so the public runner's SDK is not copied into the artifact for Linux linking. A Linux final link still
needs a properly available iOS SDK/sysroot, framework stubs, compatible runtime libraries and bundle/signing
tools; cctools-port and LLD alone do not supply those inputs. The exported iOS recipe was run on Linux with all
405 CI runtime objects/libraries and the private translated archive. LLD stopped with `framework not found`
for Metal, QuartzCore, UIKit, Foundation and the other Apple frameworks, then `library not found` for
`-lcompression` and `-lSystem`, followed by unresolved system symbols including `objc_msgSend`, `tanf` and
`atanf`. The existing Xcode-based installer path is available, but no game-specific app was linked through it
for this private input. A complete non-Mac final-link and IPA route remains unresolved; no IPA was produced.

An unsigned IPA archiver is provided at `tools/installer/package_ipa.py`. It validates the bundle's ARM64 Mach-O,
minimum OS metadata and ZIP integrity, and prints a SHA-256. The source-only CI does not call it on a game-bearing
app. Free-account SideStore/AltStore installation remains experimental until a personal signing/install cycle is
tested on a real device.
