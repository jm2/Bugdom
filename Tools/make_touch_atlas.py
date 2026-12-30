#!/usr/bin/env python3
"""Generate Bugdom's touch-control sprite atlas (Data/Images/TouchControls.tga).

The overlay is drawn by src/System/TouchInput.c; sprite order and atlas geometry
must match touch_controls.h (TouchSpriteId, TOUCH_ATLAS_COLUMNS/ROWS,
TOUCH_SPRITE_FILL).

The art follows the game's own HUD: leaf-green buttons with veins like the
infobar's leaf, the lime-gold accent the menus use for values, cream glyphs with
a dark-bark outline, a packed-dirt stick ring like the bottom bar, and a blue
segmented "rolled-up Rollie" ball for the stick nub.

Everything is procedural and deterministic (fixed random seed), so re-running
the script reproduces the committed asset byte for byte.

Usage: python3 Tools/make_touch_atlas.py [--preview out.png]
Requires Pillow.
"""

import argparse
import math
import os
import random
import struct
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFilter

CELL = 192                  # output pixels per atlas cell
SS = 4                      # supersampling factor
COLUMNS = 4
ROWS = 3
FILL = 0.84                 # sprite diameter / cell size (TOUCH_SPRITE_FILL)

SPRITES = [
    "stick_base",
    "stick_nub",
    "jump",
    "kick",
    "morph",
    "buddy",
    "pause",
    "zoom_in",
    "zoom_out",
    "back",
    "cursor",
]

# Palette (sRGB)
LEAF_LIGHT = (150, 214, 72)
LEAF_MID = (78, 160, 38)
LEAF_DARK = (28, 92, 20)
LEAF_EDGE = (16, 52, 10)
VEIN = (196, 238, 120)
LIME_GOLD = (191, 224, 0)        # menu value color (0.75, 0.88, 0.00)
CREAM = (255, 246, 196)
BARK = (52, 32, 12)
DIRT_LIGHT = (164, 118, 70)
DIRT_DARK = (92, 60, 30)
ROLLIE_LIGHT = (120, 170, 255)
ROLLIE_MID = (40, 92, 220)
ROLLIE_DARK = (14, 34, 110)

S = CELL * SS               # supersampled cell size
C = S / 2.0                 # cell center
R = S * FILL / 2.0          # nominal sprite radius


def lerp(a, b, t):
    return a + (b - a) * t


def lerp_color(c0, c1, t):
    t = max(0.0, min(1.0, t))
    return tuple(int(round(lerp(c0[i], c1[i], t))) for i in range(len(c0)))


FIELD_STEP = 4             # smooth fields are evaluated at 1/FIELD_STEP resolution, then upscaled


def radial_field(size, center, radius, fn, mode="L"):
    """Evaluate fn(normalized distance from center) on a coarse grid and upscale.
    fn returns an int (mode L) or a color tuple (mode RGB)."""
    w, h = size
    lw, lh = w // FIELD_STEP, h // FIELD_STEP
    img = Image.new(mode, (lw, lh))
    px = img.load()
    for y in range(lh):
        for x in range(lw):
            fx = (x + 0.5) * FIELD_STEP
            fy = (y + 0.5) * FIELD_STEP
            px[x, y] = fn(math.hypot(fx - center[0], fy - center[1]) / radius)
    return img.resize(size, Image.BICUBIC)


def radial_gradient(size, center, radius, inner, outer, light_offset=(0, 0)):
    """RGBA image whose color goes from inner (at center+light_offset) to outer."""
    c = (center[0] + light_offset[0], center[1] + light_offset[1])
    return radial_field(size, c, radius, lambda d: lerp_color(inner, outer, d), "RGB").convert("RGBA")


def circle_mask(size, center, radius):
    mask = Image.new("L", size, 0)
    d = ImageDraw.Draw(mask)
    d.ellipse([center[0] - radius, center[1] - radius, center[0] + radius, center[1] + radius], fill=255)
    return mask


def ring_mask(size, center, r_outer, r_inner):
    mask = circle_mask(size, center, r_outer)
    hole = circle_mask(size, center, r_inner)
    return ImageChops.subtract(mask, hole)


def drop_shadow(alpha, offset, blur, strength):
    shadow = alpha.filter(ImageFilter.GaussianBlur(blur))
    shifted = Image.new("L", shadow.size, 0)        # shift without wrapping around the edges
    shifted.paste(shadow, (int(offset[0]), int(offset[1])))
    return shifted.point(lambda v: int(v * strength))


def composite(base, layer):
    return Image.alpha_composite(base, layer)


