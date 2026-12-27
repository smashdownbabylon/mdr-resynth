#!/usr/bin/env bash
# MDR Resynth for desktop DAWs: VST3 plugins for macOS (universal), Windows (x86_64) and Linux (x86_64 and aarch64), from a Mac.
#   desktop/build_desktop.sh [mac] [win] [linux]     none = all; -> build/vst3/{macOS,Windows,Linux}/MDR Resynth.vst3
#   desktop/build_desktop.sh package                 all, zipped -> build/vst3/MDR-Resynth-<version>-Desktop-VST3.zip
# Needs third_party/ and build/venv (README, "Build"; the Zig in it builds Windows and Linux), the Xcode command line tools for
# macOS, and for Linux the X11 headers in third_party/{libx11,xorgproto} (THIRD_PARTY_REVISIONS.txt).
set -euo pipefail
cd "$(dirname "$0")/.."
VERSION="${VERSION:-0.9.2}"
MV=third_party/mpc-vst-plugins; PY="${PY:-$PWD/build/venv/bin/python}"; OUT=build/vst3; NAME="MDR Resynth"
PKG=""; [ "${1:-}" = package ] && { PKG=1; shift; }
[ $# -gt 0 ] || set -- mac win linux
mkdir -p "$OUT/gen"
"$PY" "$MV/tools/gen_vst.py" vst.json --params-h >/dev/null
sed "s/^#define PLUG_VERSION .*/#define PLUG_VERSION $(( 10#$(echo "$VERSION" | tr -d .)0 ))/" build/params.h > "$OUT/gen/params.h"
"$PY" desktop/patch_wrap.py "$MV/wrapper" "$OUT/gen"   # copies, so vst3_wrap.c's #include "vst3_editor.c" finds desktop/'s
SRC="src/mdr_engine.c src/mdr_vst.c src/mdr_ui.c src/mdr_gfx.c src/mdr_overlay.c src/mdr_browse.c src/mdr_preset.c desktop/mdr_page.c"
CF="-O2 -DNDEBUG -std=gnu11 -fvisibility=hidden -ffp-contract=off -DMDR_UI -DMDR_NO_OVERLAY -DMPC_DESKTOP=1 -I$OUT/gen -Idesktop -Isrc -I$MV/wrapper -Ithird_party/dr_libs"
zcc() { "$PY" -m ziglang cc "$@"; }

resources() {   # <bundle>
  mkdir -p "$1/Contents/Resources/Loops" "$1/Contents/Resources/licenses"
  "$PY" tools/make_test_loop.py "$1/Contents/Resources/Loops/MDR Test Beat 120 bpm.wav" >/dev/null
  "$PY" tools/make_factory_presets.py "$1/Contents/Resources/Presets" >/dev/null
  cp LICENSE "$1/Contents/Resources/licenses/"; cp licenses/fonts/vt323/OFL.txt "$1/Contents/Resources/licenses/VT323-OFL.txt"
  cp "$MV/LICENSE" "$1/Contents/Resources/licenses/mpc-vst-plugins-LICENSE"
}
objects() {   # <system> <compiler words...>: the shared sources and the wrapper, into $OUT/obj/<system>
  local o="$OUT/obj/$1"; rm -rf "${OUT:?}/obj/${1:?}"; mkdir -p "$o"; shift
  for f in $SRC; do "$@" $CF -w -c "$f" -o "$o/$(basename "$f" .c).o"; done
  "$@" $CF -Wall -Wno-unknown-pragmas -Wno-unused-function -DVST3_EDITOR -include desktop/plugin_dir_desktop.h -c "$OUT/gen/vst3_wrap.c" -o "$o/vst3_wrap.o"
}
mac() {
  local B="$OUT/macOS/$NAME.vst3" O="$OUT/obj/mac" A="-arch arm64 -arch x86_64 -mmacosx-version-min=11.0"
  rm -rf "${OUT:?}/macOS"; mkdir -p "$B/Contents/MacOS"
  objects mac clang $A
  clang $A -O2 -fvisibility=hidden -Wall -Wextra -fobjc-arc -Idesktop -c desktop/mdr_view_mac.m -o "$O/view.o"
  printf '_GetPluginFactory\n_bundleEntry\n_bundleExit\n' > "$O/exports"
  clang $A -bundle -Wl,-exported_symbols_list,"$O/exports" "$O"/*.o -framework Cocoa -o "$B/Contents/MacOS/$NAME"
  strip -x "$B/Contents/MacOS/$NAME"
  printf 'BNDL????' > "$B/Contents/PkgInfo"
  sed "s/@VERSION@/$VERSION/" desktop/Info.plist > "$B/Contents/Info.plist"
  resources "$B"
  codesign --force --sign "${CODESIGN_ID:--}" "$B" 2>/dev/null; codesign --verify --strict "$B"
  echo "-> $B ($(lipo -archs "$B/Contents/MacOS/$NAME"))"
}
win() {
  local B="$OUT/Windows/$NAME.vst3" O="$OUT/obj/win" T="-target x86_64-windows-gnu -mcpu=x86_64 -fno-sanitize=undefined"
  rm -rf "${OUT:?}/Windows"; mkdir -p "$B/Contents/x86_64-win"
  objects win zcc $T -include desktop/win_compat.h
  zcc $T $CF -Wall -Wno-unused-function -include desktop/win_compat.h -c desktop/mdr_view_win.c -o "$O/view.o"
  zcc $T -O2 -Wall -c desktop/win_compat.c -o "$O/win_compat.o"
  zcc $T -shared -s "$O"/*.o -lgdi32 -luser32 -lshell32 -lole32 -luuid -o "$O/$NAME.dll"
  cp "$O/$NAME.dll" "$B/Contents/x86_64-win/$NAME.vst3"
  resources "$B"; echo "-> $B"
}
linux() {
  local B="$OUT/Linux/$NAME.vst3" a X="-isystem third_party/libx11/include -isystem third_party/xorgproto/include"
  rm -rf "${OUT:?}/Linux"
  printf '{ global: GetPluginFactory; ModuleEntry; ModuleExit; local: *; };\n' > "$OUT/gen/exports.map"
  for a in x86_64 aarch64; do
    local O="$OUT/obj/linux-$a" T="-target $a-linux-gnu.2.31 -mcpu=$([ $a = x86_64 ] && echo x86_64 || echo generic) -fPIC -fno-sanitize=undefined"
    mkdir -p "$B/Contents/$a-linux"
    objects "linux-$a" zcc $T
    zcc $T $CF $X -Wall -Wno-unused-function -c desktop/mdr_view_x11.c -o "$O/view.o"
    mkdir -p "$O/stub"; zcc $T -shared -Wl,-soname,libX11.so.6 desktop/x11_stub.c -o "$O/stub/libX11.so"
    zcc $T -shared -Wl,--no-undefined -Wl,--version-script="$OUT/gen/exports.map" -Wl,-s "$O"/*.o -L"$O/stub" -lX11 -lm -ldl -lpthread -o "$B/Contents/$a-linux/$NAME.so"
  done
  resources "$B"; echo "-> $B"
}
for t in "$@"; do "$t"; done
if [ -n "$PKG" ]; then
  Z="MDR-Resynth-$VERSION-Desktop-VST3"; rm -rf "${OUT:?}/${Z:?}" "${OUT:?}/${Z:?}.zip"; mkdir -p "$OUT/$Z"
  cp -R "$OUT/macOS" "$OUT/Windows" "$OUT/Linux" LICENSE "$OUT/$Z/"
  sed "s/@VERSION@/$VERSION/" desktop/INSTALL.txt > "$OUT/$Z/README.txt"
  (cd "$OUT" && zip -qrX "$Z.zip" "$Z"); shasum -a 256 "$OUT/$Z.zip"
fi
