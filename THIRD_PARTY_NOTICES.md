# FindInMedia runtime notices

FindInMedia and the bundled square classifier use the [MIT license](LICENSE).
The app keeps these files under Contents/Resources. See
dependency provenance in notices/DEPENDENCIES.md for the Qt source archive,
SQLite, fmt and build tools. The matching repository copy of those notices
is under third_party/notices.

The macOS installer uses dynamically linked Qt 6.8.3 under LGPLv3.
The matching licenses, attributions and GPL text referenced by LGPLv3 are in
notices/qtbase-6.8.3. You may replace the shared Qt libraries with compatible
versions and debug those changes. Re-sign the modified app locally before use.

The arm64 ONNX Runtime 1.32.0 library includes Microsoft's MIT license and
third-party notices in notices/ONNXRuntime-LICENSE and
notices/ONNXRuntime-ThirdPartyNotices.txt. The model file and provenance
in models/square-cnn-v1.json describe the synthetic training data, individual
piece sets, authors, licenses and checksums. No video, captions, personal
index, transcription weights or external command-line tools are included.

Quill 13.1.0 and its bundled fmt headers are MIT licensed. See third_party/notices/QUILL-LICENSE.txt.
