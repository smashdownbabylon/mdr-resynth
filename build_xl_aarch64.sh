#!/usr/bin/env bash
# MDR Resynth: AArch64 build + plugin folder packages for the MPC XL ("VST2 Plugins", MPC OS >= 3.10.1) and the MPC Sample (Melodee).
#   VERSION=0.1.0 ./build_xl_aarch64.sh   -> build/aarch64/<so>, build/package-xl/<plugin folder>/, build/package-sample/<plugin folder>/
# Target per inMusic SDK docs/plugin-folder-format.md: aarch64-linux-gnu, glibc symbols <= 2.39 (2.31 used),
# deps only libc/libm/libpthread/libdl, exports only VSTPluginMain. Toolchain: build/venv (zig 0.17.1, pillow, numpy, pyelftools):
#   python3 -m venv build/venv && build/venv/bin/pip install pillow numpy ziglang==0.17.1 pyelftools
set -euo pipefail
cd "$(dirname "$0")"
MPC_VST="$PWD/third_party/mpc-vst-plugins"
PY="${PY:-$PWD/build/venv/bin/python}"
ZIG="${ZIG:-$PY -m ziglang}"
VERSION="${VERSION:?set VERSION, e.g. 0.1.0}"
NAME="helmz.stu - VST - MDR Resynth"
SO=mdr-resynth-arm64.so
mkdir -p build/tools build/aarch64
"$PY" tools/gen_params.py
# the skin layout and card table come from the screen's own cards (src/mdr_ui.c)
cc -std=gnu11 -O1 -Isrc -o build/tools/gen_layout tools/gen_layout.c src/mdr_ui.c src/mdr_gfx.c src/mdr_engine.c src/mdr_overlay.c src/mdr_browse.c src/mdr_preset.c -lm
build/tools/gen_layout layout.conf build/ui_cards.json
[ -x build/tools/shadow_art ] || cc -O2 -w -I"$MPC_VST/tools/vendor/force-shadow/tools" -x c -o build/tools/shadow_art "$MPC_VST/tools/shadow_art.c" -lm
rm -rf build/skin build/params.h build/pluginlist-entry.xml
SHADOW_ART="$PWD/build/tools/shadow_art" "$PY" "$MPC_VST/tools/gen_vst.py" vst.json > build/gen_vst.log 2>&1 || { cat build/gen_vst.log; echo "gen_vst failed" >&2; exit 1; }
[ -f build/params.h ] && [ -d "build/skin/$NAME/Plugin Skins" ]
TGT="-target aarch64-linux-gnu.2.31 -mcpu=generic -ffp-contract=off"
COMMON="-O2 -fPIC -fvisibility=hidden -ffunction-sections -fdata-sections -DNDEBUG -DMDR_UI -w -std=gnu11"
[ "${MDR_TRACE:-0}" = 1 ] && COMMON="$COMMON -DWRAP_TRACE"   # diagnostic build: host input trace to /tmp/mdr_input.log (src/mdr_vst.c)
rm -f build/aarch64/*.o build/aarch64/$SO
OBJS=""
for f in src/mdr_engine.c src/mdr_vst.c src/mdr_ui.c src/mdr_gfx.c src/mdr_overlay.c src/mdr_browse.c src/mdr_preset.c src/mdr_vst2_entry.c; do   # mdr_vst2_entry.c includes the wrapper
  o="build/aarch64/$(basename "$f" .c).o"
  $ZIG cc $TGT $COMMON -Ibuild -Isrc -I"$MPC_VST/wrapper" -Ithird_party/dr_libs -c "$f" -o "$o"
  OBJS="$OBJS $o"
done
printf '{\n  global: VSTPluginMain;\n  local: *;\n};\n' > build/aarch64/exports.map
$ZIG cc $TGT -shared -fPIC -Wl,--no-undefined -Wl,--version-script=build/aarch64/exports.map -Wl,--gc-sections -Wl,-s $OBJS -lm -ldl -lpthread -o build/aarch64/$SO
"$PY" tools/check_elf_xl.py build/aarch64/$SO
PKG="build/package-xl/$NAME"
rm -rf build/package-xl && mkdir -p "$PKG/Loops"
cp -r "build/skin/$NAME/." "$PKG/"
cp build/aarch64/$SO "$PKG/"
printf '# MDR Resynth loop folders (one loops= line each, searched in order, then this plugin'"'"'s own Loops folder)\nloops=/nvme/MPC Documents/MDR Resynth/Loops\n# your presets (default /nvme/MPC Documents/MDR Resynth/Presets)\n#presets=/nvme/MPC Documents/MDR Resynth/Presets\n' > "$PKG/mdr_paths.conf"
"$PY" tools/make_test_loop.py "$PKG/Loops/MDR Test Beat 120 bpm.wav"
"$PY" tools/make_factory_presets.py "$PKG/Presets"
cat > "$PKG/plugin.json" <<JSON
{
  "name": "MDR Resynth",
  "manufacturer": "helmz.stu",
  "version": "$VERSION",
  "format": "vst2",
  "kind": "instrument",
  "uid": "MdRs",
  "category": "Synth",
  "numInputs": 0,
  "numOutputs": 2,
  "file64": "$SO",
  "description": "MDR Resynth $VERSION: modulation-driven rhythmic resynthesis instrument."
}
JSON
printf '<?xml version="1.0" encoding="utf-8"?>\n<plugincontent version="1.0">\n    <version>%s.0</version>\n    <uiversion>0.1.0.0</uiversion>\n</plugincontent>\n' "$VERSION" > "$PKG/version.xml"  # uiversion must stay 0.1.0.0: MPC refuses a higher one ("update software")
echo "-> $PKG"
# the same plugin for the MPC Sample in Melodee: loop and preset folders on the card, XL overlay off
SPKG="build/package-sample/$NAME"
rm -rf build/package-sample && mkdir -p build/package-sample && cp -R "$PKG" "$SPKG"
printf '# MDR Resynth on the MPC Sample (Melodee): loop folders, searched in order, then this plugin'"'"'s own Loops folder\nloops=/media/MPC Sample/Melodee/MDR Resynth/Loops\npresets=/media/MPC Sample/Melodee/MDR Resynth/Presets\n' > "$SPKG/mdr_paths.conf"
: > "$SPKG/overlay.off"
echo "-> $SPKG"
