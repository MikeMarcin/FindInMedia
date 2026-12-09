# Caption repair vocabulary

| Term | Contract meaning |
| --- | --- |
| Caption end | Maximum retained cue end in milliseconds; not full media/video duration |
| Reported source duration | Nullable duration supplied by bounded downloader metadata; basis `source_reported`, never a verified decoder/PTS clock |
| Caption anchor | Matched token's selected caption clock or truthful cue-start fallback; copy/export uses it |
| Playback seek | Existing clamped anchor minus configured lead-in; opening uses it, copying a moment link does not |
| Timing basis | `inline_marker`, `cue_start`, `legacy_cue_start`; expresses source convention/fallback, not acoustic confidence |
| Original evidence | Exact selected caption bytes and bounded metadata bytes captured by that intake operation, with hashes/status; not regenerated clean exports |
| Cleaned cue | Retained readable source cue, preserving ordinal/start/end; deoverlap never rewrites it |
| Derived passage | Bounded searchable projection plus maps to original cue/token offsets; can be re-derived offline from retained evidence |
| Caption revision | Per-media published monotonic generation under the selected storage contract; revision-bound actions reject obsolete maps |
| Semantic hit identity | Media/revision/cue/token range, not transient SQLite passage row or visible row number |
| Requested language | Intake option/source-key component; not proof of which track the downloader supplied |
| Observed language / kind | Selected candidate tag and `manual/automatic/unknown` based on usable evidence, with truthful ambiguity |
| Legacy cleaned | Existing Qt cue data with original/track facts unavailable; usable captions, no fabricated raw provenance |
| Expansion class | Exact, prefix, spelling; tiered opt-in lexical recovery with actual matched token |
| Completeness | Bounded-result/input status and warnings; a cap cannot become a claim of complete library absence |
| Draft validation | Local structural/reference/fixture checks; not implementation proof, live adoption or owner confirmation |
| Requirements amendment | Explicit proposed change to an adopted contract; different from a plan refinement preserving scope/selectors/exits |
