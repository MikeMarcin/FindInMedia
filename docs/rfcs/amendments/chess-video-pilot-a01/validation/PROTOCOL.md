# Proposed pilot validation protocol

Normative companion to RFC-DRAFT-0002. **No dataset, labels, extraction results or timings have been produced during authoring.** The later implementing engineer must fill evidence from real entrypoints and source inspection. Numeric values below are proposed gates, not measured capabilities.

## 1. Admit and freeze a lawful corpus

Begin with the links in [corpus-plan.json](corpus-plan.json), verifying title, creator, availability and chapters by permitted manual viewing. The listed chapters are user-supplied candidate metadata, unverified here. Resolve the owner-selected video, playlist or channel through bounded public YouTube intake, then select and acquire only the pilot excerpts, or use local assets. Separate creator-permission paperwork and owner-supplied local bytes are not blanket admission gates. Record the actual acquisition/access result and cache policy; failed or denied access remains blocked without bypass. Hash bytes and verify source time mapping before decode. Original fixtures cannot certify Alex proof.

Select 2–3 contiguous videos/segments with <=30 analyzed minutes total, any one <=20 minutes. Include Caro-Kann and Jobava London and actual footage with at least one sideline excursion, return/backtrack and reset/jump. Selection can use the supplied mixed-opening reference, but must be based on observed footage. Label at least 120 stable dwells across the corpus. Hold out at least 40 stable dwells in a contiguous excerpt from a different segment (preferably another recording), plus at least 12 actual branch/reset/backtrack/jump boundaries. Include at least 12 overlay/animation/orientation/layout-challenge dwells across the corpus and at least 20 manually labeled no-board/animation windows. These slices can overlap; report their counts separately. No prediction-driven selection.

At least two crop/orientation/geometry configurations must go through the adapters. If actual videos show only one layout, test a source-preserving authorized local crop/scale/orientation transform or original board fixture for configuration independence. Report transformed/synthetic robustness separately; do not call it unseen real channel/layout accuracy. The real Alex holdout still must exist and pass.

Record asset hash, source URL/title, acquisition/access/cache basis, original duration, exact time mapping/segment boundaries, layout version, split and label version. Freeze these artifacts before template/model threshold tuning. A development split can calibrate; no holdout frames, labels or derived templates enter tuning. If holdout is used to tune after a failure, retire it and collect a new untouched holdout within an explicitly revised corpus plan. Keep failure history.

## 2. Manual ground truth

Use direct source/frame inspection independent of recognizer predictions. Inspect the whole selected excerpt and annotate every eligible stable board dwell, including repetition and difficult states, plus boundary/no-board/animation windows. Define a stable dwell as an unchanged interpretable placement/orientation for >=1,000 ms; interval endpoints have source PTS and annotation uncertainty. Brief/occluded/ambiguous states remain labeled challenge/excluded intervals with reasons; exclusion is declared before seeing predictions. Uncertain labels cannot certify exact placement and do not silently disappear from temporal coverage reporting.

For each dwell record: source/asset/segment/track/episode identity, onset/end bounds, orientation, complete placement or per-square unknowns, independent hidden fields/evidence, observed purpose (actual game/demonstration/unknown), branch event/revisit relations, overlays and reviewer notes. Use the [gold schema](../schemas/gold-label.schema.json) and [synthetic example](gold-label.example.json). Gold may have unknown rights or turn. A complete FEN from captions or a guessed continuation is not a manual label.

Perform a second labeling pass blind to extractor output. A second annotator is preferred; one annotator can repeat after a gap of at least one day for this small pilot, recording the limitation. Resolve disagreements by source reinspection, recording changed values and why. For timing disagreements >250 ms or board/state disagreements, retain both raw labels and an adjudicated interval. Disputed state is unknown until resolved. Labeling itself is not performance evidence.

Choose at least 12 query positions from Michael's existing game/FEN workflow or original fixtures, including Caro-Kann and Jobava positions, a repeated occurrence, a transposition, a known hidden-field conflict, a partial-state query, and zero-hit/related examples. Michael's game data stays local. Do not require new game download/statistical analysis. Derive each query's expected indexed results from gold before extraction. Provide at least 20 synthetic counterexample queries for unknown/conflicting flags, clocks and malformed/variant inputs.

## 3. Sampling audit

Before holdout evaluation, freeze a seeded audit (`20261003`): six 30-second windows, four from development and two from holdout, stratified to include changes, overlays and a return/reset, with random eligible start within each chosen stratum. Inspect at 10 Hz plus direct boundary seeking where needed; record all boards including <1-second appearances. Compare the proposed 2 Hz scout/refinement sample requests to this dense label timeline. All windows and the seed remain in the report.

Report eligible-state misses, brief-state misses, sampling gaps, overlay/no-board intervals and timestamp uncertainty. The audit does not replace whole-excerpt gold. A missed >=1-second state contributes to dwell recall failure; a brief miss contributes to a separately reported short-state rate. Captions cannot explain away either. If refinement is changed, freeze the new configuration and regenerate untouched evaluation only under the holdout rule.

## 4. Score automatic results before corrections

Score each board track separately. Use only the frozen published automatic generation; correction-assisted results are a second report. Cluster duplicate adjacent predicted placements under the occurrence policy before scoring. A separated duplicate prediction cannot count as another true positive for the same gold dwell.

Match predicted and gold occurrences one-to-one by exact complete piece placement and resolved orientation in the same source/track, overlapping dwell intervals and onset distance <=2 seconds. Choose the closest onset deterministically, breaking ties by IDs. Wrong pieces/orientation and unmatched extra/fragmented occurrences are false positives; unmatched eligible gold occurrences are false negatives. An abstained/unsupported window is uncovered, not a true negative board. For timestamp/coverage, retain raw onset/end uncertainty; use the midpoint of an adjudicated onset interval and report a sensitivity range if uncertainty exceeds 250 ms.

