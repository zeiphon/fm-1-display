#!/usr/bin/env bash
# Build the Patternflow fm1-mirror edition.
#
#   tools/build-firmware.sh            build; the image lands in build/
#   tools/build-firmware.sh flash [host]
#                                      build, then upload over Wi-Fi to
#                                      http://<host>/update (patternflow.local)
#
# Copies src/patternflow/features/fm1mirror and src/patternflow/bundles/fm1mirror
# into the vendor/patternflow checkout, runs Patternflow's own
# firmware/bundles/build.sh on it, and takes them out again, so the
# submodule is left as it was. Needs PlatformIO (pip install platformio);
# PF_PYTHON names a Python that has it, if `python` does not.
set -euo pipefail
cd "$(dirname "$0")/.."
ROOT="$PWD"

CORE=vendor/patternflow
SKETCH="$CORE/firmware/patternflow"
FEATURES="$SKETCH/features"
BUNDLES="$CORE/firmware/bundles"

if [ ! -f "$SKETCH/patternflow.ino" ]; then
  echo "vendor/patternflow is empty: run  git submodule update --init --depth 1" >&2
  exit 1
fi

# Patternflow's script runs `python -m platformio`. Find a Python that has it
# and put it first on PATH under that name.
SHIM="$(mktemp -d)"
for py in "${PF_PYTHON:-}" python python3; do
  [ -n "$py" ] || continue
  if command -v "$py" >/dev/null && "$py" -m platformio --version >/dev/null 2>&1; then
    # a wrapper, not a symlink: a venv's python only knows it is one from its own path
    printf '#!/bin/sh\nexec "%s" "$@"\n' "$(command -v "$py")" > "$SHIM/python"
    chmod +x "$SHIM/python"
    break
  fi
done
if [ ! -e "$SHIM/python" ]; then
  echo "no Python with PlatformIO found: pip install platformio, or set PF_PYTHON" >&2
  rm -rf "$SHIM"
  exit 1
fi
export PATH="$SHIM:$PATH"

export PF_BUILD_DIR="${PF_BUILD_DIR:-$ROOT/build/pio}"

cleanup() {
  rm -rf "$FEATURES/fm1mirror" "$BUNDLES/fm1mirror" "$SHIM"
}
trap cleanup EXIT

echo "==> composing fm1-mirror onto Patternflow $(git -C "$CORE" describe --tags 2>/dev/null || echo '?')"
rm -rf "$FEATURES/fm1mirror" "$BUNDLES/fm1mirror"
cp -r src/patternflow/features/fm1mirror "$FEATURES/fm1mirror"
cp -r src/patternflow/bundles/fm1mirror "$BUNDLES/fm1mirror"

if [ "${1:-}" = "flash" ]; then
  bash "$BUNDLES/build.sh" fm1mirror flash "${2:-patternflow.local}"
else
  bash "$BUNDLES/build.sh" fm1mirror
fi

VERSION="$(sed -n 's/^#define PF_VARIANT_VERSION *"\(.*\)"/\1/p' src/patternflow/bundles/fm1mirror/overrides.h)"
mkdir -p build
cp "$PF_BUILD_DIR/firmware/firmware.bin" "build/fm1-mirror-$VERSION.bin"
echo ""
echo "==> build/fm1-mirror-$VERSION.bin"
