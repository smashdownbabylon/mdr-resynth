#!/usr/bin/env bash
# The MPC Sample page (src/mdr_vst2_entry.c) in a test host: tests/test_sample_screen.c under address/undefined and
# thread sanitizers. Needs build/params.h from ./build_xl_aarch64.sh; pictures of the page go to build/cmp/shots (PPM).
set -euo pipefail
cd "$(dirname "$0")/.."
W=third_party/mpc-vst-plugins/wrapper PY="${PY:-$PWD/build/venv/bin/python}"
P="$PWD/build/cmp/plug" C="$PWD/build/cmp/card/Loops/Breaks"
mkdir -p build/cmp/inc; { cat build/params.h; echo "#define MODULE_DIR \"$P/Loops\""; } > build/cmp/inc/params.h
rm -rf "$P" build/cmp/shots build/cmp/card; mkdir -p "$P/Loops" build/cmp/shots "$C"
"$PY" tools/make_test_loop.py "$P/Loops/MDR Test Beat 120 bpm.wav"
cp "$P/Loops/MDR Test Beat 120 bpm.wav" "$C/My Break 120 bpm.wav"
for i in $(seq 1 12); do cp "$P/Loops/MDR Test Beat 120 bpm.wav" "$C/Some loop $i 120 bpm.wav"; done
printf 'loops=%s\npresets=%s\n' "$PWD/build/cmp/card/Loops" "$PWD/build/cmp/user" > "$P/mdr_paths.conf"
"$PY" tools/make_factory_presets.py "$P/Presets"
I="-Ibuild/cmp/inc -Isrc -I$W -Ithird_party/dr_libs -w -std=gnu11 -g"
for s in address,undefined thread; do
  cc $I -O1 -fsanitize=$s -fvisibility=hidden -DMDR_UI -shared -fPIC -o "$P/mdr.so" src/mdr_vst2_entry.c src/mdr_vst.c \
     src/mdr_engine.c src/mdr_ui.c src/mdr_gfx.c src/mdr_overlay.c src/mdr_browse.c src/mdr_preset.c -lm -lpthread
  cc $I -O1 -fsanitize=$s -o build/cmp/tss tests/test_sample_screen.c -lm
  rm -rf build/cmp/user; echo "== $s"; build/cmp/tss "$P/mdr.so" build/cmp/shots
done
