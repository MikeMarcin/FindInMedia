# Fixture specification and expected proof

All fixtures supplied in this pack are original synthetic specifications. They carry no claim of actual footage extraction or manually labeled Alex boards. [match-cases.json](../fixtures/match-cases.json) defines query semantics; [gold-label.example.json](gold-label.example.json) illustrates annotation shape. Later code must exercise the cases through the real observation importer/query/projector and review, not tests that simply copy the implementation's answers.

## Supplied original cases

| Case family | Expected observation |
|---|---|
| Exact complete state / six-field identity | Same placement+turn+rights+literal EP matches exact; all six fields needed for identity |
| Transposition and counters | `Nf3 d5 g3` and `g3 d5 Nf3` have the same legal state but different halfmove clocks; exact succeeds and six-field identity differs |
| Unknown versus known-none rights | Null castling/EP is unknown, distinct from empty rights/`-`; no exact eligibility from a placement alone |
| Turn/castling/EP conflict | Same visible placement with a known legal-state disagreement is placement-only |
| Noncapturable EP | Literal supported `d6` versus `-` remains distinct under strict-v1 even if legal move sets could agree |
| Orientation / partial square | Unresolved orientation or an unknown square stays review-only; no exact or complete placement assertion |
| Repeated appearances | Contiguous identical samples collapse; a return after a gap/reset retains a separate occurrence and timestamp |
| Reset and correction | A corrected anchor/reset invalidates descendant legal keys and never forces an illegal continuity edge |
| Caption-free / caption stale | Visual query works without dummy captions; stale bindings suppress only explanation context |
| Related tag | A reviewer-declared pawn-structure tag yields an explained related result; same tag does not imply state equality |
| Malformed / unsupported variant | Invalid placement field/clock/variant gets a typed error, without interpreter crash or invented repair |

The two move orders in the transposition example are hand-authored orthodox sequences. Authoring checks verify their fixture syntax and expected counter distinction; legal move replay belongs to the selected rules adapter's later tests.

## Required original rendering/lifecycle fixtures for implementation

Render original 8×8 boards from position values or licensed local templates, not third-party video captures. Include white-bottom and black-bottom orientation, crop/scale shifts, arrows/highlights, one square occluded, moving/dragged piece, two visible board regions and symmetric starting placement with no orientation anchor. Original overlays must not be treated as pieces. Include a variable-rate/offset media timeline and gap/reset sequence; a rules-confirmed continuation, a jump, a revisit with changed rights and a false notation suggestion. Track identity and query keys must be independent of screen layout.

Build a disposable source/DB fault harness for cancellation at each lifecycle stage, process failure, disk/resource limits, source/config drift, schema identity/version mismatch, correction conflict, stale results/cursor and restart. Compare public query results before/after interruptions and repair. Do not use the real user data directory. The fixture expectations link to [index acceptance](../rfcs/RFC-DRAFT-0001-observed-chess-index.md#acceptance) and [pilot acceptance](../rfcs/RFC-DRAFT-0002-pilot-proof.md#acceptance).

## Required real footage fixtures, currently pending

After permitted manual viewing, record exact source intervals and label IDs for: a Caro-Kann line; a Jobava line; an actual sideline branch; a backtrack/return; a reset or discontinuous jump; a stable board with overlay; a non-board/animated interval; and repeated positions at separated useful timestamps. Preserve unknown purpose/hidden state when the evidence does not establish them. Chapter labels alone satisfy none of these requirements. The full counts/splits and scored denominators are defined in [PROTOCOL.md](PROTOCOL.md).

## YouTube source-input proof added by amendment A01

Original controlled tool outputs must cover video/playlist/channel and channel-playlists URLs, explicit watch-plus-list scope, paged/truncated collections, duplicate membership, private/deleted entries, stale membership on resume, acquisition denial/throttle/cancel/crash, byte/temp/time caps and source clock offsets. Run public source resolve/import/scoped query entrypoints; assert no media fetch during discovery and no network query effects. Actual Alex selections still require real source/label evidence.
