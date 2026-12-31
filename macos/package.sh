#!/bin/bash
set -euo pipefail
build=${1:?build directory}
dest=${2:?preview zip}
root=$(cd "$(dirname "$0")/.." && pwd)
stage=$(mktemp -d "${RUNNER_TEMP:-$TMPDIR}/alpha.XXXXXXXX")
ditto "$build/Alpha RAW Viewer.app" "$stage/Alpha RAW Viewer.app"
ditto "$root/docs/licenses" "$stage/licenses"
cp "$root/LICENSE" "$root/macos/README.md" "$stage/"
cp "$build/archives/LibRaw-202611-source.zip" "$stage/licenses/libraw/"
sed -e '/^| \[SQLite/,$d' -e 's/libraw.dll/libraw.dylib/g' "$root/docs/third-party.md" > "$stage/third-party.md"
cat >> "$stage/third-party.md" <<'NOTICE'

LibRaw is distributed under the CDDL 1.0 option. The unmodified sources
are included in licenses/libraw/LibRaw-202611-source.zip. See macos/codecs.cmake
in the macos branch for the C++ build settings. The shared library is in
Alpha RAW Viewer.app/Contents/Frameworks.
NOTICE
ditto -c -k --sequesterRsrc "$stage" "$dest"
