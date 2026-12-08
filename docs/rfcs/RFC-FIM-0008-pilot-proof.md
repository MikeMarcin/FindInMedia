---
id: "RFC-FIM-0008"
title: "Manually labeled branching-footage pilot and qualification gates"
status: "Proposed"
metadata: {"milestone_plan": {"id": "chess-video-pilot", "path": "docs/rfcs/plans/chess-video-pilot/milestone-plan.json"}}
---

# Prove the chess video pilot on real footage

## Problem and grounded current behavior

Neither this pack nor the live caption product establishes board-extraction accuracy. A still-image recognizer's examples, a video chapter name or a correct transcript cannot prove that a sideline position was observed at a useful time. The [research notes](amendments/chess-video-pilot-a01/sources/EVIDENCE.md) identify prior art and free reuse candidates, while distinguishing claims from measured pilot evidence.

The two supplied Alex Banzea links are candidate corpus references. Their pages could not be retrieved reliably during authoring; chapter names and times supplied in the mandate remain unverified. No frame extraction, watching, branch annotation, licensing determination or model execution occurred in this authoring task.

## Goals and boundaries

Prove a small free/local loop: query an original position, find retained observed video occurrences, inspect why they match and open useful context. Start with two or three accessible selected videos/segments totaling no more than 30 analyzed minutes; include both Caro-Kann and Jobava London plus branching behavior actually present in the labeled selections. Alex is the first validation source, not a hardcoded product limit.

Separate synthetic contract tests from manually labeled real footage. A synthetic branch graph proves bookkeeping; it does not prove detection of real sideline footage. Source bytes and authorized private labels stay in a disposable local corpus. Share minimal references and original test specifications. No whole-channel benchmark, full engine workflow or paid course is required.

## Proposed behavior and interfaces

The [validation protocol](amendments/chess-video-pilot-a01/validation/PROTOCOL.md) is normative. It defines a frozen development/holdout split, manual label record, matching rule, metric denominators, sampling audit and proposed precision/coverage/timestamp/resource gates. The [corpus plan](amendments/chess-video-pilot-a01/validation/corpus-plan.json) contains only unverified candidates and required phenomena; it is not a dataset. The [fixture specification](amendments/chess-video-pilot-a01/validation/FIXTURES.md) explains original synthetic cases and later real cases.

### Corpus and ground truth

Select contiguous excerpts by manual viewing before seeing extractor output. Do not cherry-pick only easy states or chapters. Include at least 120 eligible stable board dwells, with at least 40 held out, and at least 12 held-out branch/reset/backtrack/jump boundaries. Label actual observed placement, orientation, onset/end intervals and available hidden state. Unknown fields remain unknown. Include overlay, no-board and animation examples. At least two geometry/orientation/crop configurations must be represented; source-preserving local transforms can test the second configuration but must be reported separately from real unseen-layout evidence.

Freeze content hashes, offsets, split, labels and annotation version. Two labeling passes are required, with the second blind to extractor predictions. A second human is preferred when available, but the smallest pilot permits one careful annotator performing a blind repeat after a gap; record that limitation. Resolve discrepancies by direct source inspection. Do not ask the owner to approve invented labels: actual manual board ground truth is an implementation obligation.

If the 30-minute envelope lacks the required branch phenomena or counts, the corpus is insufficient. Revise segment selection within the envelope, or record a proposed bounded expansion before evaluating. Do not reduce denominators or substitute transcript-derived boards to make a gate pass. Lack of access to Alex leaves Alex validation pending even if an original fixture can be implemented.

### Testable targets, without performance claims

The proposed goals prefer reliable jumps over dense false matches: placement precision at least 95% with a reported 95% Wilson lower bound at least 90%, dwell recall at least 90%, temporal coverage at least 90%, onset timestamp error P95 at most 750 ms and maximum at most 2 seconds. Held-out branch-boundary recall is at least 90% within 2 seconds, with false boundaries at most 10% of predicted boundaries. No automatic exact legal-state hit may have an incorrect or invented hidden field in the labeled/synthetic query set.

These are pilot acceptance targets, not reported results or a claim of future whole-channel performance. Small-sample intervals and per-slice results must be reported. A precision gate cannot be claimed if the minimum prediction/label count is absent. Hard state-key tests must pass even if most real footage only supports placement. Low-confidence abstention is valid behavior and contributes to missed coverage; it is not removed from the denominator.

