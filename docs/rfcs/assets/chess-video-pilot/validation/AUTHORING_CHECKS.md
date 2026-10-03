# Authoring checks, not pilot acceptance

Checked on 3 October 2026. The [machine record](draft-checks.json) records exact validator command/output and pack-local findings. Nothing here proves video recognition, permission, timing, resource use, native chess UI behavior or implementation acceptance.

## Performed

- The project-installed companion's offline validator accepted the exact final `milestone-plan.json`: `Structurally valid; references and semantic coverage unchecked.`
- Its renderer output matches `MILESTONES.md`; the copied milestone schema is byte-identical to the installed source.
- Pack-local RFC/card references, criterion coverage and dependency cycles were checked: 2 provisional RFCs, 6 Backlog cards, 13 unique authoritative criteria represented once in the plan, one closeout card per RFC.
- UTF-8 JSON parsing rejects duplicate/nonfinite values. Local Markdown file links and referenced headings resolve after completing the report.
- 25 original query specifications and 8 projection specifications have unique IDs; 20 complete-state tuple oracles agree with the declared conservative match policy. FEN rank widths/symbol syntax and the explicit synthetic gold example shape were inspected. Legal move replay and actual public importer/query tests remain future work.
- Recorded live source/RFC/plan hashes, HEAD and dirty-path status remain unchanged. The authoring task wrote only this task workspace and current Library helper staging; it did not build, install, import trackers or alter production code.
- Every delivered artifact and the ZIP are checked below 10,000,000 bytes; the file manifest and ZIP SHA256 are verified during packaging.

An independent Draft 2020-12 JSON Schema engine was not available in the inspected Python environments; none was installed. The authoritative offline milestone validator still ran successfully. The additional gold schema was syntax/shape-inspected, not certified by such an engine. This is a stated check limitation, not footage/implementation evidence or an invented approval gate.

## Reproduce the portable plan check

From the pack root on this host:

```sh
python3 /Users/jaeger/Documents/GitHub/FindInMedia/.agents/skills/implement-rfc/examples/milestone-plans/validate.py milestone-plan.json
python3 /Users/jaeger/Documents/GitHub/FindInMedia/.agents/skills/implement-rfc/examples/milestone-plans/validate.py milestone-plan.json --render > /tmp/fim-authored-milestones.md
cmp MILESTONES.md /tmp/fim-authored-milestones.md
shasum -a 256 -c SHA256SUMS.txt
```

Discover the installed companion path on another host. An already available Draft 2020-12 validator may additionally check `schemas/milestone-plan.schema.json` and the synthetic gold example against `schemas/gold-label.schema.json`; do not invent a substitute workflow schema or install tools as part of this authored handoff.

Actual later implementation validation follows [PROTOCOL.md](PROTOCOL.md) and [IMPLEMENTATION_PROMPT.md](../IMPLEMENTATION_PROMPT.md). Required footage, permission-qualified local bytes, manual gold, dependency/model pins and every measured acceptance gate are still pending. The current authoring request is complete when the verified draft pack is saved, not when those future implementation obligations are done.
