#!/usr/bin/env python3
"""CTRL Ultra's own knob (its ASHEVILLE skin; our own drawing after the user's examples, 2026-12-01: docs/knobexample.png for the
knob, docs/knobring.png for the ring round it): a glossy black skirt with eight soft flutes and a white pointer bar on it, a black rim, a
large spun aluminium cap (two thirds of the knob) whose sheen stays put while the skirt turns, a soft shadow, and a ring of white ticks
round it: white bars, eleven long and ten short, over a 300-degree sweep (the band see-through). A library: tools/gen_ash_art.py calls strip().

  strip(kind)   a 128-frame filmstrip of 78 x 78 frames (the house knob size, r = 35), the pointer sweeping -135..+135 degrees.
                kind "ring" or "plain": the ticks; "center": the 12 o'clock tick longer and brighter (a centre-focused knob).
Drawn 4x larger and scaled down; deterministic.

    tools/ultra_knob.py [preview.png]     a preview of a few frames
"""
import math

from PIL import Image, ImageDraw, ImageFilter

FW, FRAMES, SS = 78, 128, 4
SWEEP = 300.0                                 # (the user's knobring.png: its bars run from 7 to 5 o'clock, 300 degrees)



def angle(k, n=FRAMES):
    return -SWEEP / 2 + SWEEP * k / (n - 1)


RING_R0 = 0.707                              # the ring band's inner edge (fraction of the frame's radius; the user's knobring.png)
TICK_N, TICK_IN, TICK_LONG, TICK_SHORT, TICK_BAR = 21, 0.734, 0.962, 0.872, 0.036   # its bars: every 15 degrees over the sweep


def _ticks(kind):
    """The knob ring (the user's knobring.png, 2026-12-01: "just the white"): its white bars alone over whatever is behind the knob,
    long and short in turn, every 15 degrees over the 300-degree sweep; "center": the 12 o'clock bar wider."""
    big = FW * SS
    c = big / 2.0
    Rf = FW / 2.0 * SS
    img = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    bars = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    bd = ImageDraw.Draw(bars)
    for i in range(TICK_N):
        t = math.radians(-SWEEP / 2 + SWEEP * i / (TICK_N - 1))
        major = i % 2 == 0
        mid = kind == "center" and i == TICK_N // 2
        w = TICK_BAR * Rf * (1.35 if mid else 1.0) / 2.0
        r0, r1 = TICK_IN * Rf, (TICK_LONG if major else TICK_SHORT) * Rf
        ux, uy, nx, ny = math.sin(t), -math.cos(t), math.cos(t), math.sin(t)       # along the bar, across it
        pts = [(c + ux * r0 - nx * w, c + uy * r0 - ny * w), (c + ux * r1 - nx * w, c + uy * r1 - ny * w),
               (c + ux * r1 + nx * w, c + uy * r1 + ny * w), (c + ux * r0 + nx * w, c + uy * r0 + ny * w)]
        bd.polygon(pts, fill=(246, 246, 244, 255))                          # white
    img.alpha_composite(bars)
    return img.resize((FW, FW), Image.LANCZOS)


KNOB_R = 27.3                                # the knob, inside the ring band's inner edge (frame units)
CAP_K, RIM_K, FLUTES = 0.665, 0.70, 8        # the cap's radius, the black rim round it, the skirt's flutes (the user's knobexample.png)
PTR_R0, PTR_R1, PTR_W = 0.69, 0.91, 0.06    # the white pointer bar on the skirt (fractions of KNOB_R)

_STATIC = None


LIGHT = -0.80                                # the light's direction: from the top left (radians clockwise from 12 o'clock)
COLLAR_B, COLLAR_A, SCOOP_K, LOBE_W = 0.925, 0.035, 1.4, 0.35   # the collar's wavy edge: mean radius, half its swing, how flat the lobes are


def _edge(phi):
    """The collar's edge (fraction of the knob's radius) at angle phi on the knob, and its slope: flat lobes, S-shaped scoops."""
    c = math.cos(FLUTES * phi) + LOBE_W                                     # (LOBE_W: the lobes wider than the scoops)
    k = math.tanh(SCOOP_K * (1.0 + LOBE_W))
    s = math.tanh(SCOOP_K * c) / k
    ds = -SCOOP_K * FLUTES * math.sin(FLUTES * phi) * (1.0 - math.tanh(SCOOP_K * c) ** 2) / k
    return COLLAR_B + COLLAR_A * s, COLLAR_A * ds


