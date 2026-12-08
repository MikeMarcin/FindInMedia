# Original retained chess observations

`retained-observations.json` contains all 25 original author-declared cases from
the immutable amendment's `fixtures/match-cases.json`. It contains no video,
third-party crops or recognition output. Asset hashes and source URLs are
synthetic identifiers. Manual evidence is an explicit fixture declaration,
never inferred from a query. Null hidden values remain unknown; empty castling
arrays and literal `-` en-passant values are known none.

The versioned importer accepts one source/immutable asset/run, two or three
segments totaling at most 30 minutes, episodes and at most 50,000 observations.
All retained identities are UUIDs. Each position supplies 64 canonical square
candidates, orientation and a status/origin/reference record for every field.
Placement uses FEN's first field; unknown squares use null candidates. A verified
affine clock maps `decoder_pts_ms - decoder_origin_ms + source_offset_ms` to
`source_pts_ms`. Unresolved orientation/squares and illegal state remain reviewable.

Use `chess import-observations FILE --json` to publish, or add `--stage-only` to
retain staging. Query with `--fen FEN` or `--position FILE`, using `--mode exact`,
`fen-identity` or `placement`. Partial query files are state objects; placement
mode requires a complete canonical placement and can omit hidden fields.
Related queries use `--tag TAG --mode related`. Video/playlist/channel scope
options normalize URLs and filter frozen retained membership. Missing coverage
is explicit. Results and review pages return opaque keyset cursors.

`chess review --run UUID --json` returns positions, original square candidates,
branch/uncertainty reasons and base revisions. `chess correct FILE --json` accepts:

```json
{
  "schema": "findinmedia.chess-correction.v1",
  "correction_id": "11111111-1111-4111-8111-111111111111",
  "run_id": "22222222-2222-4222-8222-222222222222",
  "target_kind": "observation",
  "target_id": "33333333-3333-4333-8333-333333333333",
  "base_revision": 0,
  "changes": {"position": {}},
  "reason": "Explicit reviewer finding",
  "reviewer": "local reviewer",
  "recorded_ms": 0,
  "evidence_ref": "original manual label"
}
```

Replace IDs with retained identities and supply a complete corrected position
from review, including field evidence and square candidates. The empty object
above is a placeholder and is rejected. Observation changes support position,
paired decoder/source timestamps, boundary/anchor and declared tags/relation
source. Episode corrections support explicit purpose/evidence/status, boundary
and earlier parent/revisit. Undo is another correction with the latest base and
previous values. Descendants are revalidated, and dwell splits/merges return
old-to-new selection lineage.

`chess resume --run UUID` reconstructs from immutable raw evidence and corrections.
Optional `--config-digest` must agree with the frozen run. A retained run cannot
accept changed fingerprints or raw revisions. Missing cache files do not remove
state. Old generations are retained. Per-asset 50,000 retained observation and
occurrence ceilings, 32 MiB raw/correction payload budgets and 256 generation
ceilings stop for explicit local retention management. Foreign/newer stores are
refused without migration; caption schema 1 stays unchanged.

The public test course constructs separate original dwell, gap, reset, clock,
correction, caption-binding and publication-fault cases. Core/store/host tests
cover orthodox transitions, worker ownership, cancellation and stale publication.
The native Chess study fixture exercises bounded keyset pages, literal unknowns,
review/correction provenance, caption context, playback, cancellation and reopen.
Local extraction is implemented with separately reported qualification limits.
Holdout accuracy and real foreground native study acceptance remain pending.
