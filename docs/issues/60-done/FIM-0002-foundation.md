---
schema: implement-rfc.card.v1
id: FIM-0002
title: Usable Qt-free C++ caption library and CLI
status: "Done"
rfcs: ["RFC-FIM-0001"]
depends_on: []
priority: P1
platforms: ["mac"]
metadata: {"milestone_plan":{"id":"qt-rewrite","path":"docs/rfcs/plans/qt-rewrite/milestone-plan.json"}}
acceptance: [{"criterion":"AC01","outcome":"pass","revision":"9aeffe04e6e5e752983533e94f5e098cbd8e6562","evidence":{"kind":"command","detail":"Qt-free core-only build/tests (2/2), pinned CPM SQLite 3.53.4 with FTS5, real install(PACKAGE_INFO) and standalone CPS consumer built and ran."}},{"criterion":"AC02","outcome":"pass","revision":"9aeffe04e6e5e752983533e94f5e098cbd8e6562","evidence":{"kind":"command","detail":"Core tests pass for malformed timing, UTF-8, normalization, literal query syntax, cross-cue spans, bounded queries, stale/duplicate completion, cancellation and shutdown."}},{"criterion":"AC03","outcome":"pass","revision":"9aeffe04e6e5e752983533e94f5e098cbd8e6562","evidence":{"kind":"command","detail":"Library and public CLI tests pass for durable reopen, exact cross-cue 00:00:03 anchor, Unicode search, scoped/limited results, idempotent reimport, atomic rollback, legacy DB refusal, transcript export and failures."}}]
---

# FIM-0002: Usable Qt-free C++ caption library and CLI

## AC01

CMake C++20 targets build without Qt; pinned verified CPM SQLite FTS5 and real CPS install/consumer work.

## AC02

Bounded deterministic SRT/VTT parsing, normalization, segmentation, literal query planning and generation-aware session policy have meaningful malformed-input and stale-completion tests.

## AC03

Separate durable SQLite schema atomically imports/reimports captions and searches lexical/phrase/terms passages with accurate cross-cue timestamps and bounded results; CLI exports transcripts.

