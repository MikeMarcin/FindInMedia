# Source, reuse and evidence notes

Verified online on 3 October 2026, unless explicitly marked unverified. All technical comparisons below use primary project/official sources. Default-branch links are mutable; later adoption must pin a commit/version and hash each executable/model/template artifact. Code licenses do not automatically establish video, model weight or training asset rights. No dependencies were downloaded/installed/executed for this authoring pack.

## Prior art

[Chessvision.ai's official introduction](https://chessvision.ai/docs/intro/) advertises position/concept search over more than 30,000 YouTube videos with synchronized/timestamped viewing. Its [subscription page](https://chessvision.ai/docs/subscription-plans/) lists free first few position-search results and membership access to all available results. This establishes existing product intent, not full Alex channel coverage, sideline handling, public APIs or a free local implementation. Prior research supplied with this mandate observed a Banzea result; that result was not re-tested here. No proprietary implementation or corpus is being cloned, queried for bulk data or adopted.

## Free local reuse candidates

| Candidate and primary source | License evidence | Proposed use and verified limitation |
|---|---|---|
| [OpenCV](https://github.com/opencv/opencv), [4.x LICENSE](https://github.com/opencv/opencv/blob/4.x/LICENSE) | Apache-2.0 in inspected 4.x license; recheck selected version/modules | Local crop/grid/template/image primitives; recognition template source rights are separate. No dependency or model selected now |
| [linrock/chessboard-recognizer](https://github.com/linrock/chessboard-recognizer), [LICENSE](https://github.com/linrock/chessboard-recognizer/blob/master/LICENSE) | MIT, copyright Linmiao Xu | TensorFlow 2 CNN digital/diagram recognizer with per-square diagnostics and a downloadable model referenced by README; useful candidate behind an adapter. README examples include arrows, but are not a video benchmark. Remote model/training assets' license and exact hash remain unverified; do not adopt them automatically |
| [georg-wolflein/chesscog](https://github.com/georg-wolflein/chesscog), [LICENSE](https://github.com/georg-wolflein/chesscog/blob/master/LICENSE) | MIT, copyright Georg Wölflein | Photo-oriented localization/occupancy/piece pipeline, separate model downloads and custom-set tuning described. Its 3D-render/photo domain is different from digital video boards; no Banzea/layout accuracy inferred. Separate asset rights need checking |
| [Disservin/chess-library](https://github.com/Disservin/chess-library), [LICENSE](https://github.com/Disservin/chess-library/blob/master/LICENSE) | MIT | C++17 single-header orthodox rules/notation candidate compatible with a C++20 core; README describes FEN/PGN-oriented use. Qualify legality, SAN and literal EP normalization with fixtures; no library hash/key semantics assumed |
| [FFmpeg official license notes](https://ffmpeg.org/legal.html) | LGPL-2.1-or-later baseline; enabled optional GPL parts change the build's obligations | User-provided local decoder executable behind a bounded effect port. Record exact build/config/license. Do not distribute a binary or assume every build has the same license |
| [yt-dlp](https://github.com/yt-dlp/yt-dlp#license), [source LICENSE](https://github.com/yt-dlp/yt-dlp/blob/master/LICENSE) | Unlicense for main source; packaged executables/dependencies can have separate obligations | Already optional for captions in active product. A successful command is not permission to acquire videos; video acquisition is gated separately and not required for portable authoring |

Preserve applicable notices for any adopted code. A local subprocess is an architectural isolation choice, not a blanket waiver of licenses or content-access rules. Model/template licenses and weights remain an evidence prerequisite in M0/M2; if unresolved, use original templates/fixtures or leave that candidate unadopted. No sample performance percentages from these READMEs are acceptance evidence.

## Candidate Alex references: unverified metadata

| Source URL | Supplied candidate chapter hints | Authoring verification |
|---|---|---|
| [Alex candidate xanstVQfUY8](https://www.youtube.com/watch?v=xanstVQfUY8) | Exchange 1:48; Advance 22:15; Tartakower 37:40 | Page retrieval failed; title/channel/chapters, board layouts, branches and lawful local acquisition all remain to verify |
| [Mixed-opening candidate PEifKbMbYAI](https://www.youtube.com/watch?v=PEifKbMbYAI) | Jobava 0:00; Caro 11:01; Jobava sideline 22:04; Caro 33:04 | Page retrieval throttled; supplied chapter hints remain unverified and cannot stand in for observed sideline footage |

These hints guide manual selection only. Their full runtime may exceed the pilot; select bounded authorized excerpts. Initial validation must include actual manually labeled branching footage, not simply these chapter timestamps. A later source/creator correction updates the corpus manifest and its evidence before extraction.

## Acquisition and minimal retention

[YouTube's official terms, Permissions and Restrictions](https://www.youtube.com/t/terms) restrict download/reproduction and automated access except under the stated service authorization or permissions, and prohibit bypassing copying/access controls. Amendment A01 authorizes normal public YouTube intake through the existing tool boundary, including bounded video/playlist/channel discovery and selected acquisition. No owner-supplied local files or creator-permission paperwork is a blanket prerequisite. Record actual method/access results and stop on access denial without bypass. This is the owner's source-input requirement, not a new legal finding or a claim of successful acquisition. No membership-only course, paywall or DRM material is requested or supplied.

The downloadable pack holds original diagrams/specifications and source references only. Authorized private fixture pixels/labels can be retained later under an explicit local cache policy. Shared reports omit third-party video/audio/screenshots and large transcript reproductions unless separately permitted. No current authoring action establishes rights to someone else's footage.

## Evidence status

Observed now: live repository/code/workflow baseline, historical Library naming/stack excerpt, primary-source product/repo/license descriptions, and structural authoring checks. Proposed: sidecar schema/APIs, adapters, numeric thresholds/budgets, milestones and review behavior. Pending: actual acquired video bytes/access result, manual gold, chosen dependency/model asset pins, extraction, resource timings, native chess UI and acceptance evidence. These categories must remain explicit in later closeout.