def _skirt(deg):
    """The glossy black skirt turned to deg: the black rim round the cap, the raised collar with its wavy knurled edge (a bright bevel
    where the light falls on it, a shadow just outside), the lower lip, its rounded outer edge, and the white pointer bar."""
    big = FW * SS
    c = big / 2.0
    R = KNOB_R * SS
    rot = math.radians(deg)
    img = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    px = img.load()
    lo, hi = int(c - R - 2), int(c + R + 2)
    for y in range(lo, hi):
        for x in range(lo, hi):
            dx, dy = x + 0.5 - c, y + 0.5 - c
            r = math.hypot(dx, dy)
            if r > R + 1.0 or r < CAP_K * R - 2:
                continue
            q = r / R
            t = math.atan2(dx, -dy)
            lit = math.cos(t - LIGHT)                                       # +1 facing the light
            if q < RIM_K:
                v = 6.0
            else:
                b, db = _edge(t - rot)
                if q < b:                                                    # the collar
                    e = (q - RIM_K) / (b - RIM_K)
                    tang = -db / math.hypot(db, 0.12) * math.sin(t - LIGHT)  # a scoop's flank turned to the light
                    v = 15.0 + 44.0 * max(0.0, lit) ** 2 * e ** 1.5          # its broad gloss
                    z = (q - (b - 0.06)) / 0.06                              # its rounded edge (the bevel), the last 6 %
                    if z > 0:
                        v += (20.0 + 95.0 * max(0.0, lit) ** 1.5 + 30.0 * tang) * z ** 2 * (1.0 - 0.35 * z)
                    if b - q < 0.012:                                        # the crisp light along the edge
                        v += 14.0 + 62.0 * max(0.0, lit + 0.25) ** 1.5
                else:                                                        # the lower lip, glossy too
                    v = 12.0 + 30.0 * max(0.0, lit) ** 2
                    if q - b < 0.025:
                        v *= 0.45 + 0.55 * (q - b) / 0.025                   # the collar's shadow on it
                    if q > 0.95:
                        v += (14.0 + 90.0 * max(0.0, lit) ** 2) * ((q - 0.95) / 0.05) ** 1.5   # its rounded edge
            a = 255 if r <= R else int(255 * max(0.0, 1.0 - (r - R)))
            g = max(0, min(255, int(v)))
            px[x, y] = (g, g, g, a)
    d = ImageDraw.Draw(img)
    w = PTR_W * R
    p0, p1 = PTR_R0 * R, PTR_R1 * R
    bar = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    ImageDraw.Draw(bar).rounded_rectangle((c - w / 2, c - p1, c + w / 2, c - p0), w * 0.2, fill=(238, 238, 236, 255))
    img.alpha_composite(bar.rotate(-deg, resample=Image.BICUBIC, center=(c, c)))
    return img


def _static():
    """The parts that do not turn: the shadow, the skirt's light from above (an overlay), the spun aluminium cap."""
    big = FW * SS
    c = big / 2.0
    R = KNOB_R * SS
    sh = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    ImageDraw.Draw(sh).ellipse((c - R + 2 * SS, c - R + 3 * SS, c + R + 2 * SS, c + R + 3 * SS), fill=(0, 0, 0, 170))
    sh = sh.filter(ImageFilter.GaussianBlur(2.2 * SS))
    light = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    lp = light.load()
    cap = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    cp = cap.load()
    rc = CAP_K * R
    for y in range(big):
        for x in range(big):
            dx, dy = x + 0.5 - c, y + 0.5 - c
            r = math.hypot(dx, dy)
            if r <= R and r > RIM_K * R:                                     # a soft gloss on the skirt's top, shade at the bottom
                lit = math.cos(math.atan2(dx, -dy) - LIGHT)
                lp[x, y] = (255, 255, 255, int(10 * max(0.0, lit) ** 1.5)) if lit > 0 else (0, 0, 0, int(40 * (-lit)))
            if r <= rc + 1.0:                                                # spun aluminium: fine rings, a sheen crossing it
                t = math.atan2(dy, dx)
                q = r / rc
                spin = 4.0 * math.sin(r / SS * 7.1) + 3.0 * math.sin(r / SS * 17.3 + 0.7) + 3.0 * math.sin(r / SS * 41.0 + 1.3)
                sheen = 34.0 * math.cos(2.0 * (t + 0.80)) * (0.25 + 0.75 * q)
                v = 182 + 1.3 * sheen + spin - 8.0 * q
                if q > 0.97:
                    v = 205 + 25 * (-dy / max(r, 1e-6))                     # its bright bevelled edge
                a = 255 if r <= rc else int(255 * max(0.0, 1.0 - (r - rc) / SS))
                g = max(0, min(255, int(v)))
                cp[x, y] = (g, g, min(255, g + 2), a)
    return sh, light, cap.filter(ImageFilter.GaussianBlur(0.3 * SS))


_BODIES = None


def _bodies():
    """The 128 knob bodies (the shadow, the turned skirt, the fixed light and cap), drawn once for every kind of strip."""
    global _BODIES
    if _BODIES is None:
        sh, light, cap = _static()
        _BODIES = []
        for k in range(FRAMES):
            f = sh.copy()
            f.alpha_composite(_skirt(angle(k)))
            f.alpha_composite(light)
            f.alpha_composite(cap)
            _BODIES.append(f.resize((FW, FW), Image.LANCZOS))
    return _BODIES


def strip(kind="ring"):
    ticks = _ticks("center" if kind == "center" else "ring")
    out = Image.new("RGBA", (FW, FW * FRAMES), (0, 0, 0, 0))
    for k, body in enumerate(_bodies()):
        fr = ticks.copy()
        fr.alpha_composite(body)
        out.paste(fr, (0, k * FW))
    return out


if __name__ == "__main__":
    import sys
    pv = Image.new("RGBA", (5 * FW + 20, 2 * FW + 20), (40, 34, 33, 255))
    for row, kind in enumerate(("ring", "center")):
        s = strip(kind)
        for i, k in enumerate((0, 32, 64, 96, 127)):
            pv.alpha_composite(s.crop((0, k * FW, FW, k * FW + FW)), (4 + i * (FW + 3), 10 + row * FW))
    pv = pv.resize((pv.width * 3, pv.height * 3), Image.LANCZOS)
    pv.save(sys.argv[1] if len(sys.argv) > 1 else "ultra_knob_preview.png")
