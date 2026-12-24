---
schema: "implement-rfc.card.v1"
id: "FIM-0048"
title: "Return every moment, where the words are said together"
status: "Done"
rfcs: ["RFC-FIM-0047"]
depends_on: ["FIM-0047"]
closeout_for: ["RFC-FIM-0047"]
metadata: {"milestone_plan":{"id":"every-moment","path":"docs/rfcs/plans/every-moment/milestone-plan.json"}}
acceptance: [{"criterion":"AC01","outcome":"pass","revision":"76f94b988a7da666f3fb252d0ecbafb980e60c9e","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/every-moment/verification.md — 640 randomized checks against the baseline: 987 spoken moments before, 1,412 now, none lost and none wrong. Limited searches fill breadth first."}},{"criterion":"AC02","outcome":"pass","revision":"76f94b988a7da666f3fb252d0ecbafb980e60c9e","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/every-moment/verification.md — Words said together open first, including when more passages match than a search may examine. Every passage that matched still yields a result."}},{"criterion":"AC04","outcome":"pass","revision":"76f94b988a7da666f3fb252d0ecbafb980e60c9e","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/every-moment/verification.md — Desktop test: 160 marks beside a 100-row list, reached by click and arrow keys, and several marked words in an excerpt."}},{"criterion":"AC05","outcome":"pass","revision":"76f94b988a7da666f3fb252d0ecbafb980e60c9e","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/every-moment/verification.md — Final build: 28 passed, 1 optional skip, both architecture gates, cancellation tests, clang-format and clang-tidy 22 clean. Search times against the baseline reported, including the one slower case."}}]
---

# Return every moment, where the words are said together

Cover AC01, AC02, AC04 and AC05. Decide moments in the core, observe occurrences in the SQLite adapter and present them natively. Close RFC-FIM-0047.

RFC_BASE_SHA: `6c80f0004af8860eb0d6ba413229978cbda1e3d7`.
