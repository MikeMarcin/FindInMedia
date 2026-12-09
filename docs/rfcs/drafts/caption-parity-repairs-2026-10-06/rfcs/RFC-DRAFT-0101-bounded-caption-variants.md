---
id: "RFC-DRAFT-0101"
title: "Recover caption spellings and unfinished words without changing literal search"
status: "Proposed"
---

# Recover caption spellings and unfinished words without changing literal search

## Problem and grounded current behavior

The audit proves that `mips` does not find retained `meeps`, and `networ` does not find `networking`, although exact words work in both ports. Rust's connected single-term variant/prefix routes exist; Qt revalidates one bound literal FTS plan (`src/core/src/core.cpp:315`, `src/adapters/sqlite/src/library.cpp:233`). See [verified evidence](../sources/EVIDENCE.md#search) and [regressions](../specifications/regression-protocol.md). The accepted rewrite deliberately uses literal matching; replacing it with Rust Auto/role-aware planning would discard a useful contract.

## Proposed behavior and boundaries

### Explicit narrow expansion

Keep All words, Exact phrase and Any word, their defaults, existing TSV output and query escaping. Add a transient native **Include caption variants** option and CLI `search TEXT --caption-variants`. Default is off; settings format/defaults remain unchanged. Expansion is valid only for one normalized ASCII alphanumeric word of 3–12 characters in a non-phrase mode. Native controls disable/uncheck it with a visible reason when the input becomes ineligible; CLI returns a usage error for an explicit incompatible flag. Non-ASCII exact/phrase search continues to work. Do not infer roles, remove filler, search semantically or reinterpret quoted mixtures.

Include exact token matches, longer tokens beginning with that word, and bounded caption spelling candidates. A spelling candidate has the same first character and ASCII-lowercase consonant signature (remove `a/e/i/o/u/y`, at least two consonants), length 3–12, and Levenshtein distance at most 2. Choose at most 8 spellings, ordered by edit distance then lexical token. These are deterministic lexical rules, not calibrated phonetic similarity.

### Boundaries, ordering and identity

One query consumes at most 4,096 vocabulary observations from the same validated retained scope, at most three retrieval probes and **2,001 candidate passages total across probes**. Do not multiply the current candidate ceiling per probe. Preserve the existing 512-byte/32-term input bound, desktop 1–100/CLI 1–200 result bounds and 50,000 source-binding bound. On a vocabulary/retrieval cap, return bounded results with an explicit incomplete-expansion/has-more warning; zero results is not proof of library absence. Do not expose terms from outside the selected scope.

Sort exact matches before prefix matches before spelling matches; within each class use current BM25 then stable media/cue/offset identity. Deduplicate the same hit identity across probes, retaining the strongest class. Carry the class and actual matched term to the projection; a small native text badge identifies a broadened hit. This proposal does not restore Rust's multi-probe natural-language ranker or seven-second collapse policy.

Core receives bounded plain observations and decides the lexical plan. The owning SQLite worker observes vocabulary/FTS and honors cancellation; the host serializes ticketed completion and Qt only translates intents/presents. No new backend, on-disk vocabulary schema, cross-thread connection or model dependency is required. M1 is independently defined; later original-source/timing choices are recorded in [decisions](../DECISIONS.md), not smuggled into this slice.

## Acceptance

### AC01

With expansion off, the existing literal, phrase-crossing-cues, Any word, non-Latin and scoped-query courses preserve their distinguishing results and bounds; the explicit flag/control cannot broaden a phrase or multiword query silently.

### AC02

The synthetic spelling/prefix course returns the expected actual words and stable tier order with expansion on, exact controls still work, and bounded adversarial vocabulary/probe observations cannot exceed the defined budgets or hide truncation.

### AC03

No broadened result escapes a media/retained-source filter, a stale binding is still warned/suppressed, and cancellation, newer search generations and semantic selection behave through the shared host/CLI route.

### AC04

The native option, eligibility feedback and match-class indication are exercised with keyboard/accessibility observation, the public CLI course passes, and dev/core-only checks prove the feature remains deterministic and Qt-free in core.

## Alternatives and handoff

Automatic fallback was rejected for this draft because it changes existing literal intent and can add surprising hits. A general rewrite/ranking engine adds unneeded scope. A transient option provides the narrow verified capability without altering persisted preferences. These are author recommendations, not a recorded owner answer. Work: [implementation](../issues/10-backlog/DRAFT-0101-caption-variants.md), [closeout](../issues/10-backlog/DRAFT-0102-caption-variants-closeout.md), [canonical plan](../milestone-plan.json).
