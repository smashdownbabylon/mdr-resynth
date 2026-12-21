#!/usr/bin/env python3
"""MDR Resynth skin touch-ups, run by gen_vst.py ("skin_post" in vst.json) on the built skin folder:
   python3 tools/skin_post.py "<skin dir>"
1. Every control becomes an invisible touch area the size of its card (build/ui_cards.json, written by tools/gen_layout.c
   from src/mdr_ui.c): a tap anywhere on a card focuses that parameter in MPC (the data wheel then turns it) while the
   overlay draws the card. Only the control's Focus part is kept (transparent); a button keeps its Button, with
   transparent images over the whole card, so a tap still triggers it. Each (kind, card size) gets its own definition.
2. The "Show Overlay" actions (double click, enter) are removed: MPC's pop-ups would open under the overlay, unseen.
3. Each tab's background becomes the plain page colour plus the page markers (src/mdr_overlay.h): MPC's picture of our
   page is then the background alone, so the overlay can tell MPC's own pop-ups apart and leave them visible, and nothing
   of an older interface can ever show. Fails when a control would cover a marker, a card has no control, or a
   background is not the page size.
Written for this project."""
import copy, json, os, sys
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CLEAR = "mdr_clear.png"


def die(msg):
    print("skin_post: " + msg, file=sys.stderr)
    sys.exit(1)


def rect(b):
    return [int(round(float(v))) for v in b.split()]


def main(skin_dir):
    cards = json.load(open(os.path.join(ROOT, "build", "ui_cards.json")))
    tui_path = None
    for dp, _, fs in os.walk(skin_dir):
        if "TUI.json" in fs:
            tui_path = os.path.join(dp, "TUI.json")
    if not tui_path:
        die("no TUI.json under " + skin_dir)
    art = os.path.dirname(tui_path)
    tui = json.load(open(tui_path))
    pd = tui["pageData"]
    defs_list = pd["componentDefinitions"]["localComponentDefinitions"]
    defs = {d["key"]: d["value"] for d in defs_list}
    tabs = pd["tabs"]
    if len(tabs) != len(cards["pages"]):
        die("%d tabs, %d card pages" % (len(tabs), len(cards["pages"])))
    W, H, msz = cards["page_w"], cards["page_h"], cards["marker"]["size"]
    blocks = cards["marker"]["blocks"]
    made, stretched = {}, 0
    Image.new("RGBA", (8, 8), (0, 0, 0, 0)).save(os.path.join(art, CLEAR))
    bgv = int(cards["bg"], 16)
    bgcol = ((bgv >> 16) & 255, (bgv >> 8) & 255, bgv & 255, 255)
    for ti, tab in enumerate(tabs):
        page = defs[tab["componentName"]]
        want = {c["param"]: c for c in cards["pages"][ti]["cards"]}
        seen, bg = set(), None
        for comp in page["componentsData"]:
            cd = comp["componentData"]
            if cd.get("type") == "Image" and cd.get("name") == "Background":
                bg = cd["data"]["image"]
                continue
            m = comp.get("handle remapping", {}).get("map", [])
            prm = [int(e["value"].split()[-1]) for e in m if e.get("key") == "Data" and e.get("value", "").startswith("Parameter ")]
            if not prm or prm[0] not in want:
                continue
            c = want[prm[0]]
            if prm[0] in seen:
                die("tab %s: two controls for parameter %d" % (tab["tabName"], prm[0]))
            seen.add(prm[0])
            kind = cd["type"]
            if kind not in defs:
                die("no definition " + kind)
            ox, oy, ow, oh = rect(comp["bounds"]["bounds"])
            key = "mdrCard_%dx%d_%s" % (c["w"], c["h"], kind)
            if key not in made:
                d = copy.deepcopy(defs[kind])
                d["actions"] = [a for a in d.get("actions", []) if a.get("handler") != "Show Overlay"]
                sx, sy = (c["w"] - ow) // 2, max(0, (c["h"] - oh) // 2)
                keep = []
                for ch in d.get("componentsData", []):
                    t = ch["componentData"].get("type")
                    if t == "Focus":
                        ch["bounds"]["bounds"] = "0 0 %d %d" % (c["w"], c["h"])
                        keep.append(ch)
                    elif t == "Button":
                        ch["bounds"]["bounds"] = "0 0 %d %d" % (c["w"], c["h"])
                        ch["componentData"]["data"]["onImage"] = CLEAR
                        ch["componentData"]["data"]["offImage"] = CLEAR
                        keep.append(ch)
                if not keep:
                    die("definition %s has no Focus part" % kind)
                d["componentsData"] = keep
                for st in ("focussed", "unfocussed"):
                    d.get("backgroundData", {}).get(st, {})["colour"] = "0"
                defs_list.append({"key": key, "value": d})
                defs[key] = d
                made[key] = 1
            cd["type"] = key
            comp["bounds"]["bounds"] = "%d %d %d %d" % (c["x"], c["y"], c["w"], c["h"])
            stretched += 1
        missing = set(want) - seen
        if missing:
            die("tab %s: no control for parameters %s" % (tab["tabName"], sorted(missing)))
        # nothing else may draw on the page: it would read as an MPC pop-up and punch a hole in the screen
        for comp in page["componentsData"]:
            t = comp["componentData"].get("type", "")
            if not t.startswith("mdrCard_") and not (t == "Image" and comp["componentData"].get("name") == "Background"):
                die("tab %s: unexpected component %s (%s)" % (tab["tabName"], comp["componentData"].get("name"), t))
        # nothing but the background may cover a marker
        for comp in page["componentsData"]:
            if comp["componentData"].get("name") == "Background" and comp["componentData"].get("type") == "Image":
                continue
            if comp["bounds"].get("whenVisible") == "Never":
                continue
            x, y, w, h = rect(comp["bounds"]["bounds"])
            for bx, by in blocks:
                if x < bx + msz and bx < x + w and y < by + msz and by < y + h:
                    die("tab %s: %s covers the marker at %d,%d" % (tab["tabName"], comp["componentData"].get("name"), bx, by))
        if not bg:
            die("tab %s: no background image" % tab["tabName"])
        p = os.path.join(art, bg)
        im = Image.open(p)
        if im.size != (W, H):
            die("%s is %dx%d, not %dx%d" % (bg, im.size[0], im.size[1], W, H))
        im = Image.new("RGBA", (W, H), bgcol)
        page["backgroundData"]["focussed"]["colour"] = page["backgroundData"]["unfocussed"]["colour"] = "ff%s" % cards["bg"].lower()
        for (bx, by), hexcol in zip(blocks, cards["marker"]["colours"][ti]):
            v = int(hexcol, 16)
            col = ((v >> 16) & 255, (v >> 8) & 255, v & 255, 255)
            for yy in range(by, by + msz):
                for xx in range(bx, bx + msz):
                    im.putpixel((xx, yy), col)
        im.save(p)
    json.dump(tui, open(tui_path, "w"), indent=4)
    print("skin_post: %d controls stretched to their cards (%d definitions), markers on %d tabs" % (stretched, len(made), len(tabs)))


if __name__ == "__main__":
    if len(sys.argv) != 2:
        die("usage: skin_post.py <skin dir>")
    main(sys.argv[1])
