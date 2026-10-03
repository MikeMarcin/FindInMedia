# Future implementation entrypoint

**Authored instructions only. The current request does not authorize execution.** Use this in a separately authorized `implement-rfc` session. Adapted from the installed companion's offline kit; [canonical JSON](milestone-plan.json) is authoritative and [MILESTONES.md](MILESTONES.md) is generated.

## Intake and integration

1. Recheck `/Users/jaeger/Documents/GitHub/FindInMedia`, HEAD/status, applicable AGENTS.md, README, live RFCs/plans and project workflow. Authored HEAD: `c7dfd39f91249efc2d6f7278964261949c87e580`. Reconcile newer changes explicitly. Active product is C++20/Qt; AITO, PlaceOfMind and legacy Rust are not this integration target.
2. Resolve installed author-rfc/implement-rfc by name. Use the authorized project's current import/plan lifecycle and allocator to remap provisional RFC/card IDs. Preserve four milestone identities/grouping and criterion/source provenance. Observed `FIM-0007` is not a reserved ID.
3. Preserve Auto-Verified RFC-FIM-0001/FIM-0005, accepted plans/evidence, existing configuration/legacy edits and real libraries. This is an additive pilot; old caption acceptance did not include vision.
4. Read [Decisions](DECISIONS.md), both RFCs, specifications and protocol. Resolve evidence prerequisites in M0. Changing required source, envelope or gates needs a recorded scoped amendment before affected acceptance. Optional grilling or blanket approval adds no gate.
5. Work directly without delegation per repository instructions. Historical config mandates describe earlier rewrite work; obey the current explicit session authority, including limits on installs/commits/publication. This authoring session authorizes none of those actions.

## Authored-input validation

The included [schema](schemas/milestone-plan.schema.json) is unchanged from the installed companion. On this host, validate/render offline without consumer execution preflight:

```sh
python3 /Users/jaeger/Documents/GitHub/FindInMedia/.agents/skills/implement-rfc/examples/milestone-plans/validate.py /ABSOLUTE/PACK/milestone-plan.json
python3 /Users/jaeger/Documents/GitHub/FindInMedia/.agents/skills/implement-rfc/examples/milestone-plans/validate.py /ABSOLUTE/PACK/milestone-plan.json --render > /ABSOLUTE/PACK/MILESTONES.md
```

Replace `/ABSOLUTE/PACK` with the unpacked path. Another host must discover the companion's actual path; do not invent a replacement schema. A Draft 2020-12 validator can additionally check the included portable schema. Verify `SHA256SUMS.txt` before edits. Structural success does not prove live binding, design acceptance or footage accuracy.

## Authorized dependency sequence

- **corpus-integration:** recheck code/data assumptions and acquisition basis; pin free code/tools/templates or model versions/licenses; obtain permission-qualified local Alex excerpts; manually label/freeze gold and sample audit. If required footage is unavailable, retain original fixture work and report blocked proof.
- **retained-query:** sidecar source/observation import and public query/review JSON with original fixtures first. Prove hidden-state separation, transpositions/repeated timestamps, caption-free context, corrections, generations and restart in disposable Qt roots. Keep the core independent of effects.
- **measured-extraction:** minimal bounded local decoder/adapter; qualify a free recognizer only as needed; preserve partial/unsupported observations, source PTS, frozen calibration and branches. Prove two configurations, cancel/checkpoint/crash/budget behavior; distinguish transformed from real footage evidence.
- **study-qualification:** native Qt review/results/open-at-time, existing-game position demonstration, untouched holdout/resource/fault gates, scoped local pilot report and evidence-based closeouts. Preserve failed/pending obligations.

## Runnable later checks

From the implementation checkout, run existing required regressions after relevant changes, using populated dependency caches when offline:

```sh
cmake --preset dev
cmake --build --preset dev
ctest --preset dev
cmake --preset core-only
cmake --build --preset core-only
ctest --preset core-only
```

These specified future chess commands **do not exist yet**. After implementing them, use disposable Qt data and actual authorized manifests/labels:

```sh
build/dev/fim --data-dir /tmp/fim-chess-pilot-check chess import-observations /ABSOLUTE/ORIGINAL/observation-fixture.json
build/dev/fim --data-dir /tmp/fim-chess-pilot-check chess query --fen 'rnbqkbnr/ppp1pppp/8/3p4/8/5NP1/PPPPPP1P/RNBQKB1R b KQkq - 0 2' --mode exact --json
build/dev/fim --data-dir /tmp/fim-chess-pilot-check chess import --manifest /ABSOLUTE/AUTHORIZED/source-manifest.json
build/dev/fim --data-dir /tmp/fim-chess-pilot-check chess resume --run <actual-run-id>
```

The supplied `fixtures/match-cases.json` is a test specification, not an import fixture. Implement original records/oracles during M1. No paid source, channel download or new Stockfish/PGN analysis pipeline is required. Capture actual source/label/config/revision identities and raw metric counts; authoring validation is not implementation acceptance.

Stop at bounded pilot acceptance or an explicit unavailable prerequisite. Whole-channel crawling, Dutch/Hikaru qualification, paid APIs/course scraping, large-media redistribution, publishing and unrelated product work remain outside this pack unless later authorized.
