#!/bin/bash
# Builds selected game-free Apple runtimes against placeholder guest code. The default is only the
# production iOS module-host app. Pass --macos, --tvos and/or --ios-runtime to build those targets
# independently; --module-host adds the default target to an optional selection.
#
#   tvos/build_test_package.sh [out dir] [--module-host] [--macos] [--tvos] [--ios-runtime]
#
# When all three setup-kit targets are selected, also emits the existing Mac setup package with
# tvOS/iOS link recipes. Game inputs are never read or packaged by this script.
# Needs Xcode, the selected Apple platforms, CMake, Ninja and Python 3.
set -eu
cd "$(dirname "$0")/.."
OUT="build/apple-test"
if [ "$#" -gt 0 ] && [[ "$1" != --* ]]; then OUT="$1"; shift; fi
BUILD_MODULE_HOST=0
BUILD_MACOS=0
BUILD_TVOS=0
BUILD_IOS_RUNTIME=0
TARGET_SELECTED=0
MODE=all
while [ "$#" -gt 0 ]; do
  case "$1" in
    --module-host) BUILD_MODULE_HOST=1; TARGET_SELECTED=1 ;;
    --configure-module-host) BUILD_MODULE_HOST=1; TARGET_SELECTED=1; MODE=configure-host ;;
    --compile-module-host) BUILD_MODULE_HOST=1; TARGET_SELECTED=1; MODE=compile-host ;;
    --link-module-host) BUILD_MODULE_HOST=1; TARGET_SELECTED=1; MODE=link-host ;;
    --macos) BUILD_MACOS=1; TARGET_SELECTED=1 ;;
    --tvos) BUILD_TVOS=1; TARGET_SELECTED=1 ;;
    --ios-runtime) BUILD_IOS_RUNTIME=1; TARGET_SELECTED=1 ;;
    -h|--help)
      sed -n '1,13p' "$0"
      exit 0
      ;;
    *) echo "unknown target option: $1" >&2; exit 2 ;;
  esac
  shift
done
if [ "$TARGET_SELECTED" -eq 0 ]; then BUILD_MODULE_HOST=1; fi
# the latest release's number, so the mod catalogue's version checks pass
LATEST="$(git tag --list 'v[0-9]*' --sort=-v:refname | head -1)"
BASE_VERSION="${LATEST#v}"
# actions/checkout's default shallow clone has no tags. Keep package.py from
# receiving a leading-dash version (which argparse reads as another option).
if [ -z "$BASE_VERSION" ]; then BASE_VERSION="0.0.0"; fi
VERSION="${WWHD_VERSION:-${BASE_VERSION}-apple-test}"
PACKAGE_SETUP_KIT=0
if [ "$BUILD_MACOS" -eq 1 ] && [ "$BUILD_TVOS" -eq 1 ] && [ "$BUILD_IOS_RUNTIME" -eq 1 ]; then
  PACKAGE_SETUP_KIT=1
fi
if [ "$PACKAGE_SETUP_KIT" -eq 1 ] && [ -e "$OUT/dist" ]; then
  echo "$OUT/dist already exists: move it away or pass another folder" >&2
  exit 1
fi
mkdir -p "$OUT"
OUT="$(cd "$OUT" && pwd)"
if [ "$MODE" = all ] || [ "$MODE" = configure-host ]; then
  python3 tools/recomp/stubgen.py "$OUT/gen-stub"
fi
COMMON=(-G Ninja -DCMAKE_BUILD_TYPE=Release -DWWHD_VERSION="$VERSION" -DWWHD_RENDERER=METAL
        -DGEN_DIR="$OUT/gen-stub" -DWWHD_BUNDLED_DEPS=ON -DWWHD_BUNDLED_ZSTD=ON)
