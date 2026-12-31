# Dependency provenance

| Component | Version | Primary source | Terms |
| --- | --- | --- | --- |
| SQLite | 3.53.4 | https://www.sqlite.org/2026/sqlite-amalgamation-3530400.zip | Public domain |
| CPM.cmake | 0.43.1 | https://github.com/cpm-cmake/CPM.cmake | MIT |
| {fmt} | 12.2.0 | https://github.com/fmtlib/fmt/releases/download/12.2.0/fmt-12.2.0.zip | MIT with optional object-form exception |
| macOS Qt Core/Gui/Widgets/Test SDK | 6.8.3 | https://download.qt.io/online/qtsdkrepository/mac_x64/desktop/qt6_683/qt6_683/qt.qt6.683.clang_64/6.8.3-0-202503201723qtbase-MacOS-MacOS_14-Clang-MacOS-MacOS_14-X86_64-ARM64.7z | Qt LGPL/GPL/commercial options; retained source licenses and attributions |

CPM verifies these SHA-256 pins:

- SQLite: `1e71ddf93849c6a6ecf58b827c0692073d2dd7ee40196158068f7b29f422e87d`
- CPM script: `1c40fc102ce9625d7de7eb14f541cab30cc3138dca627f0b0ec40293ce6c2934`
- {fmt} release archive: `a2f4a8d51178f954e4c339007f77edd76ba0cb2e36f87a48e5a5403d9be5878f`
- Official universal macOS Qt SDK: `c4dfc40f1be702eaa08e08cf87a749c44c55e5eb09e46a7933f18ab4b7ca7ac7`

SQLite was also checked against the official download page's SHA3-256
`628a44cfe82c66aed1ccbbe85a562d2e33ebe64b3288981ed76285612227934e`.
The official Qt SDK checksum was checked during acquisition. The matching Qtbase
source archive, https://download.qt.io/archive/qt/6.8/6.8.3/submodules/qtbase-everywhere-src-6.8.3.tar.xz,
was verified against the official SHA-256
`56001b905601bb9023d399f3ba780d7fa940f3e4861e496a7c490331f49e0b80`
before copying its license and attribution files into `qtbase-6.8.3/`.
These cover the full Qtbase source, including components outside the deployed
runtime closure.

The macOS SDK is isolated in CPM's cache. The qualified configuration uses
6.8.3 with public bounded row accessibility interfaces after native inspection
exposed Cocoa lifetime failures in generated table children. Other platforms
supply Qt through their toolchain; choosing another
toolchain requires matching notices and native qualification.

The installed macOS app contains Qt Core, Gui, Widgets and DBus frameworks plus
native platform/style/image plugins. Qt Test remains a development dependency.
The runtime is dynamically linked. Corresponding upstream source URLs are above;
the application source and build configuration are retained in this repository.
The local bundle is ad-hoc signed; it has no distribution identity or notarization.

yt-dlp and ffmpeg/ffplay are optional external tools and are not bundled.
Imports invoke yt-dlp directly with an argument list, no user configuration
and no playlist. Playback uses ffplay for seeking, or the default player with
a visible timestamp when ffplay is unavailable.

## Chess recognition on Apple silicon

The pinned [ONNX Runtime 1.32.0 arm64 SDK](https://github.com/microsoft/onnxruntime/releases/download/v1.32.0/onnxruntime-osx-arm64-1.32.0.tgz)
uses SHA-256 `8ddca23f532b9d4fbb279ba9b08dab6c0ac94fdc9aec2eb44a1db7049216c043`.
The installer retains its MIT license and third-party notices. Official builds
send usage reports to Microsoft by default. FindInMedia turns that off before it
starts the runtime. The MIT
square-cnn-v1.onnx model has SHA-256
`d5845b65db2d0592a516acd8394d09e9e5c1028bed30537866c22f764e7be5e7`.
The adjacent JSON records the synthetic training provenance and art licenses.

Quill 13.1.0 and its bundled fmt headers are MIT licensed. See QUILL-LICENSE.txt.
