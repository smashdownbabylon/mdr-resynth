# MDR Resynth

**MDR** = Modulation-Driven Rhythmic resynthesis. An instrument plugin (VST2, AArch64) for the Akai MPC XL, and for the
MPC Sample running [Melodee](https://github.com/keremimo/melodee-sample), that takes a
drum loop, slices it to the MPC's tempo and keeps re-playing it through a chain of rhythmic operators (ratchets, beat
repeats, shuffles, reverses, slice jumps). LFOs move the operators over many bars, so a two-bar loop can evolve for
minutes without repeating, while protected steps (downbeats, backbeats, ...) stay put. The source audio is never
rewritten: every cycle is planned fresh from the original slices, and the same seed and settings always give the same
result.

It draws its own pages on the MPC's screen (a green phosphor terminal look): on the XL with touch, Q-Links and the data
wheel, on the MPC Sample as a Melodee plug-in page played with K1-K3 and the encoder (0.9).

It also runs in desktop DAWs, as a [VST3 for macOS, Windows and Linux](#desktop-vst3-macos-windows-linux).

## Features

- **Source:** WAV or FLAC loops, any sample rate (resampled to 44.1 kHz on load). Loop length from the BPM in the file
  name, else from the MPC tempo. Slices of 1/32 to 4 bars, on the grid or snapped to the hits (TRANSIENT). Playback
  follows the MPC tempo by repitching.
- **4 operators** in a chain: RATCHET, REPEAT, SHUFFLE, REVERSE, JUMP, each with probability, amount, shape and a
  zone (where in the bar it acts, and how often).
- **4 LFOs** (13 waves, from sine to random steps), cycle lengths in bars, locked to the MPC's song position.
- **8 modulation routes:** LFO to any operator's probability, amount, shape or zone, level, slice shift, LFO depth,
  loop length or variation.
- **Protection:** 12 schemes for steps that are never touched (downbeats, beats 1+3, backbeats, odd bars, ...).
- **Pads:** notes from 36 up hold slice *n*, quantised to the next step or immediate; with the transport stopped a pad
  plays its slice once. AUD plays the pattern while the transport is stopped.
- Click-free: equal-power crossfades at every jump (XFADE 0-50 ms); contiguous runs play as one voice.
- **Presets** (0.8.0): save the whole sound, loop included, under a name you type, and load it in any project. See
  below.

Everything you change is also saved with the MPC project, whether or not you save a preset.

## Presets

The **PRESETS** tab lists the factory presets (F) and yours (U). Tap one or use the arrows to select it (drag to scroll the
list); nothing changes until you tap **LOAD**. The preset loaded is marked, also after reopening a project,
and its name is in MPC's own preset column at the top (the name only: presets are loaded here).

- **SAVE** asks whether to save over the preset you loaded (or, with none loaded, the one selected) or to save a new one.
  With only a factory preset or none it goes straight to a new one: a keyboard with the loop's name filled in; type a name (A-Z, 0-9, space, `-`, `.`; up to 24
  characters) and tap SAVE. A name that is already taken asks before replacing that preset.
- **RENAME** and **DELETE** act on the selected preset (DELETE asks first). Factory presets cannot be changed.
- Your presets are `.mdr` text files in `MPC Documents/MDR Resynth/Presets` on the internal drive (or the folder in a
  `presets=` line in `mdr_paths.conf`), outside the plugin folder, so updating MDR keeps them. A preset holds the same
  settings MDR saves in a project, and the loop's path.
- If a preset's loop has moved, MDR looks for a file of the same name in the loop folders. If it is gone, the settings
  still load, the loop playing stays, and the page says `LOOP MISSING`.
- Factory presets: **INIT** (the loop as it is, sliced; operators and routes off) and **DEMO EVOLVE** (the default
  sound), both on the built-in test beat.

## Requirements

