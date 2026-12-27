#!/usr/bin/env bash
# The Windows and Linux VST3s' tests: Linux x86_64 and Windows (Wine) on an x86_64 Linux machine over ssh, in a screen of
# their own (headless kwin_wayland with Xwayland), and Linux aarch64 in Docker (an old Debian, for glibc 2.31). Builds first:
# desktop/build_desktop.sh and tests/run_desktop.sh.
#   MDR_TEST_HOST=<ssh name> tests/run_desktop_remote.sh [x86] [arm]
set -euo pipefail
cd "$(dirname "$0")/.."
[ $# -gt 0 ] || set -- x86 arm
PY="${PY:-$PWD/build/venv/bin/python}"; V=build/vst3; T=$V/vst3-remote; MV=third_party/mpc-vst-plugins
rm -rf "${T:?}"; mkdir -p "$T/stub" "$T/out"
CF="-std=gnu11 -O1 -Wall -Wno-unused-function -fno-sanitize=undefined -I$V/gen -I$MV/wrapper"
"$PY" -m ziglang cc -target x86_64-windows-gnu $CF tests/test_desktop_xhost.c -lgdi32 -luser32 -lshell32 -o "$T/xhost.exe"
for f in XOpenDisplay XCreateSimpleWindow XMapWindow XSync XQueryTree XFree XPending XNextEvent XSendEvent XFlush XStringToKeysym XKeysymToKeycode XGetWindowAttributes XGetImage XDestroyWindow; do echo "void $f(void) {}"; done > "$T/stub/x.c"
for a in x86_64 aarch64; do
  "$PY" -m ziglang cc -target $a-linux-gnu.2.31 -shared -Wl,-soname,libX11.so.6 "$T/stub/x.c" -o "$T/stub/libX11.so"
  "$PY" -m ziglang cc -target $a-linux-gnu.2.31 $CF -isystem third_party/libx11/include -isystem third_party/xorgproto/include tests/test_desktop_xhost.c -L"$T/stub" -lX11 -ldl -lm -o "$T/xhost-$a"
done
cp -R "$V/Windows" "$V/Linux" "$T/"; cp build/vst3-test/shots/project.bin "$T/mac.bin"
cat > "$T/x86.sh" <<'R'
cd "$(dirname "$0")"; export WINEPREFIX="$PWD/../wine" WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=" XDG_DATA_HOME="$PWD/xdg"
unset WAYLAND_DISPLAY; mkdir -p out/linux out/win h1 h2
echo "== Linux x86_64"; MDR_HOME="$PWD/h1" timeout 300 ./xhost-x86_64 "$PWD/Linux/MDR Resynth.vst3/Contents/x86_64-linux/MDR Resynth.so" out/linux mac.bin; echo "exit $?"
echo "== Windows (Wine)"; MDR_HOME="Z:$PWD/h2" timeout 600 wine xhost.exe "Z:$PWD/Windows/MDR Resynth.vst3/Contents/x86_64-win/MDR Resynth.vst3" out/win out/linux/project.bin; echo "exit $?"
cp "Linux/MDR Resynth.vst3/Contents/Resources/Loops/"*.wav "h1/Loops/Schläge 鼓 90 bpm.wav"   # the loop the Windows test drops, by its name
echo "== Linux opens the Windows project"; MDR_HOME="$PWD/h1" timeout 300 ./xhost-x86_64 "$PWD/Linux/MDR Resynth.vst3/Contents/x86_64-linux/MDR Resynth.so" out/linux out/win/project.bin | grep -E 'loop:|FAIL|checks'
wineserver -k
R
for t in "$@"; do case $t in
x86)
  H="${MDR_TEST_HOST:?}"; D=/tmp/mdr-port/t
  ssh "$H" "mkdir -p $D"; rsync -a --delete "$T/" "$H:$D/"
  ssh "$H" "bash -c 'cd $D && timeout 1500 dbus-run-session kwin_wayland --virtual --width 1600 --height 1000 --no-lockscreen --socket mdr-test --xwayland --exit-with-session \"bash $D/x86.sh\" > log.txt 2> err.txt; cat log.txt'"
  rsync -a "$H:$D/out/" "$T/out/" ;;
arm)
  docker run --rm -v "$PWD/$T:/t" -e DEBIAN_FRONTEND=noninteractive debian:bullseye-slim bash -c 'sed -i "/^deb/d; s/^# deb http/deb [check-valid-until=no] http/" /etc/apt/sources.list; apt-get -qq update >/dev/null && apt-get -qq install -y xvfb libx11-6 >/dev/null 2>&1; ldd --version | head -1
    (Xvfb :7 -screen 0 1600x1000x24 >/dev/null 2>&1 &) ; sleep 2; mkdir -p /t/out/arm /tmp/h; echo "== Linux aarch64"
    DISPLAY=:7 MDR_HOME=/tmp/h /t/xhost-aarch64 "/t/Linux/MDR Resynth.vst3/Contents/aarch64-linux/MDR Resynth.so" /t/out/arm /t/mac.bin' ;;
esac; done