Measure decoder/inference/DB cost separately on the actual test hardware. The hard envelope and soft speed goals are specified in the extraction contract and protocol. A failed speed target requires a recorded tradeoff before declaring the pilot accepted; exceeding a hard resource ceiling must stop the run safely. The source timeline, not frame number divided by nominal FPS, controls timestamp scoring.

### Proof and handoff

Run deterministic synthetic match/branch/correction fixtures through the real importer/query, then frozen extraction and UI tests. Inject cancellation, a decoder crash, disk exhaustion, schema mismatch and stale result completion. Record command/tool versions, artifact hashes, configuration, hardware, source/label IDs and raw counted outcomes. Keep failed gates and misses in the report; never overwrite them with an aggregate claim. Evaluate automatic results before applying holdout corrections, and report corrected usefulness separately.

The pilot ends with a bounded usable integration, a reproducible validation report, declared supported layouts and unknown-state rates. A channel or opening becomes part of the measured envelope only after corresponding footage is labeled and evaluated. Dutch/Hikaru and long-term generalization remain later work. The [future handoff](amendments/chess-video-pilot-a01/IMPLEMENTATION_PROMPT.md) specifies milestone ordering and entrypoints without executing them now.

## Significant alternatives

- Labeling only random frames is cheap but biases toward long dwells and misses resets. Combine complete dwell/transition labeling with a seeded dense sampling audit.
- Testing the same snippets used for templates/calibration overstates generalization. Freeze a contiguous held-out excerpt and do not train or tune against it.
- One combined accuracy number hides missing boards and timing errors. Separate precision, dwell recall, temporal coverage, timestamp error, branch handling and state certainty.
- Requiring a large labeled channel corpus would delay the first decision. The small sample provides a scoped feasibility result with explicit uncertainty, not a product-wide claim.

## Acceptance

### AC09

A content/offset-hashed real Alex corpus obtained through bounded public YouTube intake or local files and manual labels satisfy the protocol's count, phenomenon and split requirements. The corpus manifest records video/playlist/channel selection and membership snapshot, acquisition/access evidence, supported cache use and unresolved source/label limitations; original fixtures remain explicitly synthetic.

### AC10

Original fixture expectations are exercised through public query/import/review entrypoints; the labeled corpus and sampling audit are frozen before tuning, with calibration/holdout separation, reproducible annotation discrepancy handling and no transcript substitute for board labels.

### AC11

The untouched holdout meets every precision, dwell/temporal coverage, timestamp, branch and hidden-state gate in the protocol. The report includes numerators, denominators, Wilson interval, unknown/abstention rates and per-slice failures. Insufficient counts or failed gates remain visible and block the corresponding acceptance.

### AC12

Measured hardware/tool-specific resource, speed, query and cancellation results satisfy the stated envelope, with reproducible fault evidence, core-only and development regression checks and no silent unlimited crawl/cache/process behavior.

### AC13

A scoped closeout records exact implementation/config/label identities, all gate dispositions, supported layouts/source envelope and remaining limitations. A real position-to-video study workflow is demonstrated without claiming every hit teaches a mistake or broader channel coverage.

## Work and implementation handoff

[Corpus/integration](../issues/60-done/FIM-0009-corpus-integration.md), [extraction](../issues/50-blocked/FIM-0011-extraction.md) and [study/qualification](../issues/10-backlog/FIM-0012-study-qualification.md) own the proof work. [Pilot closeout](../issues/10-backlog/FIM-0014-pilot-closeout.md) covers this RFC in full. See the [canonical plan](plans/chess-video-pilot/milestone-plan.json), [generated view](../MILESTONES.md) and [future entrypoint](amendments/chess-video-pilot-a01/IMPLEMENTATION_PROMPT.md).

## Native study engineering projection, 2026-10-09

The independent fixture-backed native study implementation is recorded in the
[chess pilot closeout](chess-video-pilot-closeout.md). It does not accept M2, the
full study/qualification milestone or either RFC. Real foreground interaction,
independent calibration/holdout qualification and the disclosed low-coverage
limitations remain pending. FIM-0012/FIM-0013/FIM-0014 retain their broader gates.