- An **MPC Sample** with **Melodee** 0.11.0 or later (MDR 0.9.1 tested with 0.18.1), see
  [MPC Sample (Melodee)](#mpc-sample-melodee). 0.9.2 has not run on an MPC Sample yet.
- An **MPC XL** on MPC OS 3.10.1 or later, with **Preferences > Enhancements > External Plugin Support** on.
  0.9.2 is tested on the XL with MPC 3.11: presets, the preset name in MPC, and saving and reopening projects.
- Other MPC models are untested. The on-screen pages assume the XL's display, so on other models use `overlay.off`
  (below); the page then stays blank, but sound, Q-Links and the data wheel still work.

## Install on the MPC XL

1. Copy the folder `helmz.stu - VST - MDR Resynth` (from the XL zip on the
   [releases page](https://github.com/smashdownbabylon/mdr-resynth/releases), or your own build) into a folder named **`VST2 Plugins`** at the root of any MPC
   drive (internal, SD card or USB).
2. Restart MPC (it looks for new plugins only at start-up). MDR Resynth appears under **External VST Plugins**.
3. Put loops in `MPC Documents/MDR Resynth/Loops` on the internal drive, or in the plugin's own `Loops` folder (it ships
   a generated test beat). More folders: one `loops=` line each in `mdr_paths.conf` in the plugin folder. Tap the LOOP
   card to browse any folder.

To update, remove MDR Resynth from the track, replace the folder, then add it again (or restart MPC). Never copy over
the `.so` while a project has it loaded.

### Overlay kill switch

A file named `overlay.off` in the plugin folder turns the on-screen pages off (no screen access, no touch). It is read
when the first MDR instance is created, so restart MPC or reload the project after adding or removing it. `mdr.log`
in the plugin folder then says `overlay: off`.

## MPC Sample (Melodee)

Melodee is an open-source groovebox for the MPC Sample that hosts VST2 plug-ins. MDR runs there as an instrument with a
page of its own on the Sample's screen.

1. Copy `build/package-sample/helmz.stu - VST - MDR Resynth` (or the folder from the release zip) into
   `Melodee/Plugins/` on the Sample's SD card.
2. Put loops in `Melodee/MDR Resynth/Loops` on the card; presets saved elsewhere go in `Melodee/MDR Resynth/Presets`.
   `mdr_paths.conf` in the plugin folder points there.
3. Restart Melodee, put MDR Resynth on a track and select it. Its page shows as **PANEL** (B1). If it does not appear,
   turn on **Plug-in screens** in Melodee's Settings > SCREEN.

On the page:

| Control | Does |
|---|---|
| K1-K3 | the three settings shown |
| encoder | the next / previous three settings |
| − / + | sections: loop, OP 1-4, LFO 1-4, routes |
| SHIFT + encoder | fine steps for the setting turned last |
| push | the loop list: encoder picks, push loads (the list stays open), − goes up a folder, + closes, SHIFT + encoder moves 10 rows |

The page shows the loop with the playhead and the slices being played; buffers longer than 4 bars show the 4 bars
playing. The RESTORE trigger is not on the page yet; the settings are saved with the Melodee project.

**Presets on the Sample:** the last section is PRESETS (− from the loop section reaches it) and shows the one loaded. Push opens
the list: the encoder picks, push loads (the list stays open), − saves, + closes. Saving offers the preset you loaded, if it is
one of yours, or a new one named after the loop. To rename or delete one, rename or delete its `.mdr` file on the card.

Melodee runs plug-ins from a copy in memory (the card is mounted without exec rights), so `mdr.log` is under
`/run/melodee-plugins/stage/` and not in the plugin folder on the card. The package ships `overlay.off`, so MDR never
tries the XL's display.

## Desktop VST3 (macOS, Windows, Linux)

The same instrument for a DAW, with the same pages in its window. The download has all three systems in one zip, with
install steps in its `README.txt`: macOS 11 or later (Apple silicon and Intel), Windows 10 or later (x86_64), Linux
(x86_64 and aarch64, glibc 2.31 or later, X11 or XWayland).

- **Mouse:** drag a card up or down, or use the wheel; shift is finer. A card with a list of options opens a menu, one with
  two options flips. Double-click a number, or ctrl-click any card (option-click on a Mac), for its default. SIZE sets the
  window's size.
- **Loops:** click the LOOP card to browse, or drop a WAV or FLAC file on the window (macOS and Windows). Yours go in
  `MDR Resynth/Loops` in your Music folder; other folders as `loops=` lines in `MDR Resynth/mdr_paths.conf` there.
- **Presets** are in `MDR Resynth/Presets` in your Music folder, in the MPC's format: copy `.mdr` files either way, with
  their loops. Double-click one to load it; names can be typed on the computer's keyboard.
- **Projects** move between the three systems; a loop is then found by its file name in your Loops folder.
- Every setting can be automated. The engine runs at 44.1 kHz and is converted to the DAW's rate.

Tested with Steinberg's VST3 validator on all three, and in Reaper on Linux and on Windows under Wine; not yet on a Windows
PC. The Mac build is not notarized: see the download's `README.txt`.

To build it, on a Mac, after the steps under Build:

```sh
git clone https://gitlab.freedesktop.org/xorg/lib/libx11.git third_party/libx11           # headers only, for Linux
git -C third_party/libx11 checkout 1b169059efaf9d52f31bf5f25a3f9eece2c2e955
git clone https://gitlab.freedesktop.org/xorg/proto/xorgproto.git third_party/xorgproto
git -C third_party/xorgproto checkout cf372ed67f95eefd607c5648cbee8bd3f053246c
desktop/build_desktop.sh package        # -> build/vst3/MDR-Resynth-0.9.2-Desktop-VST3.zip
tests/run_desktop.sh                    # the Mac's tests
MDR_TEST_HOST=<x86_64 Linux machine with Wine and KWin> tests/run_desktop_remote.sh    # Linux, and Windows under Wine
```

## Build

Needs a Unix shell, a C compiler for the host tools, Python 3 and Zig (installed by pip below) for the AArch64 build.

```sh
git clone https://github.com/open-mpc/mpc-vst-plugins third_party/mpc-vst-plugins
git -C third_party/mpc-vst-plugins checkout 1b8d8b55a72acdc604dc15f9a1b16cb36955361d
git clone https://github.com/mackron/dr_libs third_party/dr_libs
git -C third_party/dr_libs checkout dfbebc36e7a17a0f9511798c1bd77d96f0e74413
python3 -m venv build/venv && build/venv/bin/pip install pillow numpy ziglang==0.17.1 pyelftools
VERSION=0.9.2 ./build_xl_aarch64.sh     # -> build/package-xl/ and build/package-sample/helmz.stu - VST - MDR Resynth/
```

The build checks the plugin against the MPC's binary rules (`tools/check_elf_xl.py`: glibc symbols, dependencies,
exports) and runs it through the mpc-vst-plugins host simulator.

### Tests

```sh
cc -std=c11 -O1 -fsanitize=address,undefined -o build/test_core tests/test_core.c src/mdr_engine.c -lm && build/test_core
cc -std=gnu11 -O1 -g -fsanitize=address,undefined -DMDR_UI -Ithird_party/mpc-vst-plugins/wrapper -Isrc -Ithird_party/dr_libs \
   -o build/test_overlay tests/test_overlay.c src/mdr_engine.c src/mdr_ui.c src/mdr_gfx.c src/mdr_overlay.c src/mdr_browse.c src/mdr_preset.c -lm -lpthread
build/test_overlay "build/package-xl/helmz.stu - VST - MDR Resynth"
tests/run_sample_screen.sh              # the MPC Sample page in a test host, under address/undefined and thread sanitizers
```

`tools/render_wav.c` renders a loop through the engine offline (`render_wav in.wav out.wav <source_bars> <bpm>
<bars_out> [demo]`); `tools/render_ui.c` draws the pages (and the loop browser, PRESETS page and keyboard) to PPM files.

## Source layout

- `src/mdr.h`, `src/mdr_engine.c`: the engine core, host-independent (slicing, operator chain, zones, LFOs, routes,
  protection, timing).
- `src/mdr_vst.c`: the plugin adapter on the mpc-vst-plugins wrapper (parameters, loop loading on a worker thread,
  pads, saved state).
- `src/mdr_ui.c`, `src/mdr_gfx.c`, `src/mdr_overlay.c`, `src/mdr_browse.c`: the screen pages, drawing, the display
  overlay and touch, and the loop browser.
- `src/mdr_vst2_entry.c`: the VST2 entry; adds the MPC Sample page (`sample_screen.h`, from the Sample Plugin SDK) when
  the host asks for it. `mdr_ui_draw_small` in `mdr_ui.c` draws that page.
- `src/mdr_preset.c`: preset files (list, read, write, rename, delete, finding a moved loop); the PRESETS page is in
  `mdr_ui.c` (drawing) and `mdr_overlay.c` (taps). `tools/make_factory_presets.py` writes the factory presets.
- Generators: `tools/gen_params.py` (parameters; append-only, checked against `params.lock`), `tools/gen_layout.c`
  (the skin layout from the screen's cards), `tools/gen_font.py` (`src/mdr_font.h`).
- `desktop/`: the desktop VST3: `mdr_page.c` (the window's logic, no window system), `mdr_view_mac.m`, `mdr_view_win.c` and
  `mdr_view_x11.c` (each system's window), `vst3_editor.c`, `win_compat.c` (file calls on Windows), and `patch_wrap.py`
  with `mdr_wrap.h` (its changes to the framework's VST3 wrapper).
- `docs/DESIGN.md`: design decisions.

## Notes

- **Data wheel:** on the XL the wheel steps from MPC's own idea of a value and ignores what the plugin reports, so every
  stepped value is pushed back to MPC; level is in whole dB and route amounts in whole percent.
- **Flush-to-zero:** the audio call turns on FPCR.FZ and restores MPC's setting afterwards, so decaying tails cost no
  extra CPU.

## Known limitations

- Repitch only (no time-stretch); 4/4 assumed; 44.1 kHz internally.
- Not yet checked on the device: Q-Link behaviour in detail, resampling MDR's output, and the PRESETS section on the
  MPC Sample (0.9.2).

## Licence

MIT (see `LICENSE`). Built on [open-mpc/mpc-vst-plugins](https://github.com/open-mpc/mpc-vst-plugins) (MIT) and
[dr_libs](https://github.com/mackron/dr_libs) (public domain / MIT-0), fetched at build time
(`THIRD_PARTY_REVISIONS.txt`). `src/sample_screen.h` is from
[sample-plugin-sdk](https://github.com/keremimo/sample-plugin-sdk) (MIT, Kerem Kilic / Ellic Studio). The screen font is VT323 (The VT323 Project Authors), SIL Open Font License 1.1
(`licenses/fonts/vt323/OFL.txt`). MPC is a trademark of inMusic Brands; this project is not affiliated with Akai or
inMusic, nor with Melodee.
