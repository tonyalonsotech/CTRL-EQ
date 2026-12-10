#!/usr/bin/env python3
"""Post-process the built skin's TUI.json (vst.json "skin_post": the platform runs `python3 tools/skin_post.py <skin dir>` after
building the skin; a non-zero exit fails the build). From CTRL Giant (2026-11-12):
  1. identical local component definitions are merged into one (the first name kept), and every use of the others renamed;
  2. TUI.json is written compact;
  3. every menu closes when the screen is tapped outside its list (the user's call): under each list, an invisible button the size of
     the page, shown only while that list is open (the list's own IndexedEnabling handle), whose tap toggles the list's
     "<key>__open" parameter -- the same "Toggle Switch" the menu's field does -- so it closes. It sits after every other part of the
     page and just before its list, so the list stays on top and still takes its taps.
  4. (2026-11-13, house style from CTRL Giant) the Q-Link rings: each Q-Link column's ring takes in its knobs' names and value
     readouts, and stops short of other controls (tools/qlink_rings.py; settings QLINK_RING_FULL, RING_EXTRA in gen_layout.py).
  5. (2.1.5, the user's call) a tap on a button selects its column's Q-Link bank, as a touch on a knob does. Every control's tap
     runs MPC's "Q-Link" action (Akai's ui-reference 4.2: it banks the Q-Links to the bank holding the named parameter); a
     button's names its own parameter, which no bank holds, so it did nothing. tools/qlink_follow.py gives each button, option
     segment and menu field a copy of its definition whose "Q-Link" action names its column's first Q-Link control instead (the
     column it stands in; or gen_layout.QLINK_BUTTONS, by hand).
The result is checked: every component type a page uses still has a definition.

    tools/skin_post.py "<skin dir>"     (the folder that holds "Plugin Skins/TUI.json")
"""
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import qlink_follow  # noqa: E402
import qlink_rings  # noqa: E402


def _skin_layout():
    """(2026-11-30, CTRL MixBus 2.3.0's fix) the layout of the skin being post-processed: tools/skinset.py runs this file with SKIN=<skin>
    for each skin built from layout_<skin>.conf; the main build (no SKIN) is layout.conf's. The Q-Link rings and the buttons' columns
    are worked out from it (they came from layout.conf for every skin, so a skin whose columns stand elsewhere got rings off its knobs)."""
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    p = os.path.join(root, "layout_%s.conf" % os.environ.get("SKIN", ""))
    return p if os.environ.get("SKIN") and os.path.exists(p) else None

BACKDROP = "shBackdrop"
TOUCH_IMG = "sh_touch.png"


