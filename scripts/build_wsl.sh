#!/usr/bin/env bash
set -euo pipefail
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
cd "$ROOT"

cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build -j"$(nproc)"
./build/gen_demo_samples data/samples config/templates
ctest --test-dir build --output-on-failure
./build/inspector_ui --config config/inspector.json --headless --dump-ui docs/ui_preview.png
echo "=== WSL build & all tests passed ==="
