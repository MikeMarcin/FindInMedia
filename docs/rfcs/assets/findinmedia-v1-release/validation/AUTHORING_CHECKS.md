# Draft authoring checks

> **Draft checks only — NOT implementation evidence.**
> These checks verify structural schema compliance, provisional ID discipline, unique acceptance IDs, card/plan alignment, and relative markdown links on the authored v2 draft pack. They do **not** bind live consumer selectors (`RFC-FIM-*`), resolve open design decisions in [DECISIONS.md](../DECISIONS.md), or prove product acceptance.

## Offline milestone-plan validation & rendering

Validator kit: installed `implement-rfc` canonical `examples/milestone-plans/validate.py` and `schemas/milestone-plan.schema.json`.

Command run:
```sh
python3 "$VALIDATOR" docs/rfcs/drafts/findinmedia-v1-release-pack/milestone-plan.json
python3 "$VALIDATOR" docs/rfcs/drafts/findinmedia-v1-release-pack/milestone-plan.json --render > docs/rfcs/drafts/findinmedia-v1-release-pack/MILESTONES.md
```

Observed output:
```text
Structurally valid; references and semantic coverage unchecked.
```

Exit code: `0`. `MILESTONES.md` was generated directly from `validate.py --render` stdout without manual edits.

## Pack hygiene checks

- **Provisional RFC IDs (`rfcs/`)**: `RFC-DRAFT-0001`, `RFC-DRAFT-0002`, `RFC-DRAFT-0003`, `RFC-DRAFT-0004`, `RFC-DRAFT-0005` — matches `milestone-plan.json` `scope.rfcs` 1:1.
- **Unique acceptance criterion definitions**:
  - `RFC-DRAFT-0001`: `AC01`, `AC02`, `AC03`, `AC04` (each defined once; zero duplicate references in body)
  - `RFC-DRAFT-0002`: `AC01`, `AC02`, `AC03`, `AC04` (each defined once; zero duplicate references in body)
  - `RFC-DRAFT-0003`: `AC01`, `AC02`, `AC03`, `AC04` (each defined once; zero duplicate references in body)
  - `RFC-DRAFT-0004`: `AC01`, `AC02`, `AC03`, `AC04` (each defined once; zero duplicate references in body)
  - `RFC-DRAFT-0005`: `AC01`, `AC02`, `AC03`, `AC04` (each defined once; zero duplicate references in body)
- **Proposed cards (`issues/`)**: 16 cards (`DRAFT-0001`..`DRAFT-0016`), all `schema: "implement-rfc.card.v1"` and `status: "Backlog"`, 100% covered in `milestone-plan.json` `scope.issues` and `milestones[].work`.
- **Closeout cards**: 5 closeout cards (`DRAFT-0004` -> `RFC-DRAFT-0001`, `DRAFT-0007` -> `RFC-DRAFT-0002`, `DRAFT-0009` -> `RFC-DRAFT-0003`, `DRAFT-0013` -> `RFC-DRAFT-0004`, `DRAFT-0016` -> `RFC-DRAFT-0005`), each listing all implementation cards for its RFC in `depends_on`.
- **Relative markdown links & privacy**: all internal pack links resolved cleanly; zero personal paths or usernames.
- **Live tracker / repo safety**: zero live `RFC-FIM-*` IDs allocated, zero edits to live plans or trackers, zero personal databases/media included.

## Verification limits

- No C++/Qt code was compiled or executed as part of authoring this draft pack.
- Four open material choices recorded in [DECISIONS.md](../DECISIONS.md) remain unresolved (permissive C++ ONNX runtime backend, local ASR inclusion/model policy, exact MIT vs Apache-2.0 confirmation, and v1.0 target platforms / macOS signing).
