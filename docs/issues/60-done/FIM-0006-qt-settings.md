---
schema: implement-rfc.card.v1
id: FIM-0006
title: Native settings with durable validated preferences
status: "Done"
rfcs: ["RFC-FIM-0005"]
depends_on: []
priority: P1
platforms: ["mac"]
closeout_for: ["RFC-FIM-0005"]
metadata: {"milestone_plan":{"id":"qt-settings","path":"docs/rfcs/plans/qt-settings/milestone-plan.json"}}
acceptance: [{"criterion":"AC01","outcome":"pass","revision":"d38b9d7bdddc1003d05e9e7766f5172413210430","evidence":{"kind":"observation","detail":"Native single-instance Settings supports Save/Apply, Cancel, draft-only Defaults, native menus/keyboard and accessible feedback; projection-only presentation. See docs/rfcs/evidence/qt-settings-native.json."}},{"criterion":"AC02","outcome":"pass","revision":"d38b9d7bdddc1003d05e9e7766f5172413210430","evidence":{"kind":"observation","detail":"Validated core policy and worker atomic persistence survive restart, preserve state/file on failures and protect unsupported versions; real search bounds, import/export defaults and lead-in playback verified. See docs/rfcs/evidence/qt-settings-native.json."}},{"criterion":"AC03","outcome":"pass","revision":"d38b9d7bdddc1003d05e9e7766f5172413210430","evidence":{"kind":"observation","detail":"Development/core-only/sanitizer tests, installed native course, package signature, documentation, simplification and scoped baseline review pass. See docs/rfcs/qt-settings-closeout.md."}}]
---

# FIM-0006: Native settings with durable validated preferences

## Acceptance

Satisfy AC01–AC03 in [RFC-FIM-0005](../../rfcs/RFC-FIM-0005-qt-settings.md) and all settings milestone exits.

## Durable continuation

RFC_BASE_SHA: `1317f1f868f7fa0c3cfb76f7b5dec5b777b3bbcf`

Mandate: qt-settings-owner-2026-10-02-v1. The owner requested a settings window and prefers direct work. The primary owns implementation, tests, native observation, explicit-path commits and closeout. Preserve the unrelated Rust UI edits. No push or publication.

## Execution record

The native settings milestone is verified at product revision `d38b9d7bdddc1003d05e9e7766f5172413210430`; all checks and installed-app observation are complete. See [closeout](../../rfcs/qt-settings-closeout.md) for evidence, native discoveries, limits and cleanup. No further work remains in this follow-up.
