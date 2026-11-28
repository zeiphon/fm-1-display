#!/usr/bin/env bash
# Run Patternflow's own source checks with the fm1-mirror edition composed
# onto vendor/patternflow, then take it out again:
#   check_boundaries.py  no core file may name anything of a feature's
#   check_sources.py     no mangled string literals or raw control bytes
set -euo pipefail
cd "$(dirname "$0")/.."
ROOT="$PWD"

CORE="$ROOT/vendor/patternflow"
FEATURES="$CORE/firmware/patternflow/features"
cleanup() { rm -rf "$FEATURES/fm1mirror" "$FEATURES/features_local.h" "$FEATURES/overrides.h"; }
trap cleanup EXIT

cp -r src/patternflow/features/fm1mirror "$FEATURES/fm1mirror"
cp src/patternflow/bundles/fm1mirror/*.h "$FEATURES/"
PY="${PF_PYTHON:-python3}"
# (in a subshell: the trap above must still find the files by their paths)
(
  cd "$CORE"
  "$PY" firmware/toolchain/check_boundaries.py
  "$PY" firmware/toolchain/check_sources.py
)
