# Proposed layout, extraction and lifecycle contract

Normative companion to RFC-DRAFT-0001 and the [proof protocol](../validation/PROTOCOL.md). Numeric defaults are proposals to measure and enforce; none is an achieved performance claim.

## Small reusable adapters

The initial target is a digital two-dimensional 8×8 board in a video. Use a versioned layout configuration with normalized region/corners, board-track ID, source resolution constraints, square grid, coordinate-label region, notation region, orientation evidence and optional overlay masks. A creator/channel name is descriptive metadata only. Two simultaneous boards have separate tracks; process at most two tracks, and require the user/reviewer to select the intended track when ambiguous. New layouts are configuration/adapters, not a query/schema rewrite.

Adapter input: one authorized decoded frame with actual presentation timestamp/time base, resolution and a layout version. Adapter output: board/no-board/unsupported/ambiguous; track and crop; orientation candidates; 64 square candidates (piece/color/empty/unknown plus raw scores), quality/occlusion/animation flags, optional notation evidence and diagnostics. Maximum 3 candidates/square; unknown is always allowed. Return typed failures for tiny crops, perspective/out-of-scope physical boards, moving layout and decoder corruption. Keep square confidence and board confidence separate.

First evaluate a minimal calibrated OpenCV template baseline using original or permission-qualified piece templates for the selected digital style. Templates must include empty light/dark squares and 12 piece/color classes; do not harvest a paid board set. If that baseline cannot distinguish required pieces/overlays, evaluate the MIT `linrock/chessboard-recognizer` approach behind a local bounded adapter. Verify exact code/weight/training asset licenses and versions before loading any weights; do not assume repository MIT covers remote assets. `chesscog` is a MIT photo-oriented pipeline useful for modular comparison, not a validated video model. The [evidence notes](../sources/EVIDENCE.md) give sources and caveats. Learned reuse is an option, not a mandatory model training program.

Start with manual region/orientation calibration when available. An automatic region finder may propose a grid, but ambiguous grid/corners enter review. Minimum board crop 256×256 source pixels, at least 32 pixels/square. This proposed bound limits obvious undersampling; test it against the selected footage, and record unsupported smaller boards rather than upscaling and claiming more evidence. Display-coordinate labels and piece geometry can support orientation; a complete symmetric board may remain ambiguous without an anchor. Do not confuse the player at the bottom with side-to-move.

## Sampling and stable-board policy

1. Decode a coarse scout at 2 samples/second over every selected segment, using actual source PTS. Do not use only scene cuts or captions; silent short sidelines can matter.
2. A stable candidate needs at least three agreeing samples spanning at least 1,000 ms, with supported orientation/grid and no unresolved changed square. Compare per-square structure, not only whole-frame hashes; webcam/sidebar movement must not disturb the board track.
3. Around a detected change, ambiguity, layout move or a discontinuity, request a 10 samples/second refinement window from 2 seconds before to 2 seconds after the event, clamped to segment boundaries. Decode each unique timestamp once, merge overlapping windows and checkpoint deterministically.
4. Refine onset/end bounds from agreeing board samples. Retain the last contrary/unknown and first stable sample times, and report an uncertainty interval. Missing transitions remain gaps. Do not create precise timestamps from nominal FPS or interpolate hidden boards through an occlusion.
5. Collapse only contiguous identical stable placements in one track/episode with no contradictory/unknown gap. An unknown gap, reset or later return starts another occurrence, even with the same key. Adjacent repeated frames do not inflate occurrence count.

A 2 Hz scout cannot guarantee capture of every board shown for less than a second. The formal coverage envelope is stable dwells >=1 second; the dense audit measures shorter appearances separately and reports omissions. If the audit shows unacceptable missed eligible states, revise sampling on development data and freeze the new policy before holdout scoring. A higher rate does not remove the need for ground truth.

## Overlays, motion and legal corroboration

Detect animation/drag frames and inconsistent square candidates; do not index them as stable. Treat arrows, highlights and annotations as overlays, preserving affected-square quality/candidates. An overlay mask may expose a clean underlying template comparison, but cannot reconstruct a wholly hidden piece without independent evidence. Conflicting observed squares cause abstention/review. A stable highlight may remain across a valid board dwell and should not alone discard it.

Maintain transition relationships within supported episodes, using a free orthodox rules adapter qualified on the original fixtures. From a known anchor, a unique compatible legal move plus board agreement can propagate side-to-move/castling/EP state; legal propagation invalidates after a reset, unexplained jump, frame loss or correction conflict. A jump with many plausible sequences remains an observed node with unknown fields. Do not search arbitrary multi-ply paths to fill flags. Notation can corroborate an observed legal continuation only when temporally aligned and consistent with the board. Two independent-looking signals from the same classifier do not count as independent evidence.

A return to an earlier placement is a revisit, not necessarily an undo in the same game. If hidden state changed, keys differ or remain unknown. Start purpose as `unknown`; gameplay indicators or explicit demonstration context plus manual validation can supply `actual_game/demonstration`. Do not label a sideline merely because it differs from a downloaded PGN.

## Confidence and correction

Retain named raw scores, calibration ID and evidence quality. Before calibration, all automatic placements are review candidates. Choose an auto-publication threshold from the development split only, based on whole-board precision (not mean square accuracy); freeze it and compute held-out precision/coverage. Never translate the product of per-square softmax scores into a claimed board correctness probability. Report ambiguous orientation, missing fields and rejected windows even when a placement score is high.

