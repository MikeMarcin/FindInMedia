"""FindInMedia's declared architecture rules for the cpp-architecture-rules engine.

``core`` keeps the deterministic core free of effects. ``architecture`` keeps
each effect inside its owning layer and checks CMake link ownership, CPM hash
pins and string formatting discipline.
"""

from . import architecture, core

GATES = {
    "architecture": architecture.build,
    "core": core.build,
}
