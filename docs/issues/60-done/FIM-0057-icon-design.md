---
schema: "implement-rfc.card.v1"
id: "FIM-0057"
title: "Use an editable waveform SVG for application icons"
status: "Done"
rfcs: []
depends_on: []
metadata: {"criterion_coverage":["AC01","AC02"]}
acceptance: [{"criterion":"AC01","outcome":"pass","revision":"4fdf18d75cdbf9ef2c0405c82e0f7baa4efd6031","evidence":{"kind":"observation","detail":"Redrew the ring and waveform as editable SVG paths and gradients. The icon recipe reproduced the bundled ICNS, runtime PNG and six Windows frames. The Windows resource compiled with Zig rc."}},{"criterion":"AC02","outcome":"pass","revision":"4fdf18d75cdbf9ef2c0405c82e0f7baa4efd6031","evidence":{"kind":"observation","detail":"The dev bundle contained the generated ICNS. All 28 native Mac checks passed at 1x and 2x. CTest passed 39 tests and skipped chess_extraction_cli without the optional OpenCV runtime. The core and architecture gates reported zero violations."}}]
---

# Use an editable waveform SVG for application icons

- AC01. Reconstruct the luminous ring and audio bars as vector geometry. Derive the platform assets from that source and keep existing bundle and runtime paths.
- AC02. Verify repeatable exports, icon dimensions and small Mac rendering at both display scales.
