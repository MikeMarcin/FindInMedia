# Pack-local glossary

| Term | Meaning |
|---|---|
| Observation | A source-time board measurement, with raw candidates/evidence and possible unknowns |
| Piece placement | Occupancy, color and piece type on all 64 canonical squares; independent of hidden legal state |
| Exact legal-state match | Equality of placement, side-to-move, castling and literal en-passant target under the pilot's strict policy; excludes counters |
| Six-field FEN identity | Equality of all six supported FEN fields, including counters |
| Placement match | Equality of a complete validated placement; does not assert legal-state equality |
| Related match | A declared tag/text relation; does not assert board equality |
| Dwell / occurrence | One temporal appearance of a stable board in one episode; separated returns remain distinct |
| Segment | An explicitly selected bounded interval of a source |
| Episode / branch | A local temporal context within a segment; continuity and purpose require evidence |
| Board track | One visible board region within a layout; multiple visible boards are not merged |
| Revisit | A new occurrence linked to a previously observed state, without an invented move |
| Gold | Manually inspected source labels, frozen independently of extractor predictions |
| Confidence | A named score/evidence level with calibration status; never automatically a probability |
| Published generation | One atomically visible, versioned query projection of retained records |

Existing caption terms `Media`, `Cue`, `Passage` and `ResultKey` keep their live meanings. A chess source or occurrence is not silently a caption media row/cue. This glossary is proposed for the pack only; no live glossary has been created or changed.
