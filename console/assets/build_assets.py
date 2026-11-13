#!/usr/bin/env python3
"""
console/assets/build_assets.py
Converts the reference art in console/assets/ref/ into C data for the game.

    python3 -m venv ~/.venvs/kardium && ~/.venvs/kardium/bin/pip install pillow numpy
    ~/.venvs/kardium/bin/python console/assets/build_assets.py [--preview DIR]

(Keep the venv outside the repo.) --preview writes zoomed PNGs of every sprite and
stage so you can check the result before building the game.

Writes console/game_assets_data.c (GENERATED: don't hand-edit, rerun this instead).
Nothing in console/assets/ is compiled or flashed; only the generated .c file is.

Pixel format: one byte per pixel, RGB332 (RRRGGGBB), same as the framebuffer.
Sprites use TRANSPARENT (0xE3, pure magenta) for empty pixels; the quantizer never
emits that value for real colors.
"""

import argparse
import os
from collections import deque

import numpy as np
from PIL import Image

import stage_art

HERE = os.path.dirname(os.path.abspath(__file__))
REF = os.path.join(HERE, "ref")
OUT_C = os.path.join(HERE, "..", "game_assets_data.c")

TRANSPARENT = 0xE3

# ----------------------------------------------------------------------------
# Tunables
# ----------------------------------------------------------------------------
CHAR_HEIGHT = 24      # idle frame height in game pixels
PORTRAIT_SIZE = 40    # headshot (square)
ITEM_WIDTH = 7        # held weapon (the wide Switch gets +2)
PROJ_WIDTH = 8        # flying projectile
FLASH_SIZE = 11       # muzzle flash star
FACE_SIZE = 20        # small headshot for the in-fight HUD
LOGO_WIDTH = 120      # Kardium wordmark on the title screen
LOGO_BOX = (28, 22, 212, 80)   # wordmark in atrium.jpg
THUMB_SIZE = (80, 60)

# Character order matches the game: 0 Makar, 1 Ryan, 2 Max, 3 Emma.
# strip   = animation strip box in the sheet (idle, run, run, jump up, jump down, shoot)
# frames  = x ranges of each frame inside the strip (strip coordinates)
# item    = (quadrant of weapons.png, whether to draw the item over the sheet's hand)
CHARACTERS = [
    dict(name="makar", sheet="makar_sheet.jpg", strip=(430, 455, 1500, 672),
         frames=[(8, 107), (147, 303), (334, 493), (533, 653), (714, 827), (867, 992)],
         headshot=(1056, 104, 1286, 346), weapon="BL", overlay=True),
    dict(name="ryan", sheet="ryan_sheet.png", strip=(430, 455, 1500, 672),
         frames=[(9, 106), (149, 301), (339, 487), (535, 650), (712, 830), (864, 988)],
         headshot=(1056, 98, 1284, 349), weapon="BR", overlay=True),
    dict(name="max", sheet="max_sheet.png", strip=(330, 505, 995, 732),
         frames=[(7, 73), (94, 196), (197, 302), (334, 397), (433, 514), (527, 626)],
         headshot=(673, 136, 850, 390), weapon="TL", overlay=True,
         gamma=0.8, hand="front"),   # black shirt looks like a pistol to find_hand
    dict(name="emma", sheet="emma_sheet.png", strip=(430, 450, 1500, 672),
         frames=[(9, 104), (148, 286), (338, 475), (541, 637), (729, 826), (869, 1002)],
         headshot=(1056, 96, 1284, 351), weapon="TR", overlay=False),
]
POSES = ["IDLE", "RUN1", "RUN2", "JUMP_UP", "JUMP_DOWN", "SHOOT"]

# weapons.png boxes (x0, y0, x1, y1): held weapon icon, and the biggest projectile in the shot effect
WEAPONS = {
    "TL": dict(icon=(40, 120, 480, 350), proj=(328, 438, 482, 568), item_w=ITEM_WIDTH + 2, proj_w=PROJ_WIDTH + 2),
    "TR": dict(icon=(552, 40, 1000, 370), proj=(752, 462, 868, 558), item_w=ITEM_WIDTH, proj_w=PROJ_WIDTH),
    "BL": dict(icon=(60, 800, 470, 1120), proj=(260, 1256, 364, 1344), item_w=ITEM_WIDTH + 1, proj_w=PROJ_WIDTH),
    "BR": dict(icon=(572, 800, 1000, 1120), proj=(762, 1250, 858, 1342), item_w=ITEM_WIDTH, proj_w=PROJ_WIDTH),
}
FLASH_BOX = (90, 1196, 220, 1368)   # Makar's muzzle star; every weapon shares it

