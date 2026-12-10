#!/usr/bin/env python3
"""Generate the MPC touchscreen pages of CTRL EQ, one layout per skin, and their css:

    tools/gen_layout.py           write layout.conf (ASHEVILLE), layout_beta.conf, layout_manager.conf, layout_ogre.conf and the css
    tools/gen_layout.py --check   exit 1 if any is out of date

The user's design (2026-12-10, docs/Changes.md and docs/exampleui.png), a house exception like CTRL Wave (no MIX column):

  MAIN     BAND (x 12..220): the band buttons 1-7 down the left (tap: on and select; a double tap: off), and the knob column GAIN,
           FREQ, Q, OUT (Q-Link bank A) | SPECTRUM (x 228..1136): the live graph, painted by the plugin (src/eq/theme.h), and under
           it one strip of AUDITION, SHAPE, SLOPE, MID/SIDE, SOURCE, DUCK, evenly spaced | DYNAMIC (x 1144..1268): THRESH, RANGE,
           ATTACK, RELEASE (Q-Link bank B)
  UTILITY  the IN and OUT meters | SETTINGS (INPUT: bank A; NOTES; TILT; the Duck link) | DSP | ABOUT (the SKIN menu)

Q-Link rings (the user: "the 40px square Q-link border, so only Q is showing, in the top left of the associated bank, just below the
title bar"): RING_AT puts each in its bank's top left corner; the knobs stand low enough that the square misses their dot rings.
The knobs and menus show the selected band (params.def sel_*). Colours: tools/palette.py (BETA, ASHEVILLE), CTRL Manager's (MANAGER),
OGRE's; the pictures are tools/gen_eq_art.py's (art/<skin>/), the live area's colours src/eq/theme.h's.
"""
import json
import os
import re
import sys
import types

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import palette as P  # noqa: E402
import ash_art as A  # noqa: E402
import mgr_meters  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def theme_h():
    """The live graph's constants from src/eq/theme.h (kGraphX ..., kTag..., the band colours, each skin's colours)."""
    src = open(os.path.join(ROOT, "src", "eq", "theme.h"), encoding="utf-8").read()
    t = {}
    for name, val in re.findall(r"constexpr uint32_t (k\w+) = 0x([0-9a-fA-F]{6});", src):
        t[name] = int(val, 16)
    for name, body in re.findall(r"constexpr uint32_t (k\w+)\[\w*\] = \{([^}]*)\}", src):
        t[name] = [int(v, 16) for v in re.findall(r"0x([0-9a-fA-F]{6})", body)]
    for line in re.findall(r"constexpr int ([^;]*);", src):
        for name, val in re.findall(r"(k\w+) = (-?\d+)(?=,|$)", line):
            t[name] = int(val)
    t["kTagBX"] = t["kGraphW"] - 108
    t["kTagBY"] = t["kGraphH"] + 2
    fields = re.search(r"struct Skin \{(.*?)\};", src, re.S).group(1)
    names = re.findall(r"uint32_t (\w+);", fields)
    body = re.search(r"constexpr Skin kSkin\[kSkins\] = \{(.*?)\n\};", src, re.S).group(1)
    t["skins"] = [dict(zip(names, (int(v, 16) for v in re.findall(r"0x([0-9a-fA-F]{6})", row))))
                  for row in re.findall(r"\{([^}]*)\}", body)]
    assert len(t["skins"]) == 4 and all(len(s) == len(names) for s in t["skins"]), "theme.h kSkin: four skins, every colour"
    return t


T = theme_h()

# (2026-11-27) the MANAGER skin's colours for the renderer's own parts (theme_* lines, the css): CTRL Manager's (its tools/palette.py),
# under the house palette's names; ASHEVILLE and BETA use the house palette itself. C is the one in use (configure()).
MGR_P = types.SimpleNamespace(**{k: getattr(P, k) for k in dir(P) if k.isupper()})
MGR_P.__dict__.update(BG="0b121f", TEXT="ffffff", BORDER="4b2869", KNOB="b44be1", POINTER="ffd23f", GRID="4b2869", WELL="0f1724",
                      OPTION="1a2332", UNLIT="1a2332", ZERO="4b2869", SWITCH_ON="3e2359", BTN_ON="b44be1", BTN_ON_TEXT="ffffff",
                      BTN_OFF="3e2359", BTN_OFF_TEXT="a4b1cd", BTN_PRESS="d28cf0")