def rows_first(tui, defs, keys):
    """(CTRL EQ 1.1.5: gen_layout.POP_ROWS_FIRST) the renderer fills a many-column menu list column by column (1 3 5 7 / 2 4 6 8); these
    menus' options swap places so it reads row by row (1 2 3 4 / 5 6 7 8). Returns how many lists."""
    import re
    byname = {d["key"]: d["value"] for d in defs}
    done = 0
    for tab in tui["pageData"]["tabs"]:
        page = tab["componentDefinition"] if "componentDefinition" in tab else byname[tab["componentName"]]
        for key in keys or ():
            opts = {}
            for c in page["componentsData"]:
                m = re.match(r"shPopOpt_\d+_%s_(\d+)$" % re.escape(key), c["componentData"]["type"])
                if m:
                    opts[int(m.group(1))] = c
            if not opts:
                continue
            boxes = {o: [float(v) for v in c["bounds"]["bounds"].split()] for o, c in opts.items()}
            xs, ys = sorted({b[0] for b in boxes.values()}), sorted({b[1] for b in boxes.values()})
            cols = len(xs)
            for o, c in opts.items():
                b = boxes[o]
                c["bounds"]["bounds"] = "%g %g %g %g" % (xs[o % cols], ys[o // cols], b[2], b[3])
            done += 1
    return done


def touch_pad(tui, defs, ps_dir, spec):
    """(CTRL EQ 1.1.2, the standalone 1.0.x's touch: gen_layout.TOUCH_PAD) an MPC touch pad (XYPad) over a page's live area, its X and
    Y written to two parameters; its puck a fully clear picture, so MPC never draws a colour into the live area (the overlay paints only
    while the area shows its own colours). It goes just above the page's background picture, under everything else, so the controls
    and the open menus over it keep their taps. Returns 1 when added."""
    if not spec:
        return 0
    from PIL import Image
    Image.new("RGBA", (2, 2), (0, 0, 0, 0)).save(os.path.join(ps_dir, TOUCH_IMG))
    keys = [p["key"] for p in json.load(open(os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "params.json"),
                                             encoding="utf-8"))["params"]]
    byname = {d["key"]: d["value"] for d in defs}
    for tab in tui["pageData"]["tabs"]:
        if tab["tabName"] != spec["page"]:
            continue
        page = tab["componentDefinition"] if "componentDefinition" in tab else byname[tab["componentName"]]
        comps = page["componentsData"]
        at = next((i + 1 for i, c in enumerate(comps) if c["componentData"].get("name") == "Background"), 0)
        comps.insert(at, {"version": 2,
                          "componentData": {"version": 1, "name": "touch", "type": "XYPad",
                                            "data": {"version": 1, "xPositionHandle": "Parameter %d" % keys.index(spec["x"]),
                                                     "yPositionHandle": "Parameter %d" % keys.index(spec["y"]), "image": TOUCH_IMG}},
                          "handle remapping": {"version": 1, "map": []},
                          "bounds": {"version": 2, "acceptsHWFocus": "No", "showWhenDataModelInvalid": "Show", "whenVisible": "Always",
                                     "boundsType": "Absolute", "bounds": "%d %d %d %d" % tuple(spec["box"]),
                                     "additionalInvalidatingHandles": []}})
        return 1
    sys.exit("skin_post: TOUCH_PAD page %s not found" % spec["page"])


def backdrops(tui, defs):
    """Item 4: a page-sized invisible button under each menu's list; returns its definition."""
    clear = {"version": 1, "colour": "0", "image": ""}
    page_w, page_h = 1280, 628
    tap = {"version": 2, "onAction": "Mouse Down", "handler": "Toggle Switch", "handleName": "Data", "additionalData": "",
           "handle remapping": {"version": 1, "map": []}}
    focus = {"version": 2, "componentData": {"version": 1, "name": "Focus", "type": "Focus",
                                             "data": {"version": 1, "backgroundColour": "00000000", "outlineColour": "00000000",
                                                      "backgroundInset": 0.0, "outlineThickness": 0.0}},
             "handle remapping": {"version": 1, "map": []},
             "bounds": {"version": 2, "acceptsHWFocus": "No", "showWhenDataModelInvalid": "Show", "whenVisible": "Always",
                        "boundsType": "Absolute", "bounds": "0 0 %d %d" % (page_w, page_h), "additionalInvalidatingHandles": []}}
    n = 0
    for d in defs:
        comps = d["value"].get("componentsData")
        if not isinstance(comps, list):
            continue
        out = []
        for c in comps:
            cd = c.get("componentData", {})
            if isinstance(cd.get("type"), str) and cd["type"].startswith("shPopPanel_"):
                data = [m["value"] for m in c["handle remapping"]["map"] if m["key"] == "Data"]
                if not data:
                    sys.exit("skin_post: a menu list with no Data handle (%s)" % cd["type"])
                out.append({"version": 2,
                            "componentData": {"version": 1, "name": "%s backdrop" % cd.get("name", ""), "type": BACKDROP,
                                              "data": {"version": 1, "handleName": "Data"}},
                            "handle remapping": {"version": 1, "map": [{"key": "Data", "value": data[0]}]},
                            "bounds": {"version": 2, "acceptsHWFocus": "No", "showWhenDataModelInvalid": "Show",
                                       "whenVisible": "Always", "boundsType": "Absolute", "bounds": "0 0 %d %d" % (page_w, page_h),
                                       "additionalInvalidatingHandles": list(c["bounds"]["additionalInvalidatingHandles"])}})
                n += 1
            out.append(c)
        d["value"]["componentsData"] = out
    backdrops.count = n
    return {"key": BACKDROP, "value": {"version": 4, "actions": [tap], "backgroundData": {"version": 1, "focussed": clear,
                                                                                         "unfocussed": clear},
                                       "ignoreMousePresses": False, "disableCoarseDataWheel": False, "repeats": 1,
                                       "hideQLinkBounds": True, "componentsData": [focus]}}


def main():
    path = os.path.join(sys.argv[1], "Plugin Skins", "TUI.json")
    before = os.path.getsize(path)
    tui = json.load(open(path, encoding="utf-8"))
    defs = tui["pageData"]["componentDefinitions"]["localComponentDefinitions"]

    first, rename, kept = {}, {}, []
    for d in defs:
        body = json.dumps(d["value"], sort_keys=True, separators=(",", ":"))
        if body in first:
            rename[d["key"]] = first[body]
        else:
            first[body] = d["key"]
            kept.append(d)

    def walk(o):
        if isinstance(o, dict):
            for k, v in o.items():
                if k in ("type", "componentName") and isinstance(v, str) and v in rename:
                    o[k] = rename[v]
                else:
                    walk(v)
        elif isinstance(o, list):
            for v in o:
                walk(v)

    tui["pageData"]["componentDefinitions"]["localComponentDefinitions"] = kept
    walk(tui)

    import gen_layout as G   # its ring settings, if any (the default: every page's rings take in names and readouts)
    rings = qlink_rings.sized_rings(tui, kept, getattr(G, "QLINK_RING_FULL", None), getattr(G, "RING_EXTRA", None), layout_conf=_skin_layout(),
                                       small=getattr(G, "RING_SMALL", None), at=getattr(G, "RING_AT", None))
    follow = qlink_follow.follow(tui, kept, os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                                 getattr(G, "QLINK_BUTTONS", None), getattr(G, "QLINK_FOLLOW_OFF", ()), layout_conf=_skin_layout())
    follow = sum(len(v) for c in follow.values() for v in c.values())
    pads = touch_pad(tui, kept, os.path.dirname(path), getattr(G, "TOUCH_PAD", None))
    rows_first(tui, kept, getattr(G, "POP_ROWS_FIRST", ()))
    kept.append(backdrops(tui, kept))
    have = {d["key"] for d in kept}
    used = set()

    def uses(o):
        if isinstance(o, dict):
            cd = o.get("componentData")
            if isinstance(cd, dict) and isinstance(cd.get("type"), str) and (cd["type"].startswith("sh") or "|" in cd["type"]):
                used.add(cd["type"])
            for v in o.values():
                uses(v)
        elif isinstance(o, list):
            for v in o:
                uses(v)

    uses(tui)
    missing = sorted(u for u in used if u not in have)
    if missing:
        sys.exit("skin_post: component types with no definition after merging: %s" % ", ".join(missing[:10]))

    text = json.dumps(tui, separators=(",", ":"))
    open(path, "w", encoding="utf-8").write(text)
    print("skin_post: %d definitions merged into %d; TUI.json %.1f MB -> %.1f MB; %d menu backdrops; %d Q-Link rings; "
          "%d buttons select their Q-Link bank; %d touch pads" % (len(defs), len(kept), before / 1e6, len(text) / 1e6, backdrops.count, rings,
                                                         follow, pads))


def entry():
    """(1.0.4) the usual post-processing on this build (ASHEVILLE), then the skin set: BETA built beside it from layout_beta.conf, the
    two merged (tools/skinset.py, as CTRL Duck's); the engine's SKIN menu switches them (src/ctrl/ctrl_skin.h)."""
    import skinset
    main()
    if not skinset.post_only():
        skinset.make(sys.argv[1], os.path.abspath(__file__))


if __name__ == "__main__":
    entry()