| Measure | Denominator/rule | Proposed gate and purpose |
|---|---|---|
| Automatic placement precision | TP/(TP+FP), at least 40 auto-published held-out occurrences | >=95%, plus 95% Wilson lower bound >=90%; reduces false jumps and exposes small-sample uncertainty |
| Dwell recall | Matched eligible gold dwells / all eligible gold dwells, at least 40 held out | >=90%; abstentions/unsupported layouts are misses |
| Temporal coverage | Duration of union of correctly overlapping placement intervals / union duration of eligible gold board intervals | >=90%; prevents long missing spans hiding behind a frame score |
| Onset accuracy | Absolute source-PTS anchor error on TP pairs | P95 <=750 ms; maximum <=2,000 ms; anchor should land close to the observed board |
| Branch boundary recall | Matched manually labeled discontinuities within ±2,000 ms / all labeled boundaries, minimum 12 held out | >=90%; excludes legal-continuation fiction across branch changes |
| False boundary proportion | Unmatched predicted discontinuities / all predicted discontinuities | <=10%; report 0 denominator as not evaluable, not perfect |
| Exact legal-state false claims | Incorrect/invented hidden fields or policy mismatch among automatic exact hits in all gold+synthetic tests | **Zero**; if no evidenced full real states exist, report exact yield 0 and prove fixture semantics separately |
| Query expected results | Gold/synthetic query oracle versus public query result identities/classes | Complete deterministic agreement within the selected index; no false exact promotion or lost repeated occurrence |

Wilson interval uses `z=1.96`: center `(p+z²/(2n))/(1+z²/n)`, half-width `z*sqrt(p*(1-p)/n+z²/(4n²))/(1+z²/n)`. Do not report a pass from a point estimate alone. With 40 predictions even one false hit may fail the lower-bound gate; that conservative small-sample requirement is deliberate. A zero-prediction run cannot pass precision and fails coverage. Report micro totals and per-source/opening, purpose, overlay, orientation, layout and discontinuity slices; aggregate success must not hide a slice with zero coverage. Small slices are descriptive, not claims of statistical generalization.

Report unknown turn/castling/EP rates, conflicted state, auto/manual eligibility counts, label exclusions and annotation time. If precision passes only after correcting holdout boards, the automatic gate still fails. A manually reviewed index may be useful, but acceptance of that reduced scope requires an explicit amendment, not relabeling its accuracy.

## 5. Resource and fault proof

Record hardware/OS, app revision, decoder/recognizer/rules versions, model/template asset/license/hash and configuration/calibration IDs. On the selected full corpus measure actual end-to-end wall time, separate decode/inference/publish time, peak app+children RSS, input/temp/cache/sidecar+WAL bytes, CPU thread/process counts, sample count and total resumed budget. Respect every hard bound in the [extractor contract](../specifications/extraction-contract.md#exact-resource-envelope); soft index target <=2× analyzed duration. Missing measurements are pending, not assumed.

Measure a warm query sweep of the 12+ held-out/original position queries repeated five times after one warmup, and a declared cold-start query. P95 warm wall time <=500 ms; no query exceeds the 2-second hard deadline. Use a separate original 50,000-observation fixture if proving the declared capacity; do not label that scale as real video throughput. Synthetic scale generation belongs to later implementation tests, not this draft.

Inject cancellation during decode, extraction, checkpoint and before publication; measure terminal result/child exit <=3 seconds and recovery without duplicates. The application observes a cooperatively controllable stop within 250 ms; child termination uses the 3-second total cap. Kill the decoder once and verify bounded retry/failed state. Simulate low disk/sidecar limit, malformed frames/labels, source hash/config drift, ambiguous layout, unsupported variant, foreign/newer schema, stale UI completion, changed cursor generation, simultaneous/stale correction and lost preview caches. After each, compare the prior published result set and correction lineage; no partial new generation may leak.

Exercise public video/playlist/channel discovery and selected acquisition, explicit continuation/truncation, overlapping membership deduplication, unavailable entries, watch-plus-list ambiguity, membership refresh during a job, scope queries without network I/O, acquisition cancellation/crash/limits, and unchanged caption imports. Exercise caption-free indexing, valid/missing/stale caption binding, source clock offset and a variable-frame-rate/discontinuous-timestamp fixture. The current real user library is never the test target. Run the repository's development and core-only checks after changed surfaces, verifying core independence and caption/settings regressions. Tool subprocess use does not authorize installing anything during this authoring task.

## 6. Real study workflow and report

On the installed candidate, enter a position from the existing game workflow, inspect all repeated timestamps and separate exact/placement/related reasons, open the source with known time offset/lead-in, inspect missing explanation status, correct one deliberate board error and restart/resume. Use native keyboard/accessibility checks and stable selection after publication. Keep original snapshots/diagrams; any third-party crop evidence remains private and authorized. No hit claims a teaching explanation until context review supports that statement.

The later `PILOT_REPORT.md` records: dataset/labels and authorization references; configuration and implementation revision; every metric's raw counts/interval/gate disposition; sample/exclusion/unknown rates; per-slice misses; resource/fault observations; command/evidence identities; corrected/manual usefulness; supported layouts and unqualified channels; final go/no-go and remaining work. It is deliberately absent from this authored pack because no pilot was executed.

Passing this protocol permits only the measured bounded pilot conclusion. Failed gate, insufficient corpus, unsupported actual footage or permission blocker remains pending. Preserve failed evidence, and make any threshold/scope amendment visible before accepting changed requirements.
