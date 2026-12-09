# Verified project and authoring baseline

Read-only discovery on 3 October 2026 located the real checkout at `/Users/jaeger/Documents/GitHub/FindInMedia`. This is the integration target; neither AITO nor PlaceOfMind is its repository.

- Branch: `main`; observed HEAD: `c7dfd39f91249efc2d6f7278964261949c87e580`.
- Active code: C++20/Qt desktop and CLI, CMake/CPS/CPM, deterministic domain core, application-owned worker jobs, worker-owned SQLite FTS5, native Qt presentation.
- Live roots: `docs/rfcs`, `docs/issues`; immutable imported packs in RFC assets, adopted JSON plans under `docs/rfcs/plans`, generated `MILESTONES.md`. Existing RFCs FIM-0001 and FIM-0005 are marked Auto-Verified in the index. That is a recorded live status, not re-verification in this authoring task.
- Counter observed as `FIM-0007`; no allocation/reservation/counter mutation was performed. New draft IDs deliberately use `RFC-DRAFT-NNNN` / `DRAFT-NNNN`.
- Existing dirty paths observed: `.mask.json`, `.mask.lock.json`, `.mask/generated/implement-rfc/native-roles.lock.json`. They belong to the user's existing state and were not edited.
- Repo `AGENTS.md` directs non-delegated work and core/effects/Qt separation; direct authoring was used. No subagents were spawned.

## Source pointers and relevant observed facts

| Live source | Fact used in proposal |
|---|---|
| `AGENTS.md`, `README.md` | C++20/Qt is active; Rust workspace is separate legacy; bounded native pages, generation-aware cancellation, no silent Rust migration |
| `docs/rfcs/RFC-FIM-0001-qt-rewrite.md` | Accepted caption product scope, architecture, isolated library, explicit ML/ASR deferrals |
| `docs/rfcs/RFC-FIM-0005-qt-settings.md` | Accepted persistent native preferences and lead-in behavior |
| `src/core/include/fim/core.hpp` | `MediaId`, `Milliseconds`, caption `ResultKey`, settings and request generations; desktop/CLI bounds |
| `src/adapters/sqlite/include/fim/library.hpp`, `src/adapters/sqlite/src/library.cpp` | Thread-owned `Library`; application ID `0x46494d51`, user_version 1; cue-backed media; caption import rejects empty track and derives duration from final cue; atomic imports/FTS indexes |
| `src/application/include/fim/worker.hpp`, `host.hpp`, `media_tools.hpp`, `src/application/src/media_tools.cpp` | Bounded effect lane, stop tokens/serialized projections; YouTube caption operation uses `--skip-download` and 90-second deadline; existing open-at-time capability |
| `src/cli/main.cpp` | Caption import/search/list/transcript/doctor CLI; proposed chess commands are absent |
| `.mask/skill-config/implement-rfc/project.json`, `project.md` | Actual FindInMedia tracker conventions and direct workflow; historical rewrite implementation mandate does not override this user's current authoring-only scope |

Hashes of these baseline files are in [repo-baseline.json](repo-baseline.json). The live checkout was read, not built/tested or modified. Pack-local validation is separate from product acceptance.

## Authoring workflow

The project-local `.agents/skills/author-rfc/SKILL.md` resolves to MASK payload `539ab7e83bbd0adae0c592a0a9f34ce66aa7645cb3a61117b92a229e959a03bd`. Its artifact contract, RFC/card/decision templates and amendments guidance supplied the draft conventions. Companion `.agents/skills/implement-rfc` resolves to payload `5302aef5ca1ed648cb95ff2ec1c3a6e86d38a2f5d78d2f55dea8fc3fb6da3c5d`. Only its offline milestone authoring kit/schema/validator/renderer and card bookkeeping contract were used. No consumer execution preflight or workflow launch was required for authoring.

The user's AgentSkills source checkout also exists at `/Users/jaeger/Documents/GitHub/AgentSkills`. It was inspected as a source/discovery fallback; the installed project package is the artifact-validation authority for this pack. Its newer authoring wording does not silently change the installed schema. The canonical milestone schema copied into this pack is unchanged.

## Historical Library design

The exact Library file `FindInMedia_vision_technical_design.md` was resolved and its first 120 lines read, sufficient to verify naming and historical stack. It was created 6 June 2026; size 53,854 bytes; `library_file_id` `libfile_b0da350e90fc8191af12ba10e43b73ef`, `file_id` `file_00000000f3a471fd831661fdb067ecf8`, Library path `/FindInMedia_vision_technical_design.md`; no concrete version ID was supplied by Library. The file remains unchanged.

Its Rust/SQLite+FTS5, CLI-first/Tauri-later handoff is historical context. Current integration follows observed C++/Qt code and settled rewrite RFCs. No claims were inferred from unread sections of that Library file, and no unrelated project's RFC convention was adopted.

## A01 code recheck

At amendment baseline f274ef32a76fcdaa13c9af895c041f214c0cd938, active Qt `src/application/src/media_tools.cpp` accepts canonical single-video URLs, passes `--no-playlist` and `--skip-download`, and limits caption execution to 90 seconds. Legacy `crates/fim-ingest/src/youtube.rs` and the Rust CLI contain collection imports; these are behavioral reference only. Bounded channel/playlist source resolution and media acquisition are required additions to Qt, not existing verified Qt functionality.
