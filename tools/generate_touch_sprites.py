#!/usr/bin/env python3
"""Generate the on-screen touch control sprites (Data/Sprites/touch).

The buttons reuse the HUD's own art so they sit naturally next to it: the
wooden bezel is cut from the overhead-map frame (infobar046), and the glossy
green orbs use the palette of the weapon icons (infobar021-025).

Run from the repository root:  python3 tools/generate_touch_sprites.py
Requires Pillow. Output is deterministic, so re-running only changes files
when this script changes.
"""

import math
import os
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFilter

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
INFOBAR = os.path.join(ROOT, "Data", "Sprites", "infobar")
OUT_DIR = os.path.join(ROOT, "Data", "Sprites", "touch")

SIZE = 256            # final sprite size
SS = 4                # supersampling factor for smooth edges
BIG = SIZE * SS

# Order must match the TOUCH_SObjType enum in sobjtypes.h
SPRITES = [
    "ring",
    "stick_base",
    "stick_nub",
    "orb_fire",
    "orb_jetpack",
    "orb_drop",
    "orb_next_weapon",
    "orb_camera",
    "orb_pause",
    "orb_back",
]

ORB_EDGE = (46, 138, 2)
ORB_MID = (86, 212, 6)
ORB_CENTER = (196, 254, 64)
GLYPH_LIGHT = (226, 255, 150)
GLYPH_DARK = (24, 70, 0)


def load_dual(index):
    base = os.path.join(INFOBAR, "infobar%03d" % index)
    color = Image.open(base + ".jpg").convert("RGB")
    alpha = Image.open(base + ".png").convert("L")
    color.putalpha(alpha)
    return color


def radial_mask(size, inner, outer, feather):
    """Alpha mask that is opaque between inner and outer radius (fractions of half-size)."""
    mask = Image.new("L", (size, size), 0)
    px = mask.load()
    half = size / 2.0
    for y in range(size):
        dy = (y + 0.5 - half) / half
        for x in range(size):
            dx = (x + 0.5 - half) / half
            r = math.hypot(dx, dy)
            a = 1.0
            if r < inner:
                a = max(0.0, 1.0 - (inner - r) / feather)
            if r > outer:
                a = 0.0
            px[x, y] = int(255 * a)
    return mask


def wooden_ring(glow_strength):
    """Wooden bezel from the overhead map frame; the inner green glow is kept but dimmed."""
    frame = load_dual(46).resize((SIZE, SIZE), Image.LANCZOS)
    wood_mask = radial_mask(SIZE, 0.80, 1.0, 0.02)
    glow_mask = radial_mask(SIZE, 0.62, 0.80, 0.10)
    glow_mask = glow_mask.point(lambda v: int(v * glow_strength))
    alpha = ImageChops.lighter(wood_mask, glow_mask)
    alpha = ImageChops.multiply(alpha, frame.getchannel("A"))
    frame.putalpha(alpha)
    return frame


def glass_disc(radius_frac, rgba):
    disc = Image.new("RGBA", (BIG, BIG), (0, 0, 0, 0))
    d = ImageDraw.Draw(disc)
    r = BIG / 2 * radius_frac
    c = BIG / 2
    d.ellipse((c - r, c - r, c + r, c + r), fill=rgba)
    return disc.resize((SIZE, SIZE), Image.LANCZOS)


def lerp(a, b, t):
    return tuple(int(round(a[i] + (b[i] - a[i]) * t)) for i in range(3))


