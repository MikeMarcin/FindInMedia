"""Shared in-process support for the architecture boundary contract tests.

Puts the pinned engine and FindInMedia's rule modules on ``sys.path`` (after
the gate's own pin check) and runs each case through ``harness.run_check``
twice, with and without the prefilter, so both paths stay equivalent.
"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPOSITORY = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPOSITORY / "scripts"))

import verify_architecture_boundaries as gate  # noqa: E402

_PROBLEM = gate.engine_problem()
if _PROBLEM is not None:
    sys.stderr.write(f"boundary contract: {_PROBLEM}\n")
    raise SystemExit(2)
sys.path.insert(0, str(gate.ENGINE_SCRIPTS))

from cpp_architecture_rules import harness  # noqa: E402


class BoundaryContract(unittest.TestCase):
    """Base for a gate's contract. Subclasses set ``build`` and ``clean``.

    ``clean`` is a minimal tree on which the gate passes; each case overlays
    files onto it. A full run fails when a registered rule fires in no case.
    """

    build = None
    clean: dict[str, str] = {}
    exemptions: dict[str, str] = {}
    coverage: harness.Coverage

    @classmethod
    def setUpClass(cls) -> None:
        cls.coverage = harness.Coverage()

    def run_tree(self, overlay: dict[str, str]):
        files = {**self.clean, **overlay}
        files = {path: text for path, text in files.items() if text is not None}
        results = [
            harness.run_check(type(self).build, files, prefilter=prefilter, coverage=self.coverage)
            for prefilter in (True, False)
        ]
        fast, slow = results
        self.assertEqual(
            sorted((v.rule, v.message) for v in fast.result.violations),
            sorted((v.rule, v.message) for v in slow.result.violations),
            "prefilter changed the result",
        )
        return fast

    def assert_fires(self, overlay: dict[str, str], *rules: str) -> None:
        result = self.run_tree(overlay)
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertEqual(set(rules), result.result.fired, result.stderr)

    def assert_quiet(self, overlay: dict[str, str]) -> None:
        result = self.run_tree(overlay)
        self.assertEqual(result.returncode, 0, result.stderr)

    @classmethod
    def tearDownClass(cls) -> None:
        # Only a full run proves coverage; a filtered run checks its cases alone.
        if getattr(cls, "_full_run", True):
            problems = cls.coverage.uncovered(cls.build(), cls.exemptions)
            if problems:
                raise AssertionError("uncovered rules:\n" + "\n".join(problems))


def main() -> None:
    filtered = any(not argument.startswith("-") for argument in sys.argv[1:])
    for subclass in BoundaryContract.__subclasses__():
        subclass._full_run = not filtered
    unittest.main(verbosity=1)