An automatically eligible placement can still have unknown legal fields. Legal-state eligibility requires explicit independent field evidence and rules consistency. Manual correction can promote a placement/field with a reason and label reference. Reruns preserve corrections as constraints but mark an unsatisfied correction/conflicting new asset for review. Correcting an anchor reopens descendants until supported transitions are recomputed; do not preserve stale exact keys. Model selection/calibration and manual review efficacy are reported separately.

## Exact resource envelope

| Resource | Proposed default/hard bound | Rationale and action |
|---|---|---|
| Selected corpus | 2–3 videos/segments, total <=30 analyzed minutes, any one <=20 minutes | Enough for a scoped branching proof; reject larger jobs before decode |
| Input bytes | <=5 GiB summed referenced local assets; verify before starting | Prevent unexpected large local ingestion; byte identity stays available |
| Source frame | <=3840×2160 decoded pixels; reject unsupported larger input or explicitly select a verified smaller authorized asset | Bound decoder allocations before downscaling |
| Working frame | Downscale to width <=1280 only if board retains >=256 pixels; otherwise crop from bounded source first | Keep piece detail while avoiding full-resolution inference |
| Parallel effects | One active media job, one decoder process, one extractor process; <=2 configured CPU threads per process, no required GPU | Laptop-friendly starting cap; report actual total host/tool usage |
| Sample/projection count | <=20,000 unique sampled PTS; <=50,000 observations/occurrences | Stop safely at cap; incomplete coverage is visible |
| Frame queue | <=4 frames in memory with backpressure | Prevent decode outrunning inference |
| Memory | <=2 GiB measured peak total app+decoder+extractor RSS during pilot | Hard ceiling with monitored abort and retained checkpoint |
| Temporary bytes | <=1 GiB; no persisted full decoded-frame sequence | Check as files grow; abort before exhausting available space |
| Visual caches | <=128 MiB, <=2,000 crops, <=256 KiB each, only if permitted | Evict regenerable non-evidence previews; preserve correction refs and hashes |
| Sidecar bytes | <=256 MiB including journal/staging; require >=2 GiB free working disk | Reject/stop and retain last published generation; never erase lineage to pass |
| Diagnostics | <=1 MiB aggregate process output, <=4 KiB visible tail | Log overflow is a typed failure |
| Job wall limit | <=120 minutes cumulative including resume, excluding acquisition | Hard bound; progress reports analyzed duration and remaining budget |
| Hung effect | 15 seconds without decoder/extractor progress -> cancel; at most one transient retry | Avoid stuck tools; denial/corruption/config error gets no retry |
| Cancellation | Observe within 250 ms where cooperatively controllable; terminate/kill children and terminal result <=3 seconds | Measure wall time including subprocess shutdown; no zombie children |
| Query | <=2 seconds hard deadline, bounded page; soft P95 <=500 ms | Interactive study loop; timeouts never become empty-success pages |

Hard bounds are admission/runtime invariants. The soft indexing target is total decode+recognition+publication <=2× analyzed duration on recorded hardware. Failing the target is reported and requires a scoped acceptance amendment if it cannot be met; it is not a fabricated promise. Explicitly raising a hard cap changes the recorded job configuration and acceptance envelope; never auto-expand it after a timeout. This pack and its downloadable files have a separate <10 MB/artifact delivery bound.

## Job state and resume/error handling

States: `planned -> validating -> decoding/extracting -> staged -> publishing -> complete`. Terminal alternatives are `cancelled`, `failed` and `blocked`; a deliberate supported resume re-enters validation. Checkpoint every at most 5 source seconds or 50 samples, whichever comes first, recording source/segment/track PTS, budget consumption and fingerprints in one transaction. Keep checkpoints at safe decode boundaries; resume seeks back up to 2 seconds and deduplicates by run/track/PTS. Partial dwells are deterministically recomputed, not appended twice.

Resume revalidates permission/access, source hash/offset/time map, schema, extractor/model/config and correction watermark. Byte or configuration changes start a new run; source content replacement marks prior results stale rather than silently rebinding them. Capture total elapsed/sample/storage budget across resumes so repeated restarts cannot bypass limits. Failed acquisition has no partial source eligible for decode. Transient local I/O/decoder failure has at most one retry with bounded retained budget; access denial, unsupported format, source/config drift, disk limit and malformed labels do not retry automatically.

The application host serializes terminal completions with request generations and owns process cancellation. SQLite connections stay with the worker that created them. Presentation disposal/shutdown invalidates pending generations; no completion touches destroyed widgets. Opening a foreign/newer sidecar returns a protected error before any writes. A failed staging/publish transaction keeps the previous published query generation. A retry cannot double-publish or lose manual corrections. On cache loss, report unavailable preview and offer re-extraction only from a still-authorized source; query keys/links remain available.

Typed errors include `authorization_required`, `access_denied`, `unsupported_variant`, `unsupported_layout`, `insufficient_resolution`, `ambiguous_orientation`, `invalid_position`, `decoder_failure`, `source_changed`, `config_changed`, `future_schema`, `budget_exceeded`, `disk_full`, `cancelled`, `query_timeout`, `stale_cursor`, `correction_conflict` and `caption_binding_stale`. An unsupported layout still counts as uncovered selected footage in the qualification report.