def orb(radius_frac=0.92):
    """Glossy green sphere in the style of the weapon icons."""
    img = Image.new("RGBA", (BIG, BIG), (0, 0, 0, 0))
    px = img.load()
    c = BIG / 2.0
    r = c * radius_frac
    # light comes from the lower right in the weapon icons (bright spot at ~(0.4, 0.4) of radius)
    hx, hy = c + r * 0.30, c + r * 0.30
    for y in range(BIG):
        for x in range(BIG):
            d = math.hypot(x + 0.5 - c, y + 0.5 - c)
            if d > r:
                continue
            t = min(1.0, math.hypot(x + 0.5 - hx, y + 0.5 - hy) / (r * 1.25))
            if t < 0.5:
                col = lerp(ORB_CENTER, ORB_MID, t / 0.5)
            else:
                col = lerp(ORB_MID, ORB_EDGE, (t - 0.5) / 0.5)
            edge = (d / r) ** 6                          # darker rim
            col = lerp(col, (20, 60, 0), edge * 0.55)
            px[x, y] = col + (255,)
    # specular highlight on the upper left
    shine = Image.new("L", (BIG, BIG), 0)
    sd = ImageDraw.Draw(shine)
    sd.ellipse((c - r * 0.70, c - r * 0.86, c + r * 0.25, c - r * 0.22), fill=150)
    shine = shine.filter(ImageFilter.GaussianBlur(BIG * 0.03))
    white = Image.new("RGBA", (BIG, BIG), (255, 255, 255, 0))
    white.putalpha(ImageChops.multiply(shine, img.getchannel("A")))
    img = Image.alpha_composite(img, white)
    return img


def emboss(img, draw_glyph):
    """Draw a glyph twice: a dark offset outline, then the light face."""
    dark = Image.new("L", (BIG, BIG), 0)
    draw_glyph(ImageDraw.Draw(dark), grow=BIG * 0.018)
    dark = ImageChops.offset(dark, int(BIG * 0.010), int(BIG * 0.012))
    light = Image.new("L", (BIG, BIG), 0)
    draw_glyph(ImageDraw.Draw(light), grow=0)
    out = img.copy()
    shade = Image.new("RGBA", (BIG, BIG), GLYPH_DARK + (0,))
    shade.putalpha(dark.point(lambda v: int(v * 0.85)))
    out = Image.alpha_composite(out, shade)
    face = Image.new("RGBA", (BIG, BIG), GLYPH_LIGHT + (0,))
    face.putalpha(light)
    out = Image.alpha_composite(out, face)
    return out


C = BIG / 2.0
U = BIG / 2.0 * 0.92      # orb radius in pixels; glyph coordinates are fractions of it


def P(x, y):
    return (C + x * U, C + y * U)


def line(d, pts, width, grow):
    w = int(width * U + grow * 2)
    d.line([P(*p) for p in pts], fill=255, width=w, joint="curve")
    for p in (pts[0], pts[-1]):
        x, y = P(*p)
        d.ellipse((x - w / 2, y - w / 2, x + w / 2, y + w / 2), fill=255)


def poly(d, pts, grow):
    d.polygon([P(*p) for p in pts], fill=255)
    if grow:
        d.line([P(*p) for p in pts + [pts[0]]], fill=255, width=int(grow * 2), joint="curve")


def glyph_fire(d, grow):
    r = 0.42
    w = int(0.11 * U + grow * 2)
    d.ellipse((C - r * U - w / 2, C - r * U - w / 2, C + r * U + w / 2, C + r * U + w / 2), outline=255, width=w)
    for a in range(4):
        ang = a * math.pi / 2
        line(d, [(math.cos(ang) * 0.20, math.sin(ang) * 0.20), (math.cos(ang) * 0.66, math.sin(ang) * 0.66)], 0.10, grow)
    dot = 0.08 * U + grow
    d.ellipse((C - dot, C - dot, C + dot, C + dot), fill=255)


def glyph_jetpack(d, grow):
    for oy in (-0.24, 0.12):
        line(d, [(-0.40, oy + 0.20), (0.0, oy - 0.20), (0.40, oy + 0.20)], 0.15, grow)


def glyph_drop(d, grow):
    ew, eh = 0.30, 0.38
    cy = -0.18
    bbox = (C - ew * U - grow, C + (cy - eh) * U - grow, C + ew * U + grow, C + (cy + eh * 0.85) * U + grow)
    d.ellipse(bbox, fill=255)
    poly(d, [(-0.26, 0.38), (0.26, 0.38), (0.0, 0.68)], grow)


def glyph_next_weapon(d, grow):
    # clockwise arc (screen coordinates, angles grow clockwise) ending in an arrowhead: "next"
    r = 0.42
    w = int(0.14 * U + grow * 2)
    box = (C - r * U, C - r * U, C + r * U, C + r * U)
    d.arc(box, start=-50, end=200, fill=255, width=w)
    end = math.radians(200)
    ex, ey = math.cos(end) * r, math.sin(end) * r
    dx, dy = -math.sin(end), math.cos(end)          # direction of travel at the arc's end
    nx, ny = -dy, dx
    tip = (ex + dx * 0.26, ey + dy * 0.26)
    poly(d, [tip, (ex + nx * 0.22 - dx * 0.04, ey + ny * 0.22 - dy * 0.04),
             (ex - nx * 0.22 - dx * 0.04, ey - ny * 0.22 - dy * 0.04)], grow)