# ----------------------------------------------------------------------------
# Color helpers
# ----------------------------------------------------------------------------

def rgb332(rgb):
    """uint8 HxWx3 -> HxW RGB332 bytes, rounded to the nearest level."""
    a = rgb.astype(np.int32)
    r = (a[..., 0] * 7 + 127) // 255
    g = (a[..., 1] * 7 + 127) // 255
    b = (a[..., 2] * 3 + 127) // 255
    v = (r << 5) | (g << 2) | b
    v[v == TRANSPARENT] = TRANSPARENT - 1   # never collide with the transparent key
    return v.astype(np.uint8)


def rgb332_to_rgb(v):
    v = v.astype(np.int32)
    r = ((v >> 5) & 7) * 255 // 7
    g = ((v >> 2) & 7) * 255 // 7
    b = (v & 3) * 255 // 3
    return np.stack([r, g, b], -1).astype(np.uint8)


def boost(rgb, sat=1.25, contrast=1.08):
    """Push colors a bit before quantizing: RGB332 flattens subtle shading."""
    a = rgb.astype(np.float32)
    grey = a.mean(-1, keepdims=True)
    a = grey + (a - grey) * sat
    a = (a - 128) * contrast + 128
    return np.clip(a, 0, 255).astype(np.uint8)

# ----------------------------------------------------------------------------
# Cut-out: remove the flat sheet background
# ----------------------------------------------------------------------------

def _dilate(m):
    n = m.copy()
    n[1:] |= m[:-1]; n[:-1] |= m[1:]; n[:, 1:] |= m[:, :-1]; n[:, :-1] |= m[:, 1:]
    return n


def _erode(m):
    n = m.copy()
    n[1:] &= m[:-1]; n[:-1] &= m[1:]; n[:, 1:] &= m[:, :-1]; n[:, :-1] &= m[:, 1:]
    return n


def foreground_mask(rgb, tol=12, pocket_tol=6, pocket_min=150, close=3):
    """True where the pixel belongs to the subject.

    Background = pixels within `tol` (max channel diff) of the border color that are
    connected to the border, plus enclosed flat pockets (e.g. between legs).
    """
    a = rgb.astype(np.int32)
    h, w, _ = a.shape
    border = np.concatenate([a[0], a[-1], a[:, 0], a[:, -1]])
    bg = np.median(border, axis=0)
    d = np.abs(a - bg).max(-1)

    cand = d <= tol
    reach = np.zeros_like(cand)
    reach[0], reach[-1], reach[:, 0], reach[:, -1] = cand[0], cand[-1], cand[:, 0], cand[:, -1]
    while True:
        nxt = _dilate(reach) & cand
        if (nxt == reach).all():
            break
        reach = nxt

    tight = (d <= pocket_tol) & ~reach
    seen = np.zeros_like(tight)
    for y, x in zip(*np.nonzero(tight)):
        if seen[y, x]:
            continue
        comp, q = [], deque([(y, x)])
        seen[y, x] = True
        while q:
            cy, cx = q.popleft()
            comp.append((cy, cx))
            for ny, nx in ((cy + 1, cx), (cy - 1, cx), (cy, cx + 1), (cy, cx - 1)):
                if 0 <= ny < h and 0 <= nx < w and tight[ny, nx] and not seen[ny, nx]:
                    seen[ny, nx] = True
                    q.append((ny, nx))
        if len(comp) >= pocket_min:
            ys, xs = zip(*comp)
            reach[list(ys), list(xs)] = True

    fg = ~reach
    if close:
        c = fg
        for _ in range(close):
            c = _dilate(c)
        for _ in range(close):
            c = _erode(c)
        fg = fg | c
    return fg


