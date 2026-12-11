#!/bin/bash
# Build one local, tool-only release into a new directory.
set -euo pipefail

repo="$(cd "$(dirname "$0")/.." && pwd -P)"
cd "$repo"
[[ $(uname -s) == Darwin ]] || { echo "macOS is required" >&2; exit 2; }
[[ $# -le 1 ]] || { echo "Usage: $0 [new-output-directory]" >&2; exit 2; }

if [[ -n $(git status --porcelain --untracked-files=no) ]]; then
    echo "Commit tracked source changes before packaging a release" >&2
    exit 2
fi
source_revision="$(git rev-parse HEAD)"
arch="$(uname -m)"
[[ "$arch" == arm64 ]] || { echo "The pinned ONNX Runtime requires Apple silicon" >&2; exit 2; }
cmake --preset release -B build/installer -DCMAKE_OSX_ARCHITECTURES="$arch" \
    -DCMAKE_OSX_DEPLOYMENT_TARGET=14.4 -DCMAKE_INSTALL_BINDIR=bin \
    -DFIM_DEPLOY_QT=OFF -DFIM_PINNED_MAC_QT=ON -DFIM_BUILD_CHESS_VISION=ON
version="$(sed -n 's/^CMAKE_PROJECT_VERSION:STATIC=//p' build/installer/CMakeCache.txt)"
[[ "$version" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || { echo "Invalid CMake version" >&2; exit 2; }
name="FindInMedia-${version}-${arch}"
output="${1:-build/dist/$name}"
mkdir -p "$(dirname "$output")"
output="$(cd "$(dirname "$output")" && pwd -P)/$(basename "$output")"
if [[ -e "$output" || -L "$output" ]]; then
    echo "Choose a new output directory: $output" >&2
    exit 2
fi
scratch="$(mktemp -d "$(dirname "$output")/.fim-release.XXXXXXXX")"
trap 'rm -rf -- "$scratch"' EXIT
stage="$scratch/payload"
dist="$scratch/dist"
mkdir -p "$stage" "$dist"

identity="${FIM_CODESIGN_IDENTITY:--}"
if [[ -n "${FIM_NOTARIZE_HOOK:-}" && ( "$identity" == "-" || "$FIM_NOTARIZE_HOOK" != /* || ! -x "$FIM_NOTARIZE_HOOK" ) ]]; then
    echo "A notarization hook requires an absolute executable path and explicit signing identity" >&2
    exit 2
fi

cmake --build build/installer
cmake --install build/installer --prefix "$scratch/install" --strip

sdk_config="$(sed -n 's|^Qt6_DIR:[^=]*=||p' build/installer/CMakeCache.txt)"
qt="$(cd "$sdk_config/../../.." && pwd -P)"
(cd "$qt" && shasum -a 256 -c "$repo/cmake/MacReleaseQt.sha256")

# Finder copies only the app. Keep both executables, libraries and notices inside.
app="$stage/findinmedia.app"
mv "$scratch/install/findinmedia.app" "$app"
contents="$app/Contents"
resources="$contents/Resources"
mkdir -p "$resources"
cli="$contents/MacOS/fim"
mv "$scratch/install/bin/fim" "$cli"
install_name_tool -add_rpath '@executable_path/../Frameworks' "$cli"
printf '[Paths]\nPlugins = PlugIns\n' > "$resources/qt.conf"
cp LICENSE THIRD_PARTY_NOTICES.md "$resources/"
onnx_lib="$(sed -n 's|^FIM_ONNXRUNTIME_LIBRARY:[^=]*=||p' build/installer/CMakeCache.txt)"
onnx="$(cd "$(dirname "$onnx_lib")/.." && pwd -P)"
(cd "$onnx" && shasum -a 256 -c "$repo/cmake/MacReleaseOnnx.sha256")
cmp "$onnx/lib/libonnxruntime.dylib" "$contents/Frameworks/libonnxruntime.1.dylib"
cp "$onnx/ThirdPartyNotices.txt" "$resources/notices/ONNXRuntime-ThirdPartyNotices.txt"

sign=(/usr/bin/codesign --force --sign "$identity")
if [[ "$identity" != "-" ]]; then
    sign+=(--timestamp)
fi
image_sign=("${sign[@]}")
if [[ "$identity" != "-" ]]; then
    sign+=(--options runtime)
fi

# Install only the verified runtime files. Headers, build metadata, test
# tools, and unrelated Qt plugins stay in the SDK.
for framework in QtCore QtDBus QtGui QtWidgets; do
    from="$qt/lib/$framework.framework/Versions/A"
    into="$contents/Frameworks/$framework.framework"
    mkdir -p "$into/Versions/A/Resources"
    cp "$from/$framework" "$into/Versions/A/$framework"
    cp "$from/Resources/"{Info.plist,PrivacyInfo.xcprivacy} "$into/Versions/A/Resources/"
    ln -s A "$into/Versions/Current"
    ln -s "Versions/Current/$framework" "$into/$framework"
    ln -s "Versions/Current/Resources" "$into/Resources"
    "${sign[@]}" "$into"
done
for plugin in platforms/libqcocoa.dylib platforms/libqoffscreen.dylib styles/libqmacstyle.dylib imageformats/libqjpeg.dylib; do
    into="$contents/PlugIns/$plugin"
    mkdir -p "$(dirname "$into")"
    cp "$qt/plugins/$plugin" "$into"
    install_name_tool -rpath '@loader_path/../../lib' '@loader_path/../../Frameworks' "$into"
    "${sign[@]}" "$into"
done
"${sign[@]}" "$contents/Frameworks/libonnxruntime.1.dylib"
"${sign[@]}" "$cli"
"${sign[@]}" "$app"

audit=(python3 "$repo/scripts/audit_release_bundle.py" --source "$repo")
"${audit[@]}" "$stage"
image="$dist/$name.dmg"
ln -s /Applications "$stage/Applications"
hdiutil create -quiet -ov -fs HFS+ -format UDZO -volname FindInMedia -srcfolder "$stage" "$image"
unlink "$stage/Applications"
"${image_sign[@]}" "$image"
if [[ -n "${FIM_NOTARIZE_HOOK:-}" ]]; then
    "$FIM_NOTARIZE_HOOK" "$image"
fi
"${audit[@]}" "$stage" --image "$image" --write-manifest "$dist/release-manifest.json" \
    --expect-source-revision "$source_revision"
(cd "$dist" && shasum -a 256 "$name.dmg" release-manifest.json > SHA256SUMS.txt)
mv "$app" "$dist/"
mv "$dist" "$output"
printf 'Release: %s\n' "$output"
