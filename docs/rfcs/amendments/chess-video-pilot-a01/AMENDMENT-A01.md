# A01: Video, playlist and channel source inputs

Owner instruction on 2026-10-03: “Amend the rfc pack to include that we should be able to specify a channel, video, or playlist just like we can for the text search.”

Baseline revision: `f274ef32a76fcdaa13c9af895c041f214c0cd938`. Version 1 is preserved unchanged. This version replaces source-input restrictions with ordinary public YouTube intake using existing tool boundaries. Local files remain optional. The supplied Alex playlist page is an initial discovery reference, not a frozen corpus.

Affected sources: RFC-FIM-0007 AC01/AC08; RFC-FIM-0008 AC09/AC12/AC13; FIM-0009–0014, decisions D01/D08/D09, source contracts/protocol and all four milestone exits. Existing RFC/card identities and four chess groups are preserved. A new collection-port RFC, implementation/closeout cards and independent predecessor milestone are added; corpus-integration depends on that predecessor. All exact-state, branch, manual-gold, holdout and resource requirements remain. New acquisition bounds and source-scope snapshots are specified in the index/extraction contracts.

Before: local source/permission evidence was treated as the blocker before any source work. After: implement bounded URL resolution and selected acquisition through normal public YouTube tools, record actual access failures, then hash/map and manually label real footage. A public reference does not constitute successful acquisition or recognition proof. There is no unbounded channel crawl or automatic whole-playlist download.

No writers or tool jobs are active. No milestone/criterion is accepted; there is no pending accepted candidate to invalidate. The old checkpoint remains historical. Both owner instructions authorize this scoped requirements amendment; authorized implement-rfc reconciliation publishes the changed live RFCs/cards/plan, records a new binding segment and requeues source intake. Do not replay adoption over original provenance. Optional interview/blanket approval is not a gate.

Next work: bounded source resolver/acquisition in corpus-integration, then real selection/gold; downstream dependencies remain intact. Acquisition feasibility, actual labels, model/templates and accuracy remain unproved.

## Prior live content identities

```json
{
  "docs/rfcs/RFC-FIM-0007-observed-chess-index.md": "7f398410caf891d5c1d9da54ba1243638cb60475c006f077fabdee65c25a70a2",
  "docs/rfcs/RFC-FIM-0008-pilot-proof.md": "c4f101a0bc2b69b11a7aef331a0459c00a250f8a2e6112f0ff2e29cbc25d6036",
  "docs/rfcs/plans/chess-video-pilot/milestone-plan.json": "35561076d4ec457a0e77faa75e819f35f0434da878c5de9395de089467ce2b2b",
  "docs/issues/50-blocked/FIM-0009-corpus-integration.md": "74e83d355290767305a628f921b3970149b94f9ffe82a88e4a477fd39258dab7"
}
```

## A01 extension: caption collection port

The owner additionally requests porting the Rust YouTube collection features into C++. [RFC-DRAFT-0003](rfcs/RFC-DRAFT-0003-youtube-collections.md) and the [shared contract](specifications/youtube-collections-contract.md) define the bounded scope. The new `youtube-collections` predecessor is independent of chess corpus evidence; the four original chess milestone identities remain. New provisional IDs require live allocation during authorized reconciliation. Changed plans/exits require explicit amendment publication and renewed binding; original adoption provenance and prior checkpoints remain historical. No broader Rust feature parity is requested or certified.