OGR_P = types.SimpleNamespace(**{k: getattr(P, k) for k in dir(P) if k.isupper()})
OGR_P.__dict__.update(BG="0a0a0b", TEXT="ffffff", BORDER="5a5a60", KNOB="2a2a2e", POINTER="ffffff", GRID="5a5a60", WELL="101012",
                      OPTION="1c1c1f", UNLIT="1c1c1f", ZERO="5a5a60", SWITCH_ON="3a3a40", BTN_ON="e8e8ec", BTN_ON_TEXT="0a0a0b",
                      BTN_OFF="2a2a2e", BTN_OFF_TEXT="b8b8c0", BTN_PRESS="ffffff")
C = P

# plugin area: x 0..1280, y 86..714 (tools/shadow_skin.py: Y_OFF = 86, H = 628); page y = layout y - 86
TOP, BOT = 86, 714
COL_Y, COL_H = 96, 608                          # the banks: page y 10..618
TITLE_Y = COL_Y + 16                            # a bank's title, on its title bar
R = 35                                          # knob radius: 2R + 8 = 78, the size of the knob strips' frames
KNOB_FRAMES = 128
NAME_H, KNOB_NAME_Y, KNOB_NAME_PX = 20, 2 * R + 5 + 2, 17
SW_W, SW_H = 60, 60                             # an ON/OFF switch (NOTES)
SW_NAME_DY, SW_NAME_PX = SW_H // 2 + 4 + NAME_H // 2, 15
READOUT_INT_W, READOUT_DEC_W, READOUT_H = 44, 42, 22   # must equal tools/gen_readout_strip.py
READOUT_INT_FRAMES, READOUT_DEC_FRAMES = 87, 11        # src/ctrl/ctrl_readout.h
POP_PAD = 6                                     # the renderer's padding round a menu's options (shadow_skin.py POP_PAD)

# ---- MAIN (page x, width, title): BAND | SPECTRUM (the live area, the strip under it) | DYNAMIC
BANKS = {"MAIN": ((12, 208, "BAND"), (228, 908, "SPECTRUM"), (1144, 124, "DYNAMIC")),
         "UTILITY": ((12, 180, ""), (216, 336, "SETTINGS"), (574, 336, "DSP"), (932, 336, "ABOUT"))}
ROW_CY = tuple(TOP + y for y in (128, 258, 388, 518))   # the knob rows (layout y): page 128 .. 518, clear of the Q squares
BAND_CX, KNOB_CX, DYN_CX = 66, 160, 1206        # the band buttons, BAND's knobs, DYNAMIC's knobs
BTN = 52                                        # a band button, square
BTN_CY0, BTN_PITCH = TOP + 114, 76              # band 1's centre (page 114), then every 76 px: page 114 .. 570
STRIP_Y, STRIP_H, STRIP_W, STRIP_PITCH = TOP + 595, 34, 140, 152   # the strip under the live area: page y 578..612, six of 140 px
STRIP_CX0 = 232 + STRIP_W // 2                  # AUDITION's centre; the six fill x 232..1132 (the live area's width)
STRIP = ("audition", "sel_shape", "sel_slope", "sel_place", "sel_bus", "sel_duck")
AUD_FRAMES = 5                                  # (1.1.2) AUDITION's strip: off, off, on, on, on (aud_look 0 = the first, 1 = the last):
                                                # 5 x 34 = 170 px, taller than its 140 px width (MPC shrinks a wider strip whole: 1.1.1's
                                                # 2 frames showed as two squashed buttons)
LOOK_FRAMES = 4                                 # look_<n>: off, on, off + selected, on + selected (src/engine/plugin.c looks())

