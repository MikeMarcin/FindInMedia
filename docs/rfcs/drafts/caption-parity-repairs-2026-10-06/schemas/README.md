# Portable schemas

`milestone-plan.schema.json` and `issue-card.schema.json` are byte-identical copies of the installed implement-rfc kit schemas. Its installed validator/renderer and card parser are authoritative for those artifacts; no parallel schema vocabulary or live adoption is introduced.

The locally authored `pack-manifest.schema.json` and `regression-cases.schema.json` describe this draft bundle and synthetic case metadata. `caption-search.schema.json`, `caption-media.schema.json` and `caption-transcript.schema.json` define proposed Qt wire envelopes with shared file-local references to `caption-common.schema.json`. All are JSON Schema draft 2020-12, using only bundled references; no network resolution is needed. Their schema identifiers in payloads are versioned independently from database/settings versions.

Examples under [fixtures/outputs](../fixtures/outputs/search-expanded.json) are synthetic proposed documents. Validate them plus the [semantic output contract](../specifications/output-contract.md); type/shape validation alone cannot establish privacy, exact byte hashes, clocks, scope or actual native/CLI connection. The [offline checks](../validation/README.md) state their supported schema keyword subset and exercise distinguishing negative specimens. They are authoring checks, not a JSON Schema conformance suite or product acceptance.