if [ -n "${WWHD_HORIZON_BRIDGE_LIB:-}" ]; then
  COMMON+=(-DWWHD_HORIZON_BRIDGE_LIB="$WWHD_HORIZON_BRIDGE_LIB"
           -DWWHD_HORIZON_SOURCE_DIR="${WWHD_HORIZON_SOURCE_DIR:?set WWHD_HORIZON_SOURCE_DIR with the bridge archive}")
  if [ -n "${WWHD_HORIZON_NATIVE_LIBRARIES:-}" ]; then
    COMMON+=(-DWWHD_HORIZON_NATIVE_LIBRARIES="$WWHD_HORIZON_NATIVE_LIBRARIES")
  fi
fi
if command -v ccache > /dev/null; then
  COMMON+=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache)
fi
if [ "$BUILD_MACOS" -eq 1 ]; then
  cmake -S . -B "$OUT/mac" "${COMMON[@]}" -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0 -DWWHD_SETUP_GUI=ON
  cmake --build "$OUT/mac"
fi
if [ "$BUILD_TVOS" -eq 1 ]; then
  cmake -S . -B "$OUT/tvos" "${COMMON[@]}" -DCMAKE_SYSTEM_NAME=tvOS -DCMAKE_OSX_SYSROOT=appletvos \
    -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=17.0
  cmake --build "$OUT/tvos" --target wwhd
fi
if [ "$BUILD_IOS_RUNTIME" -eq 1 ]; then
  cmake -S . -B "$OUT/ios" "${COMMON[@]}" -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos \
    -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=17.0
  cmake --build "$OUT/ios" --target wwhd
fi
if [ "$BUILD_MODULE_HOST" -eq 1 ]; then
  # Compile the production Guest.framework host path with game-free stubgen metadata. This binary
  # requires a privately packaged Guest.framework to launch.
  if [ "$MODE" = all ] || [ "$MODE" = configure-host ]; then
    cmake -S . -B "$OUT/ios-module-host" "${COMMON[@]}" -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos \
      -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=17.0 -DWWHD_GAME_MODULE_HOST=ON
  fi
  if [ "$MODE" = all ] || [ "$MODE" = compile-host ]; then
    BUILD_DIR="$OUT/ios-module-host"
    OBJECT_TARGETS="$BUILD_DIR/wwhd-object-targets.txt"
    ninja -C "$BUILD_DIR" -t graph wwhd | sed -nE 's/.*label="([^"]+\.o)".*/\1/p' > "$OBJECT_TARGETS"
    if [ ! -s "$OBJECT_TARGETS" ]; then echo "no iOS module-host object targets found in $BUILD_DIR" >&2; exit 1; fi
    echo "Compiling $(wc -l < "$OBJECT_TARGETS" | tr -d ' ') iOS module-host object targets"
    xargs -n 64 ninja -C "$BUILD_DIR" -v < "$OBJECT_TARGETS"
    ccache --show-stats 2>/dev/null || true
  fi
  if [ "$MODE" = all ] || [ "$MODE" = link-host ]; then
    echo "Linking the iOS module-host app from compiled objects"
    ninja -C "$OUT/ios-module-host" -v wwhd
    HOST_APP="$(find "$OUT/ios-module-host" -maxdepth 3 -type d -name 'WindWakerHD.app' -print -quit)"
    if [ -z "$HOST_APP" ]; then echo "iOS module-host app bundle was not produced" >&2; exit 1; fi
    mkdir -p "$OUT/module-host-app"
    rm -rf "$OUT/module-host-app/WindWakerHD.app"
    cp -R "$HOST_APP" "$OUT/module-host-app/WindWakerHD.app"
  fi
fi
if [ "$PACKAGE_SETUP_KIT" -eq 1 ]; then
  python3 tools/release/package.py --build "$OUT/mac" --platform macos-arm64 --version "$VERSION" --out "$OUT/dist" \
    --toolchain xcode-clt --setup-gui "$OUT/mac/wwhd-setup" --apple-build "$OUT/tvos" --apple-build "$OUT/ios" \
    --no-rando --no-zip
  echo
  echo "Release folder: $OUT/dist/WindWakerHD-$VERSION-macos-arm64"
fi
echo "Built Apple targets: module-host=$BUILD_MODULE_HOST macos=$BUILD_MACOS tvos=$BUILD_TVOS ios-runtime=$BUILD_IOS_RUNTIME"
