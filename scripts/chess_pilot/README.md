# Chess qualification prototype

This isolated Python prototype accepts supplied pixels and original PTS. It
does not compose the application's decoder, jobs, retained index or publisher.
The deterministic C++ core gains no dependency on OpenCV, Pillow, NumPy or Qt.

`templates.py` authors 26 geometric templates: empty light/dark squares and
all twelve piece/color classes on both backgrounds. They use no fonts, remote
models, video crops or traced third-party artwork. `adapter.py` applies a
versioned manually selected square crop, resolves at most three candidates per
square, preserves unknown orientation/state and abstains on ambiguous pixels.
It permits at most two available tracks and requires explicit selection when
both are supplied. Whole-board confidence remains unknown and publication is
disabled. The artwork's appearance does not certify the video piece set.
Color alone retains an overlay flag without rejecting a directly matching
visible glyph. A strongly uniform colored border can support one explicit
template background-color variant. Only template background pixels change;
observed pixels and template foreground pixels remain unchanged and the full
square comparison retains the same distance/margin limits. Destructive colored
residuals, foreground RGB conflicts and flat full-square cover remain unknown;
a tinted empty-template match cannot establish a glyph hidden by opaque cover.

`rules.py` uses only the Python standard library. Full explicit orthodox FEN
anchors, consistent hidden fields and a unique independently observed single
legal ply are necessary for propagation. A repeated placement, reset, gap or
unexplained jump retains unknown state. Literal en-passant targets are retained,
including targets with no available capture. No engine or network is loaded.

Run the portable original rules fixtures with:

```sh
python3 tests/cpp/chess_rules_test.py
```

The separate adapter qualification requires an independently qualified local
OpenCV runtime plus Pillow and NumPy. It installs or downloads nothing:

```sh
python3 -m scripts.chess_pilot.qualify \
  --opencv-runtime /absolute/qualified/runtime \
  --output /tmp/private-chess-qualification
```

The optional `--development-root`, `--gold` and `--full-scout` switches are for
the frozen pilot's private source0/source1 samples. Source2 is excluded before
gold deserialization and its image directory is never opened. Keep generated
development labels, predictions and imagery outside Git. Pin source hashes,
actual source/working geometry, template/code/dependency hashes and calibration
before any separately authorized holdout evaluation.

The 2026-10-08 development attempt failed to recover complete boards. Both
synthetic geometry configurations pass focused contract checks; these are not
real layout accuracy, full resource/lifecycle proof or pilot acceptance. See
the repository's chess closeout and private verification checkpoint for exact
denominators, notices, hashes and remaining qualification work.

`Adapter` can also receive an explicitly identified, permission-qualified RGB
template dictionary. It loads no files itself, rejects malformed banks and
requires every piece/color class plus both empty backgrounds. Unobserved
class/background pairs are omitted and reported; no other class or original
artwork silently fills them. The owner-approved 2026-10-09 experiment uses
source0/source1 crops only in private local storage. Those assets must remain
outside Git, distributed builds and uploads. Fixed development diagnostics do
not establish a publication threshold or heldout accuracy.

The subsequent visible-tint regression passes on original artwork. The frozen
private crop bank does not support the strict uniform-background variant, so
the same development replay has unchanged real-footage predictions and zero
three-sample/one-second stable runs. Newly inspected frozen-gold point conflicts
are recorded separately without replacing sealed labels. See the closeout for
the raw comparisons, source reinspection and remaining technical work.

An identified `template_support` dictionary may accompany a private bank. Each
boolean 48×48 mask protects directly observed glyphs, antialias fringes and other
nonbackground marks; all template keys need a mask, and empty masks contain no
glyph. The caller supplies its reviewed provenance and `support_id`. The adapter
uses an inset ring for decoded background color and compares an explicit
background variant while preserving every protected template byte and every
observed byte. Neutral, contrasting glyph cores identify destructive foreground
color conflicts; antialias mixtures still contribute to the unchanged full-square
distance. Uniform-cover and drag rejection remain active.

A connected interior grayscale residual also prevents an empty result from
winning solely through a small full-square average error. This guard returns
unknown; it does not infer a piece behind a pointer or replace hidden pixels.
Small, explicit `Layout.coordinate_label_regions` may exclude measured file/rank
lettering from this auxiliary empty guard. Regions use `(row, col, x, y, w, h)`
in the normalized 48-pixel square, have bounded per-square area, and never remove
pixels from the full template comparison or the foreground cover check.
Source masks and source regressions remain private, while quantized-background,
antialias, cover and residual regressions use the original authored artwork in
`qualify.py`. The source-audited conflict subset and conditional frozen-label
comparisons are separate development diagnostics, not overall accuracy evidence.

`refinement.py` is a standard-library-only planner and gate for private review
occurrences. `plan` merges unique actual-PTS 10 Hz requests around candidate
changes, including candidate interiors and bounded two-second context, and
clamps requests to an admitted source segment. A clock that cannot represent
the requested grid, missing samples, conflicting duplicate PTS, configuration
drift, cancellation or exhausted budgets return a typed refusal. `retain`
requires all 64 known squares, one orientation, no motion or occlusion, and
agreement throughout each retained dense subrun. Any contrary or unknown sample
breaks the chain; support needs at least three samples and a 1,000-ms span.
Adjacent agreement can collapse only within the same track and episode. Hidden
game fields remain unknown, and publication stays disabled.

Run its original temporal fixtures without OpenCV or footage:

```sh
python3 tests/cpp/chess_refinement_test.py
```

The bounded development replay uses the frozen template input transform:
original YUV crop, ffmpeg scale to 400 pixels, RGB output, then the unchanged
adapter's 48-pixel square normalization. Native source crops remain available
for direct source review; substituting their different RGB resize path silently
changes classifier input. The three focal candidates produced two source-verified
private retained review artifacts after actual 10 Hz classification. Classifier
support boundaries can be conservative unknown boundaries, so they do not
generally establish source-placement onset/end. This prototype composes no
production decoder job, C++/SQLite retained index, publisher or full-corpus
refinement pipeline; it gives no guarantee between sampled source frames.


## Public local composition (2026-10-09)

The prototype modules above are now composed by public `chess extract MANIFEST`
and `chess extract-status --run JOB_UUID`. The version 1 manifest pins source bytes,
original time mapping, qualified local runtime/templates/masks and two layout
configurations. Identical manifests resume cumulative checkpoints; unavailable or
changed assets/configurations stop. The baseline remains uncalibrated/review-only.

FIMC schema 1 adds immutable extraction samples/checkpoints. New runs atomically
declare `bounded-zlib-json-and-candidate-ref-v1` in their immutable header; unknown
capabilities reject before journal/schema writes. Legacy inline M1 rows remain
readable, without promising older binary forward compatibility. SQLite owns codec
invocation through composition-provided callbacks. Existing Qt compression and
qualified system zlib 1.2.12decode typed version 1 envelopes into a fixed≤16 KiB
buffer, checking≤12 KiB compressed input, length/consumption and SHA-256. Core and
SQLite-only builds have no Qt/zlib dependency. Candidate references bind immutable
job fingerprint/source/run/track/integerPTS/hash; review/query hydrate exact scores
and literal unknown squares. Corrections preserve original measurements and reject
foreign references before writes. The closeout records low coverage and the pending
label-separation obligation.