# ---- UTILITY
IO_CX = (55, 149)                               # the IN and OUT pairs (bars 20 px either side)
BAR_TOP, BAR_H = 86, 470                        # the meters (page y 86..556; names at 64, dB numbers at 571: inside the bank, 10..618)
UT_LX, UT_RX = 300, 468                         # SETTINGS' two columns (1.1.4)
LOGO_W, LOGO_H, LOGO_Y = 178, 164, 50           # (1.1.4) the user's logo at the top of ABOUT (page y 50..214)
DSP_ROW0, DSP_PITCH, DSP_RW = 129, 104, 240     # DSP: a readout's centre (its name above it), their pitch, their width
RESET_W, RESET_H = 150, 36                      # RESET PEAK (as CTRL MultiBand's)
SKIN_W, SKIN_H = 200, 36                        # the SKIN menu's field (as CTRL MultiBand's)
TILT_W, TILT_H = SKIN_W, 36                     # the TILT menu's field (1.1.7: as wide as SKIN's; its list 3 rows of 2)
SEND_W = 150                                    # the SEND BUS menu's field and the DUCK LINK readout
BTN_ROW = 316                                   # NOTES, SENDER, POST (page y of their tops)
BOTTOM_CY = 548                                 # TILT, RESET PEAK, SKIN (page y of their centres)

# ---- Q-Link rings (tools/qlink_rings.py): each column's ring a 40 x 40 square at (page x, page y), only MPC's Q marker showing.
# The banks' top left, 2 px inside the border, 2 px under the 30 px title bar (page y 42).
RING_AT = {"MAIN": {0: (14, 42, 40), 1: (1146, 42, 40)}, "UTILITY": {0: (218, 42, 40)}}
# (1.1.2) touch on the graph, as the standalone 1.0.x: an MPC touch pad over the live area (page x, y, w, h), writing touch_x, touch_y
# (tools/skin_post.py touch_pad(); the gesture: src/engine/plugin.c touch())
TOUCH_PAD = {"page": "MAIN", "box": (T["kGraphX"], T["kGraphY"], T["kGraphW"], T["kGraphH"]), "x": "touch_x", "y": "touch_y"}
POP_ROWS_FIRST = ("send_bus", "tilt")          # (1.1.5) 2 x 4 SEND BUS reads 1 2 3 4 / 5 6 7 8; (1.1.6) TILT 2 x 3 (tools/skin_post.py rows_first())
RING_SMALL = {}                                 # (the knob-relative squares: not used, RING_AT places them)

SKINS = ("asheville", "beta", "manager", "ogre")   # = params.def SKIN's options; the first is layout.conf
DEFAULT_SKIN = "manager"                        # (the user, 2026-11-27) a fresh install shows MANAGER (tools/skinset.py ACTIVE)
SKIN_INDEX = {s: i for i, s in enumerate(SKINS)}   # = src/eq/theme.h kSkin's order
MGR_METERS = "art/mgr_"                         # MANAGER's copies of the meter and dB-number strips (tools/mgr_meters.py)
METER = "art/meter_eq.png"                      # the IN / OUT bars, BAR_H tall (tools/gen_eq_art.py)


def _skin(name, layout, css, knob, centre):
    return {"ART": "art/%s/" % name, "OUT": os.path.join(ROOT, layout), "CSS": os.path.join(ROOT, css), "KNOB_STRIP": knob,
            "KNOB_CENTER": centre}


_CFG = {"asheville": _skin("ash", "layout.conf", "skin_asheville.css", "art/ash/knob_strip.png", "art/ash/knob_center_strip.png"),
        "beta": _skin("beta", "layout_beta.conf", "skin.css", "art/knob_strip.png", "art/knob_center_strip.png"),
        "manager": _skin("mgr", "layout_manager.conf", "skin_manager.css", "art/mgr/knob_strip.png", "art/mgr/knob_center_strip.png"),
        "ogre": _skin("ogre", "layout_ogre.conf", "skin_ogre.css", "art/ogre/knob_strip.png", "art/ogre/knob_center_strip.png")}
SKIN = "asheville"


def configure(skin):
    global SKIN, C
    SKIN = skin
    globals().update(_CFG[skin])
    C = MGR_P if skin == "manager" else OGR_P if skin == "ogre" else P
    A.use(skin)


