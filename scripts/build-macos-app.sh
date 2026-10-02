#!/usr/bin/env bash
set -euo pipefail

fim_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
fim_preset=dev
case "${1:-}" in
    "") ;;
    --release) fim_preset=release ;;
    *) echo "Usage: $0 [--release]" >&2; exit 2 ;;
esac
if [[ "$(uname -s)" != Darwin ]]; then
    echo "Use the CMake install workflow on this platform." >&2
    exit 2
fi
cd "$fim_root"
cmake --preset "$fim_preset"
cmake --build --preset "$fim_preset"
cmake --install "build/$fim_preset" --prefix "$fim_root/build/package/$fim_preset"
echo "Built $fim_root/build/package/$fim_preset/findinmedia.app"
