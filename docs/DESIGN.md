# MDR Resynth — design decisions (v0 engine core, 2026-12-09)

MDR = Modulation-Driven Rhythmic (resynthesis). Each decision is simple and reversible.

| Topic | Decision (v0) |
|---|---|
| Platform | AArch64 VST2 instrument via the MIT `open-mpc/mpc-vst-plugins` wrapper (`engine.h`), 44.1 kHz, ≤128-frame renders, `SAMPLE_ACCURATE` + `HAS_SONG_POS`. The overlay and touch module is written for this project. |
| Identity | Plugin **MDR Resynth**, repo `mdr-resynth`. Manufacturer and 4-char uid fixed at first packaging. |
| Source | One stereo buffer, immutable, resampled to 44.1 kHz on load, NaN/inf zeroed. Built off the audio thread; `mdr_set_source` swaps a pointer. |
| Lengths | Source bars, slice resolution (1/32 … 4 bars), working buffer bars (1–16) and LFO cycle lengths are independent. Source tempo = source bars / duration. |
| Pitch/tempo | Slices are played at rate host BPM / source BPM (repitch, like a DJ slicer without key lock). Time-stretch is deferred. |
| Event model | Working pattern `work[]` = slice references; each buffer cycle is *planned* (`mdr_plan_cycle`) into `mdr_step_t` (slice, reverse, retrigger count, decay, gain, operator bits, protected). Audio is rendered from the plan; the source is never rewritten. |
| Operators | Ordered chain by instance index (0 first). Instances: up to 8, any type repeated. Types now: Ratchet, Beat Repeat, Shuffle, Reverse, Slice Jump. Params normalized 0..1 (PROB, AMOUNT, SHAPE) so modulation is uniform; discrete values quantized per type. |
| Zones / protection | Stored on a 1/32 grid (resolution-independent). Zone: step eligible when its first cell is in the zone. Protection: step protected when any cell it covers is protected. |
| Protection priority | Operators skip protected steps as targets (a Beat Repeat started earlier does not overwrite them). Each event ends with its fade *at* its boundary, so nothing rings into a protected step. Manual slice holds override protection (performer intent wins). |
| Determinism | All randomness = hash(seed, cycle, operator, step, salt). Same seed + settings + position = same output. Replanning after a parameter change never alters already-fired steps. |
| Modulation | 4 LFOs (sine, tri, saw up/down, square, S&H), cycle in bars, phase, depth, offset; value is a pure function of the phrase clock. 16 routes LFO → (operator, param), bipolar amount; effective = clamp(base + Σ). |
| Timing | Phrase clock = host ppq + offset. Steps are fired from an exact integer high-water mark (`next_k`), so jitter, tempo-change stepbacks and float edges never double a step. On MPC loop wraps / locates the phrase clock keeps running (offset re-chosen as a whole number of bars), so a 2-bar MPC loop can carry a 32-bar evolution. Transport start restarts the phrase at the song position. Audition = internal transport while stopped. 4/4 assumed. |
| Clicks | 16-frame fade-in only where playback jumps; 48-frame fade-out ending exactly at the event end; contiguous runs of the source are played by one continuing voice (untransformed playback is sample-exact). |
| Bounds | 24 voices (oldest stolen), ≤8 retriggers a step, ≤32 pending retriggers, no allocation or I/O in render. |

Not in v0 (the VST layer, skin and overlay came later; zone modulation came as route targets): persistent mutation / generations, macros, phrase envelopes.

## v0.1.0 plugin layer (2026-12-09)
- Identity: folder `helmz.stu - VST - MDR Resynth` (manufacturer `MDR` until 0.7.1), manufacturer `helmz.stu`, uid `MdRs`, `.so` `mdr-resynth-arm64.so`. 79 params (+ popup flags), append-only (`params.lock`).
- `src/mdr_vst.c`: engine.h adapter. Loops: WAV/FLAC under `mdr_paths.conf` folders (default `/nvme/MPC Documents/MDR Resynth/Loops`) then `<plugin>/Loops` (ships a synthesized 2-bar 120 BPM test beat). First loop decoded in create; later ones on a worker thread, swapped by the audio thread with a trylock. AUTO loop bars: BPM in the file name, else host tempo, nearest power of two.
- Pads: note 36 + n holds slice n (QUANT = next step, NOW = at once); with the transport stopped a pad plays its slice once.
- State chunk: `MDR 1` + key=value lines + `src_path=`; unknown chunks ignored; non-finite values ignored.
- Zones in the native UI: FROM (1/16 position, shown bar.beat.16th), LEN, EVERY (repeat each 1/2/4/8 bars). Protect presets: downbeats, 1+3, all beats, phrase start.
- `diag.on` in the plugin folder: the worker logs host ppq/bpm/playing once a second to `mdr.log` (the XL host-ppq check).
- host_sim known non-defects: int/option snap in the random sweep; popup `__open` flags not restored from a chunk; still sounding after all-notes-off while the transport plays (the pattern runs with the song).

## 0.8.0 presets (2026-12-16)
- A preset is the project state (`MDR 2` text) in a file `<NAME>.mdr`; loading one goes through the same code as
  reopening a project (`set_param("state")`), then every value is reported to MPC (`chg[]`), since MPC did not send them.
- File work runs on the overlay thread (the PRESETS page's taps), never the audio thread; the loop itself loads on the
  worker as before. Saves are written to a temporary file and renamed.
- User presets outside the plugin folder (`/nvme/MPC Documents/MDR Resynth/Presets`, or `presets=`), factory presets in
  `<plugin>/Presets`. Loops inside the plugin folder are stored relative to it; a moved loop is found by file name in
  the loop folders; a missing one keeps the loop playing and says so.
- The PRESETS tab has no skin controls (and no Q-Links): MPC does nothing with taps there, so the overlay takes them
  without grabbing the touchscreen. Names come from an on-screen keyboard (A-Z, 0-9, space, `-`, `.`), up to 24.
