# Local draft validation

Run from the repository root:

```sh
PYTHONDONTWRITEBYTECODE=1 python3 .agents/skills/implement-rfc/examples/milestone-plans/validate.py docs/rfcs/drafts/caption-parity-repairs-2026-10-06/milestone-plan.json
PYTHONDONTWRITEBYTECODE=1 python3 .agents/skills/implement-rfc/examples/milestone-plans/validate.py docs/rfcs/drafts/caption-parity-repairs-2026-10-06/milestone-plan.json --render
python3 docs/rfcs/drafts/caption-parity-repairs-2026-10-06/validation/validate_pack.py
```

The installed offline helper/contract is authoritative for plan structure, identity, cycles, overlapping work, references and rendering. The installed board parser/schema checker validates the eight canonical proposed card front matters. Local checks then resolve actual draft criterion labels, coverage/dependencies/closeouts, authored Markdown paths/fragments, schemas, synthetic examples, fixture/receipt hashes, SQL fixture consistency and captured input preservation. They never discover/adopt/bind the live plan or mutate a library.

The standard-library portable schema evaluator supports only the keywords used by this bundle (`$ref`, `$defs`, `$schema`, title/description, type, const/enum, anyOf, required/properties/additionalProperties, items, uniqueItems, min/max length/items/properties and numeric min/max, pattern). Unsupported keywords/references fail visibly; all references resolve within bundled schemas. It is an authoring checker, not a full JSON Schema conformance engine. The installed canonical plan/card engines are used instead of this evaluator for those kit artifacts. Semantic sample checks additionally validate signed IDs, exact page counts, clocks/ranges/byte bounds, duration/provenance relationships, privacy omission and base64/hash agreement, with negative specimens.

The SQL fixture executes in Python SQLite memory and checks FIMQ/version-1 identity, integrity, FK/FTS and synthetic cue spans. It does **not** exercise a product upgrade, protected backup, new schema, stop route or UI. If Python SQLite lacks FTS5, record that check blocked instead of installing anything. Historic receipt validation verifies the existing audit bytes and named observation, not re-running or accepting a new feature.

[checks.json](checks.json) records exact command/results, supported coverage and remaining qualification; [SHA256SUMS](SHA256SUMS) records authored inputs and immutable originals. Checksums exclude themselves and mutable validation output to avoid a circular digest. Re-run validation after any material draft edit; it refuses checksum regeneration unless explicitly requested with `--write-checksums`. Only that pack-local file and `checks.json` can be written by the checker. Initial one-shot `author_pack.py` and `author_fixtures.py` refuse overwriting existing authored files; do not run them to refresh a revised pack.

No product build/test is repeated for document-only authoring. The prior audit already records baseline dev/core-only/Rust/CLI checks and their limits. Required candidate builds, public CLI/native/fault tests and scoped closeout belong to future authorized implementation. Structural pass does not settle D01/D02, grant execution eligibility or turn synthetic expected documents into runtime acceptance.
