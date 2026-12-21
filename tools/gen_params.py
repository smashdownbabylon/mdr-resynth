#!/usr/bin/env python3
"""Write params.json (VST parameter table, index order = params.lock order) and src/mdr_params.h for the adapter.
Append-only once shipped: never reorder. Defaults = the demo setup in tools/render_wav.c demo()."""
import json, os
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)

OPS = ["OFF", "RATCHET", "REPEAT", "SHUFFLE", "REVERSE", "JUMP"]
WAVES = ["SINE", "TRIANGLE", "SAW UP", "SAW DOWN", "SQUARE", "S&H",
         "DRIFT", "PULSE", "EXP RISE", "EXP FALL", "STEPS", "ARCH", "RANDOM STEPS"]   # 0.3: appended (saved indices unchanged)
LFO_BARS = ["1/4", "1/2", "1", "2", "3", "4", "5", "6", "7", "8", "12", "16", "24", "32", "64"]
EVERY = ["OFF", "1 BAR", "2 BARS", "4 BARS", "8 BARS"]
NOPS, NLFO, NROUTE = 4, 4, 8
DESTS = [f"OP{i+1} {p}" for i in range(NOPS) for p in ("PROB", "AMOUNT", "SHAPE")]
# 0.3: appended (saved indices unchanged); the adapter maps them (src/mdr_vst.c apply_route)
DESTS += [f"OP{i+1} ZONE MOVE" for i in range(NOPS)] + ["LEVEL", "SLICE SHIFT"] + [f"LFO{i+1} DEPTH" for i in range(NLFO)]
DESTS += [f"OP{i+1} ZONE EVERY" for i in range(NOPS)] + ["LOOP LENGTH", "VARIATION"]

P, sections = [], []
def sec(label, keys): sections.append({"label": label, "keys": keys})
def add(**kw): P.append(kw); return kw["key"]

# param 0: MPC nudges it to the far end and back on insert/STOP; the wrapper absorbs that, and a level is harmless anyway
# level in whole dB, -60 = silent (0.6.0; was a 0..1 gain): one dB per data wheel click on the XL (nudge_pct, docs: wheel)
k = [add(key="level", name="Level", min=-60, max=0, default=-2, display="int", unit="dB", nudge_pct=2),
     add(key="src", name="Loop", min=1, max=999, default=1, display="int", nudge_pct=10, dynamic_display=True),   # within the loaded file's folder; wraps (0.3.2)
     add(key="src_bars", name="Loop Bars", options=["AUTO", "1", "2", "4", "8", "16"], default=0, dynamic_display=True),
     add(key="res", name="Slice", options=["1/32", "1/16", "1/8", "1/4", "1/2", "1 BAR", "2 BARS", "4 BARS"], default=1),
     add(key="buf", name="Buffer Bars", options=["LOOP", "1", "2", "4", "8", "16"], default=0),
     add(key="seed", name="Seed", min=1, max=999, default=1, display="int", nudge_pct=10),
     add(key="aud", name="Run Stopped", options=["OFF", "ON"], default=0),
     add(key="pads", name="Pad Mode", options=["QUANTIZED", "IMMEDIATE"], default=0),
     add(key="prot", name="Protect", options=["OFF", "DOWNBEATS", "BEATS 1+3", "ALL BEATS", "PHRASE START",
                                               "BACKBEATS", "OFF-BEATS", "1 + BACKBEATS", "ODD BARS", "BARS 1-3 OF 4",
                                               "BARS 1-7 OF 8", "BEATS 3+4"], default=1),
     add(key="restore", name="Restore", type="trigger", momentary=True),
     add(key="src_name", name="Loop File", display="string", live=True, automatable=False)]
sec("SOURCE", k)

# demo: op1 ratchet last beat of every 2 bars; op2 repeat 2nd bar of every 2; op3 shuffle everywhere; op4 reverse 3rd beat of every bar
DEMO = [dict(t=1, prob=0.5, amt=0.3, shp=0.3, start=29, ln=4, ev=2),
        dict(t=2, prob=0.08, amt=0.34, shp=0.4, start=17, ln=16, ev=2),
        dict(t=3, prob=0.05, amt=0.3, shp=0.0, start=1, ln=256, ev=0),
        dict(t=4, prob=0.1, amt=0.5, shp=0.0, start=9, ln=4, ev=1)]