def remove_ground_shadow(rgb, fg, rows=30):
    """The sheets draw a thin grey shadow line under each frame; drop it."""
    a = rgb.astype(np.int32)
    h = a.shape[0]
    dark_grey = (a.max(-1) < 80) & (a[..., 2] >= a[..., 0] - 4) & ((a.max(-1) - a.min(-1)) < 22)
    out = fg.copy()
    for y in range(h - rows, h):
        line = dark_grey[y] & fg[y]
        if line.sum() > 40:                # a long run of shadow, not a shoe
            out[y] &= ~dark_grey[y]
    # lone specks left behind
    return out

# ----------------------------------------------------------------------------
# Downscaling with alpha
# ----------------------------------------------------------------------------

def downscale(rgb, fg, size, alpha_cut=0.45, do_boost=True):
    """Area-average color over opaque pixels only; keep a pixel if coverage >= alpha_cut."""
    w, h = size
    a = fg.astype(np.float32)
    prem = rgb.astype(np.float32) * a[..., None]
    pc = np.stack([np.asarray(Image.fromarray(prem[..., i]).resize((w, h), Image.BOX)) for i in range(3)], -1)
    al = np.asarray(Image.fromarray(a).resize((w, h), Image.BOX))
    col = np.clip(pc / np.maximum(al[..., None], 1e-4), 0, 255).astype(np.uint8)
    if do_boost:
        col = boost(col)
    px = rgb332(col)
    px[al < alpha_cut] = TRANSPARENT
    return px


def bbox(m):
    ys, xs = np.nonzero(m)
    return xs.min(), ys.min(), xs.max() + 1, ys.max() + 1


def trim(px):
    m = px != TRANSPARENT
    if not m.any():
        return px, 0, 0
    x0, y0, x1, y1 = bbox(m)
    return px[y0:y1, x0:x1], x0, y0

# ----------------------------------------------------------------------------
# Characters
# ----------------------------------------------------------------------------

def find_hand(rgb, fg, emma=False):
    """Where the held item is, in source-frame pixels: bbox of the pistol (dark, neutral,
    toward the front) or Emma's cup (orange). None if not visible."""
    a = rgb.astype(np.int32)
    h, w, _ = a.shape
    yy, xx = np.mgrid[0:h, 0:w]
    band = (yy > h * 0.12) & (yy < h * 0.5) & (xx > w * 0.5) & fg
    if emma:
        sel = band & (a[..., 0] > 180) & (a[..., 1] > 100) & (a[..., 1] < 210) & (a[..., 2] < 120)
    else:
        sel = band & (a.max(-1) < 85) & ((a.max(-1) - a.min(-1)) < 30)
    if sel.sum() < 40:
        return None, None
    return bbox(sel), sel


def front_fist(fg):
    """Fallback hand position: the front-most opaque pixel at chest height."""
    h, w = fg.shape
    best = None
    for y in range(int(h * 0.25), int(h * 0.6)):
        xs = np.nonzero(fg[y])[0]
        if len(xs) and (best is None or xs.max() > best[0]):
            best = (xs.max(), y)
    x, y = best
    return (x - 12, y - 10, x, y + 10)


def solid_object(rgb, min_bright=95, close=2):
    """Mask of a glowing pickup/projectile: drop the dim orange halo, keep the object."""
    fg = foreground_mask(rgb, tol=16, pocket_tol=6, close=0)
    m = fg & (rgb.astype(np.int32).max(-1) > min_bright)
    comps = sorted(components(m), key=len, reverse=True)
    keep = np.zeros_like(m)
    for c in comps:
        if len(c) >= len(comps[0]) * 0.25:          # joy-cons are two pieces
            ys, xs = zip(*c)
            keep[list(ys), list(xs)] = True
    for _ in range(close):
        keep = _dilate(keep)
    for _ in range(close):
        keep = _erode(keep)
    return keep & fg


def load_weapon(quadrant, cfg):
    img = Image.open(os.path.join(REF, "weapons.png")).convert("RGB")
    out = {}

    icon = np.asarray(img.crop(cfg["icon"]))
    fg = foreground_mask(icon, tol=14, pocket_tol=6, close=2)
    x0, y0, x1, y1 = bbox(fg)
    icon, fg = icon[y0:y1, x0:x1], fg[y0:y1, x0:x1]
    w = cfg["item_w"]
    h = max(3, round(icon.shape[0] * w / icon.shape[1]))
    out["item"] = trim(downscale(icon, fg, (w, h), alpha_cut=0.4))[0]

    proj = np.asarray(img.crop(cfg["proj"]))
    m = solid_object(proj)
    x0, y0, x1, y1 = bbox(m)
    proj, m = proj[y0:y1, x0:x1], m[y0:y1, x0:x1]
    w = cfg["proj_w"]
    h = max(3, round(proj.shape[0] * w / proj.shape[1]))
    out["proj"] = trim(downscale(proj, m, (w, h), alpha_cut=0.4))[0]
    return out


