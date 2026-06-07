#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
APP_NAME="FindInMedia"
PROFILE="debug"

if [[ "${1:-}" == "--release" ]]; then
    PROFILE="release"
fi

BUNDLE_DIR="$ROOT_DIR/target/$PROFILE/$APP_NAME.app"
EXECUTABLE_PATH="$ROOT_DIR/target/$PROFILE/$APP_NAME"
INFO_PLIST="$ROOT_DIR/apps/desktop/macos/Info.plist"
ICON_PATH="$ROOT_DIR/apps/desktop/assets/FindInMedia.icns"

if [[ "$PROFILE" == "release" ]]; then
    cargo build -p findinmedia-desktop --release
else
    cargo build -p findinmedia-desktop
fi

if [[ ! -x "$EXECUTABLE_PATH" ]]; then
    echo "Expected executable does not exist: $EXECUTABLE_PATH" >&2
    exit 1
fi

rm -rf "$BUNDLE_DIR"
mkdir -p "$BUNDLE_DIR/Contents/MacOS" "$BUNDLE_DIR/Contents/Resources"

cp "$EXECUTABLE_PATH" "$BUNDLE_DIR/Contents/MacOS/$APP_NAME"
chmod 755 "$BUNDLE_DIR/Contents/MacOS/$APP_NAME"
cp "$INFO_PLIST" "$BUNDLE_DIR/Contents/Info.plist"
cp "$ICON_PATH" "$BUNDLE_DIR/Contents/Resources/FindInMedia.icns"
printf "APPL????" > "$BUNDLE_DIR/Contents/PkgInfo"

if command -v codesign >/dev/null 2>&1; then
    codesign --force --deep --sign - "$BUNDLE_DIR" >/dev/null
fi

echo "Built $BUNDLE_DIR"
