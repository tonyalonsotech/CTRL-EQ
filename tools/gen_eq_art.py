#!/usr/bin/env python3
"""Draw CTRL EQ's pictures (art/), one folder per skin (art/ash/, art/beta/, art/mgr/, art/ogre/: tools/ash_art.py's palettes), the
places from tools/gen_layout.py, the live area's colours from src/eq/theme.h:

    tools/gen_eq_art.py [--check]

  <skin>/page_main.png      MAIN: BAND | SPECTRUM | DYNAMIC; in SPECTRUM a frame round the live area, and the live area itself as the
                            plugin's still picture without its numbers: the skin's kSkin bg, the frequency lines and the dB lines in
                            exactly the live picture's colours (the overlay paints only while the area shows those: anything else
                            there means a menu covers it)
  <skin>/page_utility.png   UTILITY: the meters' untitled bank, SETTINGS, DSP, ABOUT
  <skin>/band_<n>.png       band n's button, 4 frames (src/engine/plugin.c looks()): off, on, off + selected, on + selected; the band's
                            colour (theme.h kBandColour) as a bar under its number, a ring round it while selected; each frame on its
                            own patch of the page, so the rounded corners show the bank
  <skin>/audition.png       AUDITION, 2 frames (off, on); <skin>/duck_off.png, duck_on.png: DUCK
  <skin>/menu_<w>x<h>.png, <skin>/list_<key>.png   the menus' fields and open lists
  <skin>/switch_off.png, switch_on.png, btn_reset_off.png, btn_reset_on.png   NOTES; RESET PEAK
  mgr/, ogre/ knob_strip.png, knob_center_strip.png   the metal and OGRE knobs (tools/mgr_knob.py, tools/ogre_knob.py); ASHEVILLE's
                            (art/ash/) CTRL Ultra's (tools/ultra_knob.py, 1.1.4); BETA's the house knobs (art/knob_strip.png, tools/beta_knob.py)
  hit_<w>x<h>.png           the nearly invisible tap areas over the band buttons and AUDITION
  tag_a.png, tag_b.png      the marker strips: 64 frames of 96 x 3 px, frame n = instance n (src/eq/overlay.cpp decodeTag)
  meter_eq.png              the IN and OUT bars: the house level bar (tools/gen_meter_strip.py) at gen_layout BAR_H
Deterministic.
"""
import json
import math
import os
import sys
from PIL import Image, ImageDraw

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gen_layout as G  # noqa: E402
import gen_meter_strip as M  # noqa: E402
import ash_art as A  # noqa: E402
import mgr_knob  # noqa: E402
import ogre_knob  # noqa: E402
import ultra_knob  # noqa: E402   (1.1.4: ASHEVILLE's knobs are CTRL Ultra's, the user's call)
from font_path import font  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
T = G.T
FOLDER = {"asheville": "ash", "beta": "beta", "manager": "mgr", "ogre": "ogre"}


def rgb(v):
    return ((v >> 16) & 255, (v >> 8) & 255, v & 255)


def options(key):
    return next(p["options"] for p in json.load(open(os.path.join(ROOT, "params.json"), encoding="utf-8"))["params"] if p["key"] == key)


def still(skin):
    """The live area's still picture without the numbers (= src/eq/graph_renderer.cpp buildBackground())."""
    k = T["skins"][G.SKIN_INDEX[skin]]
    w, h = T["kGraphW"], T["kGraphH"]
    im = Image.new("RGB", (w, h), rgb(k["bg"]))
    d = ImageDraw.Draw(im)

    def x_of(f):
        return int((w - 1) * math.log(f / 20.0) / math.log(1000.0) + 0.5)

    def y_of(db):
        return int(0.5 * h - db / 30.0 * (0.5 * h - 14.0) + 0.5)
    for f in (30, 40, 60, 70, 80, 90, 300, 400, 600, 700, 800, 900, 3000, 4000, 6000, 7000, 8000, 9000):
        d.line((x_of(f), 0, x_of(f), h - 1), fill=rgb(k["gridMinor"]))
    for f in (20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000):
        x = min(x_of(f), w - 1)
        d.line((x, 0, x, h - 1), fill=rgb(k["gridMajor"]))
    for db in range(-30, 31, 10):
        d.line((0, y_of(db), w - 1, y_of(db)), fill=rgb(k["gridZero"] if db == 0 else k["gridMajor"]))
    return im