for i in range(NOPS):
    d, n = DEMO[i], i + 1
    sec(f"OP {n}", [add(key=f"o{n}_type", name=f"Op{n} Type", options=OPS, default=d["t"]),
                    add(key=f"o{n}_prob", name=f"Op{n} Prob", min=0.0, max=1.0, default=d["prob"]),
                    add(key=f"o{n}_amt", name=f"Op{n} Amount", min=0.0, max=1.0, default=d["amt"]),
                    add(key=f"o{n}_shp", name=f"Op{n} Shape", min=0.0, max=1.0, default=d["shp"]),
                    add(key=f"o{n}_zs", name=f"Op{n} Zone From", min=1, max=256, default=d["start"], display="int", nudge_pct=5, dynamic_display=True),
                    add(key=f"o{n}_zl", name=f"Op{n} Zone Len", min=1, max=256, default=d["ln"], display="int", nudge_pct=5, dynamic_display=True),
                    add(key=f"o{n}_ze", name=f"Op{n} Zone Every", options=EVERY, default=d["ev"])])

LDEMO = [(0, 4, 1.0, 0.0), (1, 9, 1.0, 0.0), (0, 8, 1.0, 0.25), (0, 5, 0.0, 0.0)]   # wave, bars idx (3, 8, 7, 4 bars), depth, phase
keys = []
for i in range(NLFO):
    w, b, d, ph = LDEMO[i]; n = i + 1
    keys += [add(key=f"l{n}_wave", name=f"LFO{n} Wave", options=WAVES, default=w),
             add(key=f"l{n}_bars", name=f"LFO{n} Bars", options=LFO_BARS, default=b),
             add(key=f"l{n}_depth", name=f"LFO{n} Depth", min=0.0, max=1.0, default=d),
             add(key=f"l{n}_phase", name=f"LFO{n} Phase", min=0.0, max=1.0, default=ph)]
sec("LFOS", keys)

RDEMO = [(1, 1, 60), (2, 3, 50), (3, 6, 25)]   # src (1=LFO1), dest index into DESTS, amount
keys = []
for i in range(NROUTE):
    s, d, a = RDEMO[i] if i < len(RDEMO) else (0, 0, 0.0); n = i + 1
    keys += [add(key=f"r{n}_src", name=f"Mod{n} Source", options=["OFF"] + [f"LFO {j+1}" for j in range(NLFO)], default=s),
             add(key=f"r{n}_dst", name=f"Mod{n} Target", options=DESTS, default=d),
             add(key=f"r{n}_amt", name=f"Mod{n} Amount", min=-100, max=100, default=a, display="int", unit="%", nudge_pct=2)]   # whole percent (0.6.0; was -1..1)
sec("MATRIX A", keys[:12]); sec("MATRIX B", keys[12:])

# 0.7.0, appended so every earlier index (saved automation) stays put; shown on the SOURCE page
k2 = [add(key="xfade", name="Crossfade", min=0, max=50, default=4, display="int", unit="ms", nudge_pct=2),   # 0 = the old ~1 ms cut
      add(key="slicing", name="Slicing", options=["GRID", "TRANSIENT"], default=0)]
sections[0]["keys"] += k2

for p in P:   # params.py takes defaults in the param's units: an option list's default is its index
    if p.get("automatable") is None and p.get("display") == "string": p["automatable"] = False
json.dump({"name": "MDR Resynth", "params": P, "sections": sections}, open(os.path.join(ROOT, "params.json"), "w"), indent=1)

with open(os.path.join(ROOT, "src", "mdr_params.h"), "w") as f:
    f.write("/* generated by tools/gen_params.py: do not edit */\n#pragma once\n")
    f.write(f"#define MP_NOPS {NOPS}\n#define MP_NLFO {NLFO}\n#define MP_NROUTE {NROUTE}\n#define MP_N {len(P)}\n")
    f.write("typedef struct { const char *key; float def, min, max; int nopts, is_int, is_string, momentary; } mp_param_t;\n")
    f.write("static const mp_param_t MP[MP_N] = {\n")
    for p in P:
        nopts = len(p.get("options", []))
        f.write('  {"%s", %r, %r, %r, %d, %d, %d, %d},\n' % (p["key"], float(p.get("default", 0)), float(p.get("min", 0)),
                float(p.get("max", nopts - 1 if nopts else 1)), nopts, int(p.get("display") == "int"),
                int(p.get("display") == "string"), int(bool(p.get("momentary")))))
    f.write("};\n")
    f.write("static const double MP_LFO_BARS[] = {" + ", ".join(str(eval(x)) if "/" not in x else str(eval(x + ".0")) for x in LFO_BARS) + "};\n")
print(len(P), "params")