def version_text():
    v = json.load(open(os.path.join(ROOT, "vst.json"), encoding="utf-8"))["version"]
    return "%d.%d.%d" % (v // 1000, v // 100 % 10, v // 10 % 10)


def theme():
    """The renderer's colour variables (tools/html_art.py THEME; shadow_skin.py's Python-drawn parts read the same lines)."""
    t = {"bg": C.BG, "panel": C.BG, "line": C.BORDER, "ink": C.TEXT, "ink_dim": C.TEXT, "ink_faint": C.TEXT,
         "accent": C.TEXT, "accent_hi": C.TEXT, "knob_face": C.KNOB, "knob_ring": C.GRID, "knob_dot": C.POINTER,
         "lcd": A.FACE, "box": A.FACE, "seg_active": A.SEG_ON, "seg_inactive": A.FACE,
         "seg_active_tx": A.TITLE_ON_TEXT or A.TITLE_TEXT, "btn_on": C.BTN_PRESS}
    # (house style, from CTRL Giant) MPC rings the Q-Link column in use; tools/skin_post.py sizes them (tools/qlink_rings.py)
    return ["theme_%s=%s" % kv for kv in t.items()] + ["art_css=%s" % os.path.basename(CSS), "qlink_bounds=column"]


def css():
    return ("/* generated by tools/gen_layout.py from tools/palette.py -- edit those, not this file.\n"
            " * Loaded after the renderer's default.css (layout art_css=): colours the parts the theme_* lines do not reach. */\n"
            ".slider-well { fill: #%s; stroke: #%s; stroke-width: 1; }\n"
            ".slider-fill { fill: #%s; }\n"
            ".slider-thumb { fill: #%s; stroke: #%s; stroke-width: 1.5; }\n"
            ".knob-pointer, .knob-arc { stroke: #%s; }\n"
            ".text { fill: #%s; }\n"
            ".frame-rule { display: none; }\n"
            "/* buttons and menus (the house style, 2026-11-12): flat, no sheen or shadow; rounded; a closed menu a rounded dark box */\n"
            ":root { --sheen: 0; --shadow: none; }\n"
            ".seg-sheen, .button-sheen { display: none; }\n"
            ".seg-bg { rx: %dpx; ry: %dpx; }\n"
            ".seg[style*=\"--fill:#%s\"] .seg-tx { fill: #%s; }\n"
            ".button-tx { fill: #%s; }\n"
            ".tile { fill: #%s; }\n"
            ".tile-border { stroke: #%s; }\n"
            ".box { stroke: none; rx: %dpx; ry: %dpx; }\n") % (C.WELL, C.BORDER, C.KNOB, C.KNOB, C.POINTER, C.POINTER, C.TEXT,
                                                                C.BTN_RADIUS, C.BTN_RADIUS, A.FACE, A.TEXT_OFF, C.BTN_ON_TEXT, C.BG,
                                                                C.BORDER, C.BTN_RADIUS, C.BTN_RADIUS)


def text(cx, cy, label, size=1.5, color=None, extra=""):
    return ['text cx=%d cy=%d label="%s" size=%g weight=600%s%s' % (cx, cy, label, size, " color=%s" % color if color else "", extra)]


def tab(name):
    return ["[tab %s]" % name, "art file=%spage_%s.png fit=stretch" % (ART, name.lower())]


def titles(page):
    """The banks are the page picture (tools/gen_eq_art.py); their titles go on their title bars."""
    L = []
    for x, w, title in BANKS[page]:
        if title:
            L += ['text cx=%d cy=%d label="%s" size=1.8 weight=700 spacing=1 color=%s' % (x + w // 2, TITLE_Y, title, A.TITLE_TEXT)]
    return L


def knob(cx, cy, key, label, strip=None):
    """A knob and its name (the page's own text, ns=0: house rule since 2026-11-11)."""
    strip = strip or KNOB_STRIP
    return ['knob cx=%d cy=%d r=%d label="%s" key=%s strip=%s frames=%d ns=0 vy=%d' % (cx, cy, R, label, key, strip, KNOB_FRAMES,
                                                                                     NAME_H + 2),
            'text cx=%d cy=%d label="%s" size=%g weight=600' % (cx, cy - (2 * R + 10) // 2 + KNOB_NAME_Y + NAME_H // 2, label,
                                                                KNOB_NAME_PX / 10)]


def switch(cx, top, key, label):
    """An ON/OFF switch (a tap toggle, never on a Q-Link), its name the page's own text."""
    cy = top + SW_H // 2
    return ['toggle cx=%d cy=%d w=%d h=%d label="%s" key=%s img=%sswitch_off.png img_on=%sswitch_on.png ns=0' % (
        cx, cy, SW_W, SW_H, label, key, ART, ART),
            'text cx=%d cy=%d label="%s" size=%g weight=600' % (cx, cy + SW_NAME_DY, label, SW_NAME_PX / 10)]


def picture_button(cx, cy, w, h, key, look, strip, frames):
    """A button whose look the engine sets (a meter strip, `look`), with a nearly invisible tap area on top (`key`, a TRIG: MPC sends
    the finger going down and lifting, src/engine/plugin.c), as CTRL DJ's blink()."""
    hit = "art/hit_%dx%d.png" % (w, h)
    return ["meter cx=%d cy=%d w=%d h=%d key=%s strip=%s frames=%d" % (cx, cy, w, h, look, strip, frames),
            'button cx=%d cy=%d w=%d h=%d label="" key=%s img=%s img_on=%s' % (cx, cy, w, h, key, hit, hit)]


def popup(cx, cy, w, h, key):
    """A menu: the skin's field picture with an arrow, the value the renderer's text, the open list on the skin's plate."""
    return ["art file=%smenu_%dx%d.png x=%d y=%d w=%d h=%d" % (ART, w, h, cx - w // 2, cy - h // 2, w, h),
            narrow('popup cx=%d cy=%d w=%d h=%d label="" key=%s field=none accent=%s img=%slist_%s.png' % (cx, cy, w, h, key,
                                                                                                         A.TEXT_ON, ART, key))]


def narrow(line):
    """A menu opens no wider than its field (house rule, 2026-11-12): one column of options its width less the list's padding."""
    w = int(re.search(r" w=(\d+)", line).group(1))
    return line + " cw=%d cols=1" % (w - 2 * POP_PAD)


def readout(cx, cy, key):
    """The dB number centred on cx: the whole-dB strip (right-aligned) and the tenth + "dB" strip (left-aligned) side by side."""
    left = cx - (READOUT_INT_W + READOUT_DEC_W) // 2
    return ["meter cx=%d cy=%d w=%d h=%d key=%s_db_i strip=art/readout_int.png frames=%d"
            % (left + READOUT_INT_W // 2, cy, READOUT_INT_W, READOUT_H, key, READOUT_INT_FRAMES),
            "meter cx=%d cy=%d w=%d h=%d key=%s_db_t strip=art/readout_dec.png frames=%d"
            % (left + READOUT_INT_W + READOUT_DEC_W // 2, cy, READOUT_DEC_W, READOUT_H, key, READOUT_DEC_FRAMES)]


def tags():
    """The two marker strips (64 frames, the instance number: params.def TAG), pixel-exact around the live area (src/eq/theme.h):
    tag A 5 px above its left end, tag B 2 px below its right end. A strip is 96 x 3 px a frame: 96 x 192 in all, taller than wide."""
    L = []
    for name, dx, dy in (("tag_a", T["kTagAX"], T["kTagAY"]), ("tag_b", T["kTagBX"], T["kTagBY"])):
        x, y = T["kGraphX"] + dx, T["kGraphY"] + dy + TOP     # top left, layout y
        L.append("meter cx=%d cy=%d w=%d h=%d key=tag strip=art/%s.png frames=64" % (x + T["kTagW"] // 2, y + T["kTagH"] // 2,
                                                                                   T["kTagW"], T["kTagH"], name))
    return L


def cols(line, n, w):
    """A menu's open list n columns wide over its w px field (the renderer fills them column by column: POP_ROWS_FIRST turns them)."""
    if not line.startswith("popup"):
        return line
    return re.sub(r" cw=\d+ cols=1", " cw=%d cols=%d" % ((w - 2 * POP_PAD - (n - 1) * 2) // n, n), line)


def strip_cx(i):
    return STRIP_CX0 + i * STRIP_PITCH


def page_main():
    L = tab("MAIN") + titles("MAIN")
    # BAND: the band buttons (their pictures: art/<skin>/band_<n>.png, 4 frames), the knob column (Q-Link bank A)
    for b in range(7):
        L += picture_button(BAND_CX, BTN_CY0 + b * BTN_PITCH, BTN, BTN, "tap_%d" % (b + 1), "look_%d" % (b + 1),
                            "%sband_%d.png" % (ART, b + 1), LOOK_FRAMES)
    for cy, (k, lab, strip) in zip(ROW_CY, (("sel_gain", "GAIN", KNOB_CENTER), ("sel_freq", "FREQ", None), ("sel_q", "Q", None),
                                           ("out_gain", "OUT", None))):
        L += knob(KNOB_CX, cy, k, lab, strip)
    # DYNAMIC (Q-Link bank B)
    for cy, (k, lab, strip) in zip(ROW_CY, (("sel_thresh", "THRESH", None), ("sel_range", "RANGE", KNOB_CENTER),
                                           ("sel_attack", "ATTACK", None), ("sel_release", "RELEASE", None))):
        L += knob(DYN_CX, cy, k, lab, strip)
    # SPECTRUM: the marker strips round the live area; the strip of buttons and menus under it
    L += tags()
    for i, key in enumerate(STRIP):
        cx = strip_cx(i)
        if key == "audition":
            L += picture_button(cx, STRIP_Y, STRIP_W, STRIP_H, "aud_tap", "aud_look", ART + "audition.png", AUD_FRAMES)
        elif key == "sel_duck":
            L.append('toggle cx=%d cy=%d w=%d h=%d label="DUCK" key=sel_duck img=%sduck_off.png img_on=%sduck_on.png ns=0' % (
                cx, STRIP_Y, STRIP_W, STRIP_H, ART, ART))
        else:
            L += popup(cx, STRIP_Y, STRIP_W, STRIP_H, key)
    L.append('qlinks "MAIN" = sel_gain,sel_freq,sel_q,out_gain,sel_thresh,sel_range,sel_attack,sel_release,-,-,-,-,-,-,-,-')
    return L


def page_utility():
    L = tab("UTILITY") + titles("UTILITY")
    # the meters: IN (after INPUT) and OUT, their names above, their dB numbers under
    for pcx, stem, lab in zip(IO_CX, ("in", "out"), ("IN", "OUT")):
        for dx, side in ((-20, "l"), (20, "r")):
            L.append("meter cx=%d cy=%d w=36 h=%d key=m_%s_%s strip=%s frames=21" % (pcx + dx, TOP + BAR_TOP + BAR_H // 2, BAR_H,
                                                                                  stem, side, METER))
        L += readout(pcx, TOP + BAR_TOP + BAR_H + 15, stem) + text(pcx, TOP + BAR_TOP - 22, lab)
    # SETTINGS (1.1.6, the user's arrangement). Left: INPUT (Q-Link bank A), NOTES. Right: DUCK LINK (its name centred over it),
    # SEND BUS (its list 2 rows of 4, ending above the buttons), then SENDER and POST side by side, level with NOTES. TILT across the
    # bottom, centred in the bank, level with RESET PEAK; its list 2 rows of 3, above the field, clear of the buttons.
    lx, rx = UT_LX, UT_RX
    L += knob(lx, ROW_CY[0], "in_gain", "INPUT")
    L.append('readout cx=%d cy=%d w=%d h=40 label="DUCK LINK" key=link label_align=center' % (rx, TOP + DSP_ROW0, SEND_W))
    by = TOP + 196                                # (1.1.7) DUCK LINK's name level with the top of INPUT's dot ring, as DSP LOAD's
    L += text(rx, by - TILT_H // 2 - 14, "SEND BUS", 1.2, extra=" spacing=1")
    L += [cols(l, 4, SEND_W) for l in popup(rx, by, SEND_W, TILT_H, "send_bus")]
    L += switch(lx, TOP + BTN_ROW, "notes", "NOTES")
    L += switch(rx - 38, TOP + BTN_ROW, "send_on", "SENDER")
    L += switch(rx + 38, TOP + BTN_ROW, "send_post", "POST")   # (1.1.7) always shown; the engine holds it off while SENDER is off
    x, w, _ = BANKS["UTILITY"][1]
    ty = TOP + BOTTOM_CY
    L += text(x + w // 2, ty - TILT_H // 2 - 14, "TILT", 1.2, extra=" spacing=1")
    L += [cols(l, 2, TILT_W) for l in popup(x + w // 2, ty, TILT_W, TILT_H, "tilt")]
    # DSP: what a beta tester reports (as CTRL MultiBand's)
    x, w, _ = BANKS["UTILITY"][2]
    cx = x + w // 2
    for i, (name, key) in enumerate((("DSP LOAD", "dsp_load"), ("DSP PEAK", "dsp_peak"), ("OVERLOADS", "overloads"), ("BUILD", "build"))):
        L.append('readout cx=%d cy=%d w=%d h=40 label="%s" key=%s' % (cx, TOP + DSP_ROW0 + i * DSP_PITCH, DSP_RW, name, key))
    L.append('button cx=%d cy=%d w=%d h=%d label="" key=diag_rst img=%sbtn_reset_off.png img_on=%sbtn_reset_on.png' % (
        cx, TOP + BOTTOM_CY, RESET_W, RESET_H, ART, ART))
    # ABOUT: the user's logo (docs/logo.png, 1.1.4; tools/gen_eq_art.py art/logo.png, every skin), the name, the credit, the version
    # (from vst.json), the SKIN menu
    x, w, _ = BANKS["UTILITY"][3]
    cx = x + w // 2
    L.append("art file=art/logo.png x=%d y=%d w=%d h=%d fit=contain" % (cx - LOGO_W // 2, TOP + LOGO_Y, LOGO_W, LOGO_H))
    L.append('text cx=%d cy=%d label="CTRL EQ" size=2.6 weight=700 spacing=2' % (cx, TOP + 248))
    L.append('text cx=%d cy=%d label="CREATED BY" size=1.3 weight=600 spacing=1' % (cx, TOP + 290))
    L.append('text cx=%d cy=%d label="TonyAlonso.Tech" size=1.7 weight=600' % (cx, TOP + 314))
    L.append('text cx=%d cy=%d label="VERSION %s" size=1.5' % (cx, TOP + 350, version_text()))
    sy = TOP + BOTTOM_CY                          # the SKIN menu, level with RESET PEAK (1.1.6); after a pick, how to see it: over its name
    L.append('text cx=%d cy=%d label="SKIN" size=1.2 weight=600 spacing=1' % (cx, sy - SKIN_H // 2 - 14))
    for i, line in enumerate(("SAVE YOUR PROJECT, THEN RELOAD IT", "TO SEE THE NEW SKIN")):
        L.append('text cx=%d cy=%d label="%s" size=1.3 weight=700 spacing=1 color=%s when=skin_note:1' % (cx, TOP + 410 + i * 22, line,
                                                                                                         A.TEXT_ON))
    L += popup(cx, sy, SKIN_W, SKIN_H, "skin")
    L.append('qlinks "UTILITY" = in_gain,-,-,-,-,-,-,-,-,-,-,-,-,-,-,-')
    return L


def build():
    L = ["# generated by tools/gen_layout.py -- edit that, not this file"] + theme() + page_main() + page_utility()
    return "\n".join(L) + "\n"


def _to_ogre(v):
    return v.replace("mgr_", "ogre_")


def main():
    # MANAGER's and OGRE's meters and dB numbers: recoloured copies of art/'s (tools/mgr_meters.py)
    check = "--check" in sys.argv
    stale = mgr_meters.sync(ROOT, os.path.join(ROOT, "art"), check, os.path.basename(MGR_METERS))
    stale += mgr_meters.sync(ROOT, os.path.join(ROOT, "art"), check, os.path.basename(_to_ogre(MGR_METERS)), mgr_meters.OGRE_MAP)
    if check and stale:
        sys.exit("%s out of date (run tools/gen_layout.py)" % ", ".join(stale))
    outs = {}
    for skin in SKINS:
        configure(skin)
        text_ = build()
        if skin == "manager":
            text_ = mgr_meters.rewrite(text_, MGR_METERS)
        elif skin == "ogre":
            text_ = mgr_meters.rewrite(text_, _to_ogre(MGR_METERS))
        outs[OUT] = text_
        outs[CSS] = css()
    configure("asheville")
    if check:
        bad = [os.path.basename(p) for p, t in outs.items() if not os.path.exists(p) or open(p, encoding="utf-8").read() != t]
        if bad:
            sys.exit("%s out of date (run tools/gen_layout.py)" % ", ".join(bad))
        print("the four layouts and their css up to date")
        return
    for p, t in outs.items():
        open(p, "w", encoding="utf-8", newline="\n").write(t)
    print("wrote layout.conf (ASHEVILLE), layout_beta.conf (BETA), layout_manager.conf (MANAGER), layout_ogre.conf (OGRE) and their css")


configure(os.environ.get("SKIN", "asheville"))

if __name__ == "__main__":
    main()
