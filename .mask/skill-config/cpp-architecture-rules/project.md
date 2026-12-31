# FindInMedia: cpp-architecture-rules

- Entry point: `scripts/verify_architecture_boundaries.py --root . --gate
  architecture|core` (CTest rows `architecture_boundaries` and
  `core_dependency_boundary`, target `check_boundaries`). It refuses (exit 2)
  Python older than 3.13 and an engine whose files are not the payload
  `.mask.lock.json` pins.
- Rules: `scripts/architecture_boundaries/`. `core.py` is the core gate
  (deterministic `src/core`: no Qt, SQLite, filesystem, process, network,
  clock, thread, randomness, ML or ASR; `fim_core` links nothing and compiles
  only `src/core`). `architecture.py` is the architecture gate (Qt adapter
  performs no I/O and never includes persistence headers; SQLite stays in
  `src/adapters/sqlite`; `QProcess` only in the named host process owners; no
  POSIX process launch or network stack; code signatures and the exchange of
  the installed app only in `src/adapters/update`; no string streams in first-party C++;
  ONNX Runtime usage reporting is turned off before the runtime starts;
  CPM packages and downloads carry SHA-256 pins; CMake link ownership per
  layer target).
- Rules are native, not a port: there was no earlier gate to stay equal to
  beyond the retired `scripts/check_architecture.py`, whose checks they cover.
  Code-shape rules read `bare` (strings emptied) or `code` (includes, whose
  quoted paths are literals, anchored at line start).
- Contracts: `tests/scripts/core_boundary_tests.py` and
  `tests/scripts/architecture_boundary_tests.py`, in process through
  `tests/scripts/boundary_checker_support.py`. Every case runs with and
  without the prefilter and must agree. A full run fails on any rule no case
  fires (no exemptions are declared). CTest rows `core_boundary_contract` and
  `architecture_boundary_contract`.
- A new rule needs a firing case and a hostile quiet case (the effect named
  in a comment, a string, a raw string or after an unterminated comment).