def solid(size, color, mask):
    layer = Image.new("RGBA", size, color + (0,))
    layer.putalpha(mask)
    return layer


def noise_layer(size, rng, color, density, radius_range, alpha_range):
    layer = Image.new("RGBA", size, (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    w, h = size
    for _ in range(int(w * h * density)):
        x = rng.uniform(0, w)
        y = rng.uniform(0, h)
        r = rng.uniform(*radius_range)
        a = int(rng.uniform(*alpha_range))
        d.ellipse([x - r, y - r, x + r, y + r], fill=color + (a,))
    return layer


# ---------------------------------------------------------------------------
# Button bodies

def leaf_disc(rng, radius=R, darker=False):
    """A round leaf-green button with veins, dark edge and a lime-gold rim."""
    size = (S, S)
    img = Image.new("RGBA", size, (0, 0, 0, 0))
    mask = circle_mask(size, (C, C), radius)

    # Soft drop shadow under the button
    img = composite(img, solid(size, (0, 0, 0), drop_shadow(mask, (0, radius * 0.06), radius * 0.08, 0.55)))

    light = LEAF_MID if darker else LEAF_LIGHT
    body = radial_gradient(size, (C, C), radius * 1.25, light, LEAF_DARK, (-radius * 0.35, -radius * 0.4))

    # Leaf veins: a diagonal midrib with alternating side veins
    veins = Image.new("RGBA", size, (0, 0, 0, 0))
    vd = ImageDraw.Draw(veins)
    ang = math.radians(-35)
    ux, uy = math.cos(ang), math.sin(ang)
    vx, vy = -uy, ux
    vein_w = radius * 0.035
    vd.line([(C - ux * radius, C - uy * radius), (C + ux * radius, C + uy * radius)],
            fill=VEIN + (110,), width=int(vein_w * 1.6))
    for i in range(-4, 5):
        t = i * radius * 0.22
        bx, by = C + ux * t, C + uy * t
        for side in (-1, 1):
            ex = bx + (vx * side * 0.85 + ux * 0.55) * radius
            ey = by + (vy * side * 0.85 + uy * 0.55) * radius
            mx = bx + (vx * side * 0.35 + ux * 0.12) * radius
            my = by + (vy * side * 0.35 + uy * 0.12) * radius
            vd.line([(bx, by), (mx, my), (ex, ey)], fill=VEIN + (60,), width=int(vein_w))
    veins = veins.filter(ImageFilter.GaussianBlur(radius * 0.01))
    body = composite(body, veins)

    # Speckle
    body = composite(body, noise_layer(size, rng, LEAF_DARK, 0.00002, (radius * 0.01, radius * 0.03), (20, 60)))

    # Inner shading toward the edge
    edge_shade = Image.new("RGBA", size, (0, 0, 0, 0))
    edge_shade.putalpha(radial_field(size, (C, C), radius,
                                     lambda d: int(max(0.0, min(1.0, (d - 0.72) / 0.28)) ** 1.6 * 150)))
    body = composite(body, edge_shade)

    body.putalpha(ImageChops.multiply(body.getchannel("A"), mask))
    img = composite(img, body)

    # Dark edge + lime-gold rim
    img = composite(img, solid(size, LEAF_EDGE, ring_mask(size, (C, C), radius, radius * 0.93)))
    img = composite(img, solid(size, LIME_GOLD, ring_mask(size, (C, C), radius * 0.955, radius * 0.915)))

    # Glossy highlight across the top-left
    gloss = Image.new("L", size, 0)
    gd = ImageDraw.Draw(gloss)
    gd.ellipse([C - radius * 0.72, C - radius * 0.86, C + radius * 0.42, C - radius * 0.08], fill=70)
    gloss = gloss.filter(ImageFilter.GaussianBlur(radius * 0.08))
    gloss = ImageChops.multiply(gloss, circle_mask(size, (C, C), radius * 0.9))
    img = composite(img, solid(size, (255, 255, 255), gloss))
    return img


def glyph_layer(draw_fn, outline=0.06):
    """Draw a glyph mask with draw_fn(ImageDraw, size) and turn it into a cream
    glyph with a bark outline and a soft shadow."""
    size = (S, S)
    mask = Image.new("L", size, 0)
    draw_fn(ImageDraw.Draw(mask))

    out_r = max(1, int(R * outline))
    outline_mask = mask.filter(ImageFilter.MaxFilter(out_r * 2 + 1))
    layer = Image.new("RGBA", size, (0, 0, 0, 0))
    layer = composite(layer, solid(size, (0, 0, 0), drop_shadow(outline_mask, (0, R * 0.04), R * 0.04, 0.45)))
    layer = composite(layer, solid(size, BARK, outline_mask))

    # Cream fill with a faint vertical gradient
    column = Image.new("RGB", (1, S))
    for y in range(S):
        column.putpixel((0, y), lerp_color(CREAM, (236, 214, 140), (y - (C - R)) / (2 * R)))
    fill = column.resize(size, Image.NEAREST).convert("RGBA")
    fill.putalpha(mask)
    layer = composite(layer, fill)
    return layer


def button(rng, glyph_fn, radius=R, darker=False, outline=0.06):
    return composite(leaf_disc(rng, radius, darker), glyph_layer(glyph_fn, outline))


# ---------------------------------------------------------------------------
# Glyphs (coordinates relative to the cell center, in units of R)

def P(x, y):
    return (C + x * R, C + y * R)


def poly(d, pts):
    d.polygon([P(x, y) for x, y in pts], fill=255)


def chevron(d, y, h=0.30, w=0.46, t=0.17):
    poly(d, [(-w, y + h), (0, y - h), (w, y + h), (w - t * 1.4, y + h + t * 0.75), (0, y - h + t * 1.6),
             (-w + t * 1.4, y + h + t * 0.75)])


def glyph_jump(d):
    chevron(d, -0.20)
    chevron(d, 0.24)


def glyph_kick(d):
    # A sneaker sole print (forefoot + heel) with motion streaks
    def ell(cx, cy, rx, ry):
        d.ellipse([C + (cx - rx) * R, C + (cy - ry) * R, C + (cx + rx) * R, C + (cy + ry) * R], fill=255)
    ell(0.18, -0.20, 0.26, 0.34)
    ell(0.10, 0.36, 0.18, 0.20)
    for i, yy in enumerate((-0.30, -0.02, 0.26)):
        x0 = -0.62 + i * 0.04
        d.rounded_rectangle([C + x0 * R, C + (yy - 0.05) * R, C + (x0 + 0.40 - i * 0.06) * R, C + (yy + 0.05) * R],
                            radius=0.05 * R, fill=255)


def glyph_ball(d, cx=0.0, cy=0.0, r=0.46):
    d.ellipse([C + (cx - r) * R, C + (cy - r) * R, C + (cx + r) * R, C + (cy + r) * R], fill=255)
    # segment grooves cut out of the ball
    for k in (-0.45, 0.0, 0.45):
        bbox = [C + (cx - r * 1.6 + k * r) * R, C + (cy - r * 1.05) * R,
                C + (cx + r * 0.4 + k * r) * R, C + (cy + r * 1.05) * R]
        d.arc(bbox, start=-60, end=60, fill=0, width=max(2, int(r * R * 0.12)))


def glyph_morph(d):
    glyph_ball(d, 0.0, 0.06, 0.44)
    # curl arrow over the top
    w = int(R * 0.10)
    d.arc([C - 0.62 * R, C - 0.66 * R, C + 0.62 * R, C + 0.58 * R], start=200, end=320, fill=255, width=w)
    poly(d, [(0.36, -0.62), (0.62, -0.42), (0.30, -0.34)])


def glyph_buddy(d):
    # Friendly little bug: round body, head, wings and antennae
    d.ellipse([C - 0.36 * R, C - 0.18 * R, C + 0.36 * R, C + 0.52 * R], fill=255)
    d.ellipse([C - 0.20 * R, C - 0.44 * R, C + 0.20 * R, C - 0.06 * R], fill=255)
    d.line([P(-0.10, -0.40), P(-0.28, -0.66)], fill=255, width=int(R * 0.07))
    d.line([P(0.10, -0.40), P(0.28, -0.66)], fill=255, width=int(R * 0.07))
    d.ellipse([C - 0.36 * R, C - 0.74 * R, C - 0.22 * R, C - 0.60 * R], fill=255)
    d.ellipse([C + 0.22 * R, C - 0.74 * R, C + 0.36 * R, C - 0.60 * R], fill=255)
    # wings (cut a center seam)
    d.line([P(0.0, -0.06), P(0.0, 0.52)], fill=0, width=int(R * 0.06))
    d.ellipse([C - 0.62 * R, C - 0.18 * R, C - 0.30 * R, C + 0.22 * R], fill=255)
    d.ellipse([C + 0.30 * R, C - 0.18 * R, C + 0.62 * R, C + 0.22 * R], fill=255)


def glyph_pause(d):
    d.rounded_rectangle([C - 0.36 * R, C - 0.42 * R, C - 0.10 * R, C + 0.42 * R], radius=0.06 * R, fill=255)
    d.rounded_rectangle([C + 0.10 * R, C - 0.42 * R, C + 0.36 * R, C + 0.42 * R], radius=0.06 * R, fill=255)


def glyph_magnifier(d, plus):
    w = int(R * 0.13)
    d.ellipse([C - 0.50 * R, C - 0.52 * R, C + 0.20 * R, C + 0.18 * R], outline=255, width=w)
    d.line([P(0.10, 0.08), P(0.50, 0.50)], fill=255, width=int(R * 0.18))
    t = int(R * 0.09)
    d.line([P(-0.30, -0.17), P(0.00, -0.17)], fill=255, width=t)
    if plus:
        d.line([P(-0.15, -0.32), P(-0.15, -0.02)], fill=255, width=t)


def cursor_arrow(rng):
    """Menu pointer for gamepads. Its tip sits exactly at the cell center (the hotspot)."""
    del rng

    def draw(d):
        pts = [(0.0, 0.0), (0.0, 0.98), (0.25, 0.76), (0.42, 1.12), (0.58, 1.04), (0.42, 0.70), (0.74, 0.70)]
        # Inset slightly so the outline doesn't spill past the hotspot
        d.polygon([P(x * 0.84 + 0.04, y * 0.84 + 0.04) for x, y in pts], fill=255)

    layer = glyph_layer(draw, outline=0.05)

    # Leaf-green inner stripe, echoing the buttons
    accent = Image.new("L", (S, S), 0)
    ImageDraw.Draw(accent).polygon(
        [P(x * 0.84 + 0.04, y * 0.84 + 0.04) for x, y in [(0.08, 0.20), (0.08, 0.70), (0.42, 0.62)]], fill=150)
    accent = accent.filter(ImageFilter.GaussianBlur(R * 0.03))
    return composite(layer, solid((S, S), LEAF_MID, accent))


def glyph_back(d):
    poly(d, [(-0.58, 0.0), (-0.10, -0.46), (-0.10, -0.18), (0.52, -0.18), (0.52, 0.18), (-0.10, 0.18),
             (-0.10, 0.46)])


# ---------------------------------------------------------------------------
# Stick

def stick_base(rng):
    size = (S, S)
    img = Image.new("RGBA", size, (0, 0, 0, 0))
    mask = circle_mask(size, (C, C), R)
    img = composite(img, solid(size, (0, 0, 0), drop_shadow(mask, (0, R * 0.05), R * 0.08, 0.45)))

    dirt = radial_gradient(size, (C, C), R * 1.1, DIRT_LIGHT, DIRT_DARK, (-R * 0.2, -R * 0.25))
    dirt = composite(dirt, noise_layer(size, rng, (60, 38, 16), 0.00004, (R * 0.006, R * 0.02), (40, 110)))
    dirt = composite(dirt, noise_layer(size, rng, (200, 160, 110), 0.00002, (R * 0.004, R * 0.014), (30, 90)))

    # The center is a shallow well (more see-through) so the game shows through
    well = radial_field(size, (C, C), R,
                        lambda dd: int(255 * (0.55 + 0.45 * max(0.0, min(1.0, (dd - 0.55) / 0.3)))))
    dirt.putalpha(ImageChops.multiply(well, mask))
    img = composite(img, dirt)

    # Carved rim
    img = composite(img, solid(size, BARK, ring_mask(size, (C, C), R, R * 0.90)))
    img = composite(img, solid(size, LIME_GOLD, ring_mask(size, (C, C), R * 0.92, R * 0.885)))

    # Direction notches
    notches = Image.new("L", size, 0)
    nd = ImageDraw.Draw(notches)
    for k in range(4):
        a = k * math.pi / 2
        ca, sa = math.cos(a), math.sin(a)
        tip = (C + ca * R * 0.80, C + sa * R * 0.80)
        left = (C + ca * R * 0.66 - sa * R * 0.10, C + sa * R * 0.66 + ca * R * 0.10)
        right = (C + ca * R * 0.66 + sa * R * 0.10, C + sa * R * 0.66 - ca * R * 0.10)
        nd.polygon([tip, left, right], fill=230)
    img = composite(img, solid(size, BARK, notches.filter(ImageFilter.MaxFilter(int(R * 0.05) * 2 + 1))))
    img = composite(img, solid(size, CREAM, notches))
    return img


def stick_nub(rng):
    size = (S, S)
    img = Image.new("RGBA", size, (0, 0, 0, 0))
    mask = circle_mask(size, (C, C), R)
    img = composite(img, solid(size, (0, 0, 0), drop_shadow(mask, (0, R * 0.08), R * 0.08, 0.6)))

    ball = radial_gradient(size, (C, C), R * 1.25, ROLLIE_LIGHT, ROLLIE_DARK, (-R * 0.35, -R * 0.4))

    # Pill-bug segment grooves
    grooves = Image.new("L", size, 0)
    gd = ImageDraw.Draw(grooves)
    for k in (-0.55, -0.15, 0.25, 0.65):
        bbox = [C + (-1.5 + k) * R, C - 1.1 * R, C + (0.5 + k) * R, C + 1.1 * R]
        gd.arc(bbox, start=-62, end=62, fill=200, width=int(R * 0.07))
    grooves = grooves.filter(ImageFilter.GaussianBlur(R * 0.015))
    ball = composite(ball, solid(size, ROLLIE_DARK, grooves))

    ball.putalpha(mask)
    img = composite(img, ball)
    img = composite(img, solid(size, ROLLIE_DARK, ring_mask(size, (C, C), R, R * 0.94)))

    spec = Image.new("L", size, 0)
    sd = ImageDraw.Draw(spec)
    sd.ellipse([C - R * 0.62, C - R * 0.70, C - R * 0.10, C - R * 0.30], fill=170)
    spec = spec.filter(ImageFilter.GaussianBlur(R * 0.08))
    img = composite(img, solid(size, (255, 255, 255), spec))
    return img


# ---------------------------------------------------------------------------

def build_atlas():
    rng = random.Random(0xB06D0)
    cells = {
        "stick_base": stick_base(rng),
        "stick_nub": stick_nub(rng),
        "jump": button(rng, glyph_jump),
        "kick": button(rng, glyph_kick),
        "morph": button(rng, glyph_morph),
        "buddy": button(rng, glyph_buddy),
        "pause": button(rng, glyph_pause, darker=True),
        "zoom_in": button(rng, lambda d: glyph_magnifier(d, True), darker=True),
        "zoom_out": button(rng, lambda d: glyph_magnifier(d, False), darker=True),
        "back": button(rng, glyph_back),
        "cursor": cursor_arrow(rng),
    }

    atlas = Image.new("RGBA", (CELL * COLUMNS, CELL * ROWS), (0, 0, 0, 0))
    for index, name in enumerate(SPRITES):
        cell = cells[name].resize((CELL, CELL), Image.LANCZOS)
        col = index % COLUMNS
        row = index // COLUMNS
        atlas.paste(cell, (col * CELL, row * CELL))

    # Premultiply-safe edges: fully transparent texels take their neighbors' color
    # so bilinear filtering doesn't bleed black halos around the sprites.
    rgb = atlas.convert("RGB")
    alpha = atlas.getchannel("A")
    bleed = rgb.filter(ImageFilter.MaxFilter(5))
    rgb = Image.composite(rgb, bleed, alpha.point(lambda a: 255 if a > 0 else 0))
    atlas = Image.merge("RGBA", (*rgb.split(), alpha))
    return atlas


def write_tga_rle(path, img):
    """32-bit BGRA, top-left origin, run-length encoded per scanline."""
    w, h = img.size
    header = struct.pack("<BBBHHBHHHHBB", 0, 0, 10, 0, 0, 0, 0, 0, w, h, 32, 0x28)
    data = bytearray()
    px = img.load()
    for y in range(h):
        row = [px[x, y] for x in range(w)]
        row = [(p[2], p[1], p[0], p[3]) for p in row]
        x = 0
        while x < w:
            # run of identical pixels?
            run = 1
            while x + run < w and run < 128 and row[x + run] == row[x]:
                run += 1
            if run > 1:
                data.append(0x80 | (run - 1))
                data.extend(bytes(row[x]))
                x += run
                continue
            # literal packet
            start = x
            x += 1
            while x < w and x - start < 128 and (x + 1 >= w or row[x] != row[x + 1]):
                x += 1
            data.append(x - start - 1)
            for p in row[start:x]:
                data.extend(bytes(p))
    with open(path, "wb") as f:
        f.write(header)
        f.write(data)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    parser.add_argument("--out", default=os.path.join(root, "Data", "Images", "TouchControls.tga"))
    parser.add_argument("--preview", help="also write a PNG preview on a game-like background")
    args = parser.parse_args()

    atlas = build_atlas()
    write_tga_rle(args.out, atlas)
    print(f"Wrote {args.out} ({atlas.size[0]}x{atlas.size[1]})")

    if args.preview:
        bg = Image.new("RGBA", atlas.size, (88, 120, 60, 255))
        Image.alpha_composite(bg, atlas).save(args.preview)
        print(f"Wrote {args.preview}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