def page(name, skin):
    panels = [(x, w, "T" if t else "", G.COL_Y - G.TOP, G.COL_H) for x, w, t in G.BANKS[name]]
    im = A.faceplate(panels, os.path.join(ROOT, "art", "src", "page_bg_src.png"), 0, 0).convert("RGBA")
    if name == "MAIN":
        gx, gy, gw, gh = T["kGraphX"], T["kGraphY"], T["kGraphW"], T["kGraphH"]
        bg = rgb(T["skins"][G.SKIN_INDEX[skin]]["bg"])
        big = Image.new("RGBA", (im.width * 2, im.height * 2), (0, 0, 0, 0))
        ImageDraw.Draw(big).rounded_rectangle(((gx - 4) * 2, (gy - 4) * 2, (gx + gw + 4) * 2 - 1, (gy + gh + 4) * 2 - 1), 10,
                                              fill=bg + (255,), outline=A.rgb(A.PANEL_EDGE) + (255,), width=2)
        im.alpha_composite(big.resize(im.size, Image.LANCZOS))
        im.paste(still(skin), (gx, gy))         # exact colours, no smoothing
    return im.convert("RGB")


def on_patch(pg, x, y, pic):
    under = pg.crop((x, y, x + pic.width, y + pic.height)).convert("RGBA")
    under.alpha_composite(pic.convert("RGBA"))
    return under.convert("RGB")


def band_strip(pg, n):
    """Band n's 4 frames: off, on, off + selected, on + selected."""
    s, x, y = G.BTN, G.BAND_CX - G.BTN // 2, G.BTN_CY0 + (n - 1) * G.BTN_PITCH - G.BTN // 2 - G.TOP
    col = rgb(T["kBandColour"][n - 1])
    out = Image.new("RGB", (s, s * G.LOOK_FRAMES))
    for f in range(G.LOOK_FRAMES):
        on, sel = f & 1, f >> 1
        pic = A.switch(str(n), float(on), s, s, font, px=22).convert("RGBA")
        big = Image.new("RGBA", (s * 4, s * 4), (0, 0, 0, 0))
        d = ImageDraw.Draw(big)
        d.rounded_rectangle((14 * 4, 40 * 4, 38 * 4 - 1, 44 * 4 - 1), 8, fill=col + ((255 if on else 90),))
        if sel:
            d.rounded_rectangle((2, 2, s * 4 - 3, s * 4 - 3), 30, outline=col + (255,), width=12)
        pic.alpha_composite(big.resize((s, s), Image.LANCZOS))
        out.paste(on_patch(pg, x, y, pic), (0, f * s))
    return out


def strip_x(i):
    return G.strip_cx(i) - G.STRIP_W // 2, G.STRIP_Y - G.STRIP_H // 2 - G.TOP


def word_button(pg, i, word, t):
    w, h = G.STRIP_W, G.STRIP_H
    x, y = strip_x(i)
    return on_patch(pg, x, y, A.switch(word, t, w, h, font, px=A.fit_px(word, w, font, start=15, pad=8)))


def hit(w, h):
    return Image.new("RGBA", (w, h), (0, 0, 0, 3))


def tag_strip(reversed_):
    cell, w, h = T["kTagCell"], T["kTagW"], T["kTagH"]
    sw = [rgb(c) for c in T["kTagSwatch"]]
    b1, b0 = rgb(T["kTagBit1"]), rgb(T["kTagBit0"])
    out = Image.new("RGB", (w, h * 64))
    d = ImageDraw.Draw(out)
    for inst in range(64):
        ones = 0
        for k in range(12):
            if k < 4:
                c = sw[3 - k] if reversed_ else sw[k]
            elif k < 10:
                one = (inst >> (9 - k)) & 1
                ones += one
                c = b1 if one else b0
            elif k == 10:
                c = b1 if ones & 1 else b0
            else:
                c = sw[3] if reversed_ else sw[0]
            d.rectangle((k * cell, inst * h, k * cell + cell - 1, inst * h + h - 1), fill=c)
    return out


LIST_GAP = 5     # (1.1.2) an open menu list's colours at least this far from the live area's still colours (src/eq/overlay.cpp
                 # kProbeTolerance 2): the overlay must see a list over the graph, or it paints over it (1.1.1 on the user's MPC)


def check_lists(skin, lists):
    k = T["skins"][G.SKIN_INDEX[skin]]
    still_cols = [rgb(k[n]) for n in ("bg", "gridMinor", "gridMajor", "gridZero")]
    plate = rgb(k["menu"])
    for name, im in lists.items():
        px = [p[:3] for p in im.convert("RGBA").getdata() if p[3] == 255]
        top = max(set(px), key=px.count)
        if top != plate:
            sys.exit("%s: its plate is %02x%02x%02x, src/eq/theme.h kSkin %s menu says %06x: set it there" % (name, top[0], top[1], top[2],
                                                                                                         skin, k["menu"]))
        common = {c for c in set(px) if px.count(c) * 100 >= len(px)} if len(set(px)) < 400 else set(px)
        for c in common:
            d = min(max(abs(a - b) for a, b in zip(c, sc)) for sc in still_cols)
            if d < LIST_GAP:
                sys.exit("%s: colour %02x%02x%02x is %d from the live area's colours (src/eq/theme.h kSkin %s): the overlay would paint "
                         "over the open list" % (name, c[0], c[1], c[2], d, skin))


