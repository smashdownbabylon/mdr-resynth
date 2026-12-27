#!/usr/bin/env bash
# The desktop VST3's tests on the Mac (Windows and Linux: run_desktop_remote.sh): page logic (ASan/UBSan), the framework's VST3 host test, and a Mac host with the real window.
# Build first: desktop/build_desktop.sh mac. Uses a throwaway folder in place of ~/Music/MDR Resynth.
set -euo pipefail
cd "$(dirname "$0")/.."
B="build/vst3/macOS/MDR Resynth.vst3"; T=build/vst3-test; MV=third_party/mpc-vst-plugins
rm -rf "${T:?}"; mkdir -p "$T"/{h1,h2,h3,shots}
clang -std=gnu11 -O1 -g -w -fsanitize=address,undefined -DMDR_UI -DMPC_DESKTOP=1 -Idesktop -Isrc -I$MV/wrapper -Ithird_party/dr_libs -o "$T/page" \
  tests/test_desktop_page.c desktop/mdr_page.c src/mdr_{engine,vst,ui,gfx,overlay,browse,preset}.c
MDR_HOME="$PWD/$T/h1" "$T/page" "$B/Contents/Resources"
sed 's/"ModuleEntry"/"bundleEntry"/; s/"ModuleExit"/"bundleExit"/; s/X11EmbedWindowID/NSView/g' "$MV/tools/vst3_host_test.c" > "$T/vst3_host_test.c"
clang -std=gnu11 -O1 -w -I$MV/wrapper -o "$T/host" "$T/vst3_host_test.c"
MDR_HOME="$PWD/$T/h2" "$T/host" "$B/Contents/MacOS/MDR Resynth"
clang -arch arm64 -arch x86_64 -fobjc-arc -O1 -Wall -I$MV/wrapper -o "$T/mac" tests/test_desktop_host.m -framework Cocoa
for a in ${ARCHS:-arm64 x86_64}; do echo "== $a"; MDR_HOME="$PWD/$T/h3" arch -$a "$T/mac" "$B" "$T/shots"; done