def glyph_camera(d, grow):
    g = grow
    d.rounded_rectangle((C - 0.56 * U - g, C - 0.30 * U - g, C + 0.56 * U + g, C + 0.40 * U + g), radius=int(0.12 * U), fill=255)
    d.rectangle((C - 0.20 * U - g, C - 0.44 * U - g, C + 0.16 * U + g, C - 0.26 * U + g), fill=255)
    lens = 0.20 * U
    if grow == 0:
        d.ellipse((C - lens, C + 0.05 * U - lens, C + lens, C + 0.05 * U + lens), fill=0)
        inner = lens * 0.55
        d.ellipse((C - inner, C + 0.05 * U - inner, C + inner, C + 0.05 * U + inner), fill=255)


def glyph_pause(d, grow):
    g = grow
    for x0 in (-0.36, 0.12):
        d.rounded_rectangle((C + x0 * U - g, C - 0.44 * U - g, C + (x0 + 0.24) * U + g, C + 0.44 * U + g), radius=int(0.05 * U), fill=255)


def glyph_back(d, grow):
    line(d, [(0.44, 0.0), (-0.20, 0.0)], 0.17, grow)
    poly(d, [(-0.52, 0.0), (-0.10, -0.40), (-0.10, 0.40)], grow)


def make_orb_button(glyph):
    img = emboss(orb(), glyph)
    return img.resize((SIZE, SIZE), Image.LANCZOS)


def make_stick_base():
    ring = wooden_ring(0.55)
    glass = glass_disc(0.82, (8, 22, 4, 110))
    img = Image.alpha_composite(glass, ring)
    marks = Image.new("RGBA", (BIG, BIG), (0, 0, 0, 0))
    d = ImageDraw.Draw(marks)
    for a in range(4):
        ang = a * math.pi / 2
        cx, cy = math.cos(ang) * 0.62, math.sin(ang) * 0.62
        nx, ny = math.cos(ang), math.sin(ang)
        tx, ty = -ny, nx
        pts = [(cx + nx * 0.10, cy + ny * 0.10), (cx - nx * 0.04 + tx * 0.11, cy - ny * 0.04 + ty * 0.11),
               (cx - nx * 0.04 - tx * 0.11, cy - ny * 0.04 - ty * 0.11)]
        d.polygon([P(*p) for p in pts], fill=ORB_MID + (200,))
    marks = marks.resize((SIZE, SIZE), Image.LANCZOS)
    return Image.alpha_composite(img, marks)


def make_stick_nub():
    img = orb(0.90)
    d = ImageDraw.Draw(img)
    for rr in (0.30, 0.52):
        r = rr * U
        d.ellipse((C - r, C - r, C + r, C + r), outline=(40, 110, 0, 150), width=int(BIG * 0.012))
    return img.resize((SIZE, SIZE), Image.LANCZOS)


def main():
    os.makedirs(OUT_DIR, exist_ok=True)
    builders = {
        "ring": lambda: wooden_ring(0.6),
        "stick_base": make_stick_base,
        "stick_nub": make_stick_nub,
        "orb_fire": lambda: make_orb_button(glyph_fire),
        "orb_jetpack": lambda: make_orb_button(glyph_jetpack),
        "orb_drop": lambda: make_orb_button(glyph_drop),
        "orb_next_weapon": lambda: make_orb_button(glyph_next_weapon),
        "orb_camera": lambda: make_orb_button(glyph_camera),
        "orb_pause": lambda: make_orb_button(glyph_pause),
        "orb_back": lambda: make_orb_button(glyph_back),
    }
    for i, name in enumerate(SPRITES):
        path = os.path.join(OUT_DIR, "touch%03d.png" % i)
        builders[name]().save(path, optimize=True)
        print("wrote", os.path.relpath(path, ROOT), "(%s)" % name)
    return 0


if __name__ == "__main__":
    sys.exit(main())
