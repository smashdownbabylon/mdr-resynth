#!/usr/bin/env python3
"""Write the factory presets into a plugin folder's Presets/ (run by build_xl_aarch64.sh):
   make_factory_presets.py <Presets dir>
A preset is the state MDR saves in a project (src/mdr_preset.h). Both play the built-in test beat, stored relative to
the plugin folder so they work wherever MDR is installed.
  DEMO EVOLVE  the default sound (tools/render_wav.c demo()): operators, LFOs and routes moving the pattern.
  INIT         the same, with every operator and route off: the loop as it is, sliced."""
import json, os, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LOOP = "Loops/MDR Test Beat 120 bpm.wav"

def state(over):
    ps = json.load(open(os.path.join(ROOT, "params.json")))
    ps = ps if isinstance(ps, list) else ps["params"]
    out = ["MDR 2"]
    for p in ps:
        if p.get("momentary") or p.get("display") == "string":
            continue
        v = over.get(p["key"], p.get("default", 0))
        out.append("%s=%s" % (p["key"], ("%.9g" % v)))
    out.append("src_path=" + LOOP)
    return "\n".join(out) + "\n"

def main():
    d = sys.argv[1]
    os.makedirs(d, exist_ok=True)
    off = {}
    for i in range(1, 5):
        off["o%d_type" % i] = 0
    for i in range(1, 9):
        off["r%d_src" % i] = 0
    for name, over in (("DEMO EVOLVE", {}), ("INIT", off)):
        with open(os.path.join(d, name + ".mdr"), "w") as f:
            f.write(state(over))
    print("factory presets:", ", ".join(sorted(os.listdir(d))))

main()