def load_flash():
    img = Image.open(os.path.join(REF, "weapons.png")).convert("RGB")
    star = np.asarray(img.crop(FLASH_BOX))
    m = solid_object(star, min_bright=150, close=1)
    x0, y0, x1, y1 = bbox(m)
    return trim(downscale(star[y0:y1, x0:x1], m[y0:y1, x0:x1], (FLASH_SIZE, FLASH_SIZE), alpha_cut=0.35))[0]


def components(mask):
    h, w = mask.shape
    seen = np.zeros_like(mask)
    comps = []
    for y, x in zip(*np.nonzero(mask)):
        if seen[y, x]:
            continue
        comp, q = [], deque([(y, x)])
        seen[y, x] = True
        while q:
            cy, cx = q.popleft()
            comp.append((cy, cx))
            for ny, nx in ((cy + 1, cx), (cy - 1, cx), (cy, cx + 1), (cy, cx - 1)):
                if 0 <= ny < h and 0 <= nx < w and mask[ny, nx] and not seen[ny, nx]:
                    seen[ny, nx] = True
                    q.append((ny, nx))
        comps.append(comp)
    return comps


def paste(dst, src, x, y):
    """Paste sprite src onto dst at (x, y), growing dst if needed. Returns (dst, dx, dy)
    where (dx, dy) is how far dst's origin moved."""
    h, w = dst.shape
    sh, sw = src.shape
    nx0, ny0 = min(0, x), min(0, y)
    nx1, ny1 = max(w, x + sw), max(h, y + sh)
    out = np.full((ny1 - ny0, nx1 - nx0), TRANSPARENT, np.uint8)
    out[-ny0:-ny0 + h, -nx0:-nx0 + w] = dst
    region = out[y - ny0:y - ny0 + sh, x - nx0:x - nx0 + sw]
    region[src != TRANSPARENT] = src[src != TRANSPARENT]
    return out, -nx0, -ny0