def skin_art(skin):
    G.configure(skin)                           # (it switches ash_art's palette too)
    f = FOLDER[skin] + "/"
    main = page("MAIN", skin)
    o = {f + "page_main.png": main, f + "page_utility.png": page("UTILITY", skin)}
    for n in range(1, 8):
        o[f + "band_%d.png" % n] = band_strip(main, n)
    aud = Image.new("RGB", (G.STRIP_W, G.STRIP_H * G.AUD_FRAMES))     # off, off, on, on, on: taller than wide (gen_layout AUD_FRAMES)
    for fr in range(G.AUD_FRAMES):
        aud.paste(word_button(main, 0, "AUDITION", 1.0 if fr >= 2 else 0.0), (0, fr * G.STRIP_H))
    o[f + "audition.png"] = aud
    o[f + "duck_off.png"], o[f + "duck_on.png"] = word_button(main, 5, "DUCK", 0.0), word_button(main, 5, "DUCK", 1.0)
    for w, h in sorted({(G.STRIP_W, G.STRIP_H), (G.TILT_W, G.TILT_H), (G.SEND_W, G.TILT_H), (G.SKIN_W, G.SKIN_H)}):
        o[f + "menu_%dx%d.png" % (w, h)] = A.menu_field(w, h, font)
    for key, w in (("sel_shape", G.STRIP_W), ("sel_slope", G.STRIP_W), ("sel_place", G.STRIP_W), ("sel_bus", G.STRIP_W),
                   ("tilt", G.TILT_W), ("send_bus", G.SEND_W), ("skin", G.SKIN_W)):
        rows = -(-len(options(key)) // {"send_bus": 4, "tilt": 2}.get(key, 1))     # (1.1.5) SEND BUS: 2 rows of 4; (1.1.7) TILT: 3 of 2
        o[f + "list_%s.png" % key] = A.menu_list(w, rows * 42 - 2 + 2 * G.POP_PAD)
    check_lists(skin, {k: v for k, v in o.items() if "/list_" in k})
    o[f + "switch_off.png"] = A.switch("ON", 0.0, G.SW_W, G.SW_H, font)
    o[f + "switch_on.png"] = A.switch("ON", 1.0, G.SW_W, G.SW_H, font)
    o[f + "btn_reset_off.png"] = A.square("RESET PEAK", 0.0, G.RESET_W, G.RESET_H, font, px=13)
    o[f + "btn_reset_on.png"] = A.square("RESET PEAK", 1.0, G.RESET_W, G.RESET_H, font, px=13)
    return o


def logo():
    """(1.1.4) the ABOUT logo: the user's docs/logo.png fitted to gen_layout LOGO_W x LOGO_H (the same in every skin)."""
    src = Image.open(os.path.join(ROOT, "docs", "logo.png")).convert("RGBA")
    k = min(G.LOGO_W / src.width, G.LOGO_H / src.height)
    return src.resize((round(src.width * k), round(src.height * k)), Image.LANCZOS)


def outputs():
    o = {"logo.png": logo()}
    for skin in G.SKINS:
        o.update(skin_art(skin))
    G.configure("asheville")
    o["mgr/knob_strip.png"], o["mgr/knob_center_strip.png"] = mgr_knob.strip("ring"), mgr_knob.strip("center")
    o["ash/knob_strip.png"], o["ash/knob_center_strip.png"] = ultra_knob.strip("ring"), ultra_knob.strip("center")
    o["ogre/knob_strip.png"], o["ogre/knob_center_strip.png"] = ogre_knob.strip("ring"), ogre_knob.strip("center")
    o["hit_%dx%d.png" % (G.BTN, G.BTN)] = hit(G.BTN, G.BTN)
    o["hit_%dx%d.png" % (G.STRIP_W, G.STRIP_H)] = hit(G.STRIP_W, G.STRIP_H)
    o["tag_a.png"], o["tag_b.png"] = tag_strip(False), tag_strip(True)
    o["meter_eq.png"] = M.build("level", G.BAR_H)
    return o


def main():
    check = "--check" in sys.argv
    bad = []
    for name, im in sorted(outputs().items()):
        path = os.path.join(ROOT, "art", name)
        if check:
            if not os.path.exists(path) or Image.open(path).convert("RGBA").tobytes() != im.convert("RGBA").tobytes():
                bad.append(name)
        else:
            os.makedirs(os.path.dirname(path), exist_ok=True)
            im.save(path, optimize=False)
    if check:
        if bad:
            sys.exit("%s out of date (run tools/gen_eq_art.py)" % ", ".join(bad))
        print("CTRL EQ's art up to date")
    else:
        print("wrote CTRL EQ's pages, buttons, menus, knobs, marker strips and meter to art/")


if __name__ == "__main__":
    main()
