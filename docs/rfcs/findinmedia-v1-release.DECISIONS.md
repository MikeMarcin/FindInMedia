# FindInMedia v1 release: owner decisions

Recorded 2026-12-09 from the owner's chat reply: "you have my permissions i accept and MIT". The reply authorizes the remaining milestones of the live plan and accepts the pack's recommendations. Pushing and publishing are still not authorized.

| Decision | Answer | Affects |
| --- | --- | --- |
| First-party license | **MIT** (root `LICENSE`) | RFC-FIM-0022, FIM-0035 |
| Qt licensing | Qt 6.8.3 under LGPLv3, dynamically linked, notices retained | RFC-FIM-0022 |
| Native inference backend | **ONNX Runtime C++** (MIT), SHA-256 pinned, plus a minimal permissive resize helper | RFC-FIM-0019, FIM-0028 |
| Bundled recognizer | SHA-256-verified synthetic-SVG `square-cnn` ONNX with a provenance manifest | RFC-FIM-0019 |
| Local ASR | Optional MIT `whisper.cpp` adapter outside `src/core`. Weights are never bundled: the user supplies a path or starts a download that is checked by SHA-256 | RFC-FIM-0021 |
| v1.0 platforms | macOS `.dmg` and Homebrew first. Linux and Windows are documented source builds | RFC-FIM-0022 |
| macOS signing | Unsigned or ad-hoc `.dmg` by default, with an optional Developer ID signing and notarization hook used when credentials are supplied | RFC-FIM-0022 |

Settled earlier and unchanged: tool-only distribution, no GPL code dependencies, and the architecture and coding standard of RFC-FIM-0018.