def build_character(cfg, weapon):
    sheet = Image.open(os.path.join(REF, cfg["sheet"])).convert("RGB")
    strip = np.asarray(sheet.crop(cfg["strip"]))
    fg = foreground_mask(strip)
    fg = remove_ground_shadow(strip, fg)

    # one scale per character, from the idle frame height
    ix0, ix1 = cfg["frames"][0]
    _, iy0, _, iy1 = bbox(fg[:, ix0:ix1 + 1])
    scale = CHAR_HEIGHT / (iy1 - iy0)

    frames = []
    for (x0, x1) in cfg["frames"]:
        sub = fg[:, x0:x1 + 1]
        bx0, by0, bx1, by1 = bbox(sub)
        rgb = strip[by0:by1, x0 + bx0:x0 + bx1]
        m = sub[by0:by1, bx0:bx1]
        w = max(1, round(rgb.shape[1] * scale))
        h = max(1, round(rgb.shape[0] * scale))
        if "gamma" in cfg:
            rgb = (255 * (rgb / 255.0) ** cfg["gamma"]).astype(np.uint8)

        hand, gun = (None, None) if cfg.get("hand") == "front" else find_hand(rgb, m, emma=not cfg["overlay"])
        if hand is None:
            hand = front_fist(m)
        elif cfg["overlay"]:
            m = m & ~_dilate(_dilate(gun))           # the item replaces the sheet's pistol
        hx0, hy0, hx1, hy1 = [v * scale for v in hand]
        px = downscale(rgb, m, (w, h))
        # body anchor: center of opaque columns in the upper body (ignores legs and item)
        top = px[: int(h * 0.55)] != TRANSPARENT
        cols = np.nonzero(top.any(0))[0]
        anchor = (cols.min() + min(cols.max(), int(hx0)) ) / 2 if len(cols) else w / 2

        if cfg["overlay"]:
            item = weapon["item"]
            # the hand holds the pistol grip at the gun's back end; hide the gun behind the item
            cy = (hy0 + hy1) / 2
            ix = int(round(min(hx0 + 1, hx1 - item.shape[1] + 1)))
            iy = int(round(cy - item.shape[0] / 2))
            px, dx, dy = paste(px, item, ix, iy)
            anchor += dx
            muzzle = (ix + dx + item.shape[1], iy + dy + item.shape[0] // 2)
        else:
            muzzle = (int(round(hx1)), int(round((hy0 + hy1) / 2)))
        px = drop_specks(px)
        px, tx, ty = trim(px)
        frames.append(dict(px=px, ax=int(round(anchor - tx)), mx=muzzle[0] - tx, my=muzzle[1] - ty))

    # headshot portrait (keeps its background)
    head = np.asarray(sheet.crop(cfg["headshot"]))
    portrait = downscale(head, np.ones(head.shape[:2], bool), (PORTRAIT_SIZE, PORTRAIT_SIZE), alpha_cut=0)
    face = downscale(head, np.ones(head.shape[:2], bool), (FACE_SIZE, FACE_SIZE), alpha_cut=0)
    return dict(frames=frames, portrait=portrait, face=face)


def drop_specks(px, min_size=3):
    """Remove tiny islands of opaque pixels left over from the cut-out."""
    comps = components(px != TRANSPARENT)
    if not comps:
        return px
    biggest = max(len(c) for c in comps)
    px = px.copy()
    for c in comps:
        if len(c) < min_size and len(c) < biggest:
            ys, xs = zip(*c)
            px[list(ys), list(xs)] = TRANSPARENT
    return px


def load_logo():
    """Red Kardium wordmark from the Atrium sheet's top-left corner."""
    img = np.asarray(Image.open(os.path.join(REF, "atrium.jpg")).convert("RGB").crop(LOGO_BOX)).astype(np.int32)
    red = (img[..., 0] > 110) & (img[..., 1] < 110) & (img[..., 2] < 110) & (img[..., 0] - img[..., 1] > 50)
    x0, y0, x1, y1 = bbox(red)
    rgb, m = img[y0:y1, x0:x1].astype(np.uint8), red[y0:y1, x0:x1]
    h = round(rgb.shape[0] * LOGO_WIDTH / rgb.shape[1])
    return trim(downscale(rgb, m, (LOGO_WIDTH, h), alpha_cut=0.3, do_boost=False))[0]

# ----------------------------------------------------------------------------
# C output
# ----------------------------------------------------------------------------

def c_array(name, arr, per_line=32):
    flat = arr.reshape(-1)
    lines = ["    " + ",".join(str(int(v)) for v in flat[i:i + per_line]) + ","
             for i in range(0, len(flat), per_line)]
    return "static const uint8_t %s[%d] = {\n%s\n};\n" % (name, len(flat), "\n".join(lines))


def c_sprite(arr, ax=0, mx=0, my=0):
    h, w = arr.shape
    assert w < 256 and h < 256 and all(-128 <= v < 128 for v in (ax, mx, my))
    return w, h, ax, mx, my


def write_c(chars, weapons, flash, logo, stages):
    out = ["// console/game_assets_data.c",
           "// GENERATED by console/assets/build_assets.py from console/assets/ref/. Do not edit;",
           "// change the script or the reference images and rerun it.",
           "",
           '#include "game_assets.h"',
           '#include "game_stages.h"',
           ""]
    total = 0

    def emit(name, arr):
        nonlocal total
        out.append(c_array(name, arr))
        total += arr.size
        return name

    def spr(name, arr, ax=0, mx=0, my=0):
        emit(name, arr)
        w, h, ax, mx, my = c_sprite(arr, ax, mx, my)
        return "{ %d, %d, %d, %d, %d, %s }" % (w, h, ax, mx, my, name)

    char_inits = []
    for cfg, ch in zip(CHARACTERS, chars):
        n = cfg["name"]
        frames = [spr("%s_%s" % (n, pose.lower()), f["px"], f["ax"], f["mx"], f["my"])
                  for pose, f in zip(POSES, ch["frames"])]
        wpn = weapons[cfg["weapon"]]
        char_inits.append(
            "    {\n        .frames = {\n            %s,\n        },\n"
            "        .portrait = %s,\n        .face = %s,\n"
            "        .item = %s,\n        .projectile = %s,\n    }," % (
                ",\n            ".join(frames),
                spr(n + "_portrait", ch["portrait"]), spr(n + "_face", ch["face"]),
                spr(n + "_item", wpn["item"]),
                spr(n + "_projectile", wpn["proj"])))
    flash_init = spr("muzzle_flash", flash)
    logo_init = spr("kardium_logo", logo)

    stage_inits, bg_names, thumb_names = [], [], []
    for i, (meta, bg, thumb) in enumerate(stages):
        bg_names.append(emit("stage%d_bg" % i, bg))
        thumb_names.append(emit("stage%d_thumb" % i, thumb))
        plats = ",\n".join("            { %d, %d, %d, %s }" % (x, y, w, "true" if solid else "false")
                            for (x, y, w, solid) in meta["platforms"])
        stage_inits.append(
            '    {\n        .name = "%s",\n        .tagline = "%s",\n        .plats = {\n%s,\n        },\n'
            "        .num_plats = %d,\n        .spawn_x = { %d, %d },\n    }," % (
                meta["name"], meta["tagline"], plats, len(meta["platforms"]), *meta["spawn"]))

    out.append("const character_art_t g_char_art[NUM_CHARACTERS] = {\n%s\n};\n" % "\n".join(char_inits))
    out.append("const sprite_t g_spr_muzzle_flash = %s;" % flash_init)
    out.append("const sprite_t g_spr_logo = %s;\n" % logo_init)
    out.append("const uint8_t *const g_stage_bg[NUM_STAGES] = { %s };" % ", ".join(bg_names))
    out.append("const uint8_t *const g_stage_thumb[NUM_STAGES] = { %s };\n" % ", ".join(thumb_names))
    out.append("const stage_t g_stages[NUM_STAGES] = {\n%s\n};\n" % "\n".join(stage_inits))

    with open(OUT_C, "w") as f:
        f.write("\n".join(out))
    print("wrote %s: %.1f KB of pixel data (flash)" % (os.path.relpath(OUT_C), total / 1024))


def preview(path, images, bg=(70, 110, 140), zoom=4):
    """images: list of rows, each a list of RGB332 arrays."""
    W = max(sum(i.shape[1] + 4 for i in row) for row in images) * zoom
    H = sum(max(i.shape[0] for i in row) + 4 for row in images) * zoom
    out = Image.new("RGB", (W, H), bg)
    y = 0
    for row in images:
        x = 0
        rh = max(i.shape[0] for i in row)
        for i in row:
            rgb = rgb332_to_rgb(i)
            rgb[i == TRANSPARENT] = bg
            im = Image.fromarray(rgb).resize((i.shape[1] * zoom, i.shape[0] * zoom), Image.NEAREST)
            out.paste(im, (x, y + (rh - i.shape[0]) * zoom))
            x += (i.shape[1] + 4) * zoom
        y += (rh + 4) * zoom
    out.save(path)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--preview", help="also write preview PNGs into this directory")
    args = ap.parse_args()

    weapons = {q: load_weapon(q, c) for q, c in WEAPONS.items()}
    flash = load_flash()
    logo = load_logo()
    chars = [build_character(c, weapons[c["weapon"]]) for c in CHARACTERS]

    stages = []
    for meta, draw in stage_art.STAGES:
        rgb = draw(REF)
        bg = rgb332(rgb)
        thumb_rgb = np.asarray(Image.fromarray(rgb).resize(THUMB_SIZE, Image.BOX))
        stages.append((meta, bg, rgb332(stage_art.dither(thumb_rgb))))

    write_c(chars, weapons, flash, logo, stages)

    if args.preview:
        os.makedirs(args.preview, exist_ok=True)
        rows = [[f["px"] for f in ch["frames"]] + [weapons[c["weapon"]][k] for k in ("item", "proj")] + [flash]
                for c, ch in zip(CHARACTERS, chars)]
        preview(os.path.join(args.preview, "chars.png"), rows, zoom=6)
        preview(os.path.join(args.preview, "portraits.png"),
                [[ch["portrait"] for ch in chars] + [ch["face"] for ch in chars], [logo]], zoom=2)
        for i, (_, bg, thumb) in enumerate(stages):
            preview(os.path.join(args.preview, "stage%d.png" % i), [[bg]], zoom=2)


if __name__ == "__main__":
    main()
