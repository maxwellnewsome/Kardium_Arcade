"""
console/assets/stage_art.py
The three stage backgrounds (320x240, RGB332) and their gameplay platforms.

Each stage's PLATFORMS are the single source of truth: build_assets.py writes them
into the generated C (g_stages), and the art below is drawn to line up with them.
Platform = (x, y, w, solid): y is the walkable top surface; solid means the floor.

  - The Atrium: pixelated from ref/atrium.jpg (center crop, ordered dithering).
  - Arcade After Hours and Snowy Ski Lodge: drawn here procedurally.

Jump apex in game is ~68 px; keep every platform within ~54 px (vertical) of
something below it, with a horizontal gap of at most ~40 px.
"""

import os

import numpy as np
from PIL import Image, ImageDraw

W, H = 320, 240
BAYER = np.array([[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]) / 16.0 - 0.5
STEP = np.array([255 / 7, 255 / 7, 255 / 3])


def snap(c):
    """Nearest color the RGB332 framebuffer can show exactly."""
    r, g, b = c
    return (round(r * 7 / 255) * 255 // 7, round(g * 7 / 255) * 255 // 7, round(b * 3 / 255) * 255 // 3)


def dither(rgb, x0=0, y0=0):
    """Ordered-dither a true-color patch onto RGB332 levels (returned as RGB)."""
    h, w, _ = rgb.shape
    t = np.tile(BAYER, (h // 4 + 2, w // 4 + 2))[y0 % 4:y0 % 4 + h, x0 % 4:x0 % 4 + w]
    a = np.clip(rgb.astype(np.float32) + t[..., None] * STEP, 0, 255)
    q = np.stack([np.round(a[..., 0] * 7 / 255) * 255 / 7,
                  np.round(a[..., 1] * 7 / 255) * 255 / 7,
                  np.round(a[..., 2] * 3 / 255) * 255 / 3], -1)
    return q.astype(np.uint8)


class Canvas:
    """True-color canvas with pixel-art helpers. Colors passed in are snapped."""

    def __init__(self):
        self.im = Image.new("RGB", (W, H))
        self.d = ImageDraw.Draw(self.im)

    def rect(self, x, y, w, h, c):
        if w > 0 and h > 0:
            self.d.rectangle([x, y, x + w - 1, y + h - 1], fill=snap(c))

    def px(self, x, y, c):
        if 0 <= x < W and 0 <= y < H:
            self.im.putpixel((x, y), snap(c))

    def poly(self, pts, c):
        self.d.polygon(pts, fill=snap(c))

    def ellipse(self, x0, y0, x1, y1, c):
        self.d.ellipse([x0, y0, x1, y1], fill=snap(c))

    def line(self, pts, c, width=1):
        self.d.line(pts, fill=snap(c), width=width)

    def vgrad(self, x, y, w, h, stops):
        """Vertical dithered gradient. stops = [(t, (r,g,b)), ...] with t in 0..1."""
        ts = np.array([s[0] for s in stops])
        cs = np.array([s[1] for s in stops], np.float32)
        rows = np.linspace(0, 1, h)
        col = np.stack([np.interp(rows, ts, cs[:, i]) for i in range(3)], -1)
        patch = np.repeat(col[:, None, :], w, 1)
        self.im.paste(Image.fromarray(dither(patch, x, y)), (x, y))

    def glow(self, x, y, w, h, c, strength):
        """Blend a color over a box (dithered), for light spill and neon halos."""
        a = np.asarray(self.im).astype(np.float32)
        x0, y0, x1, y1 = max(0, x), max(0, y), min(W, x + w), min(H, y + h)
        if x0 >= x1 or y0 >= y1:
            return
        patch = a[y0:y1, x0:x1] * (1 - strength) + np.array(c, np.float32) * strength
        self.im.paste(Image.fromarray(dither(patch, x0, y0)), (x0, y0))
        self.d = ImageDraw.Draw(self.im)

    def text(self, x, y, s, c, scale=1):
        for ch in s:
            glyph = FONT.get(ch)
            if glyph:
                for cx, colbits in enumerate(glyph):
                    for cy in range(7):
                        if colbits >> cy & 1:
                            self.rect(x + cx * scale, y + cy * scale, scale, scale, c)
            x += 6 * scale

    def array(self):
        return np.asarray(self.im)


# Same 5x7 font as game_gfx.c (subset)
FONT = {
    "A": (0x7E, 0x11, 0x11, 0x11, 0x7E), "C": (0x3E, 0x41, 0x41, 0x41, 0x22), "D": (0x7F, 0x41, 0x41, 0x22, 0x1C),
    "E": (0x7F, 0x49, 0x49, 0x49, 0x41), "F": (0x7F, 0x09, 0x09, 0x09, 0x01), "G": (0x3E, 0x41, 0x49, 0x49, 0x7A),
    "I": (0x00, 0x41, 0x7F, 0x41, 0x00), "K": (0x7F, 0x08, 0x14, 0x22, 0x41), "L": (0x7F, 0x40, 0x40, 0x40, 0x40),
    "M": (0x7F, 0x02, 0x0C, 0x02, 0x7F), "O": (0x3E, 0x41, 0x41, 0x41, 0x3E), "P": (0x7F, 0x09, 0x09, 0x09, 0x06),
    "R": (0x7F, 0x09, 0x19, 0x29, 0x46), "S": (0x46, 0x49, 0x49, 0x49, 0x31), "T": (0x01, 0x01, 0x7F, 0x01, 0x01),
    "U": (0x3F, 0x40, 0x40, 0x40, 0x3F), "Z": (0x61, 0x51, 0x49, 0x45, 0x43), "1": (0x00, 0x42, 0x7F, 0x40, 0x00),
    "0": (0x3E, 0x51, 0x49, 0x45, 0x3E), "H": (0x7F, 0x08, 0x08, 0x08, 0x7F), "N": (0x7F, 0x04, 0x08, 0x10, 0x7F),
    "!": (0x00, 0x00, 0x5F, 0x00, 0x00), " ": (0, 0, 0, 0, 0),
}

def rng(seed):
    return np.random.default_rng(seed)

# ============================================================================
# Stage 1: The Atrium (from the reference image)
# ============================================================================

ATRIUM = dict(
    name="THE ATRIUM", tagline="BUFFET, BRIDGE AND BALCONIES.",
    platforms=[
        (0, 231, 320, True),     # cafeteria floor
        (54, 184, 160, False),   # buffet counter
        (0, 153, 64, False),     # left dining balcony
        (88, 144, 94, False),    # hanging planter bridge
        (206, 154, 102, False),  # right dining balcony
        (0, 90, 102, False),     # top left lounge
        (170, 90, 92, False),    # top right lounge
        (262, 92, 58, False),    # top right step
    ],
    spawn=(24, 286),
)


def draw_atrium(ref_dir):
    src = np.asarray(Image.open(os.path.join(ref_dir, "atrium.jpg")).convert("RGB"))
    pad, x0, x1 = 55, 545, 1345              # center crop; extend the ceiling to fill 4:3
    scene = src[0:548, x0:x1]
    img = np.concatenate([np.repeat(scene[0:1], pad, 0), scene], 0)
    small = np.asarray(Image.fromarray(img).resize((W, H), Image.BOX)).astype(np.float32)
    grey = small.mean(-1, keepdims=True)
    small = np.clip((grey + (small - grey) * 1.15 - 128) * 1.05 + 128, 0, 255)
    return dither(small)

# ============================================================================
# Stage 2: Arcade After Hours
# ============================================================================

ARCADE = dict(
    name="ARCADE AFTER HOURS", tagline="CABINET TOPS AND NEON CATWALKS.",
    platforms=[
        (0, 226, 320, True),     # carpet
        (34, 182, 56, False),    # left cabinet pair
        (230, 182, 56, False),   # right cabinet pair
        (138, 170, 44, False),   # claw machine
        (0, 140, 96, False),     # left mezzanine
        (224, 140, 96, False),   # right mezzanine
        (114, 116, 92, False),   # hanging ARCADE sign
        (30, 94, 44, False),     # left speaker shelf
        (246, 94, 44, False),    # right speaker shelf
    ],
    spawn=(14, 296),
)

NEON_PINK = (255, 60, 200)
NEON_CYAN = (40, 240, 255)
NEON_YEL = (255, 230, 60)
NEON_GRN = (80, 255, 120)


def neon_line(c, x, y, w, h, col):
    c.glow(x - 2, y - 2, w + 4, h + 4, col, 0.25)
    c.rect(x, y, w, h, col)
    c.rect(x, y, w, 1, (255, 255, 255)) if h > 1 else None


def cabinet(c, x, y, w, h, body, marquee, screen, seed):
    """Upright arcade cabinet with top at y (marquee)."""
    r = rng(seed)
    dark = tuple(v // 2 for v in body)
    c.rect(x, y, w, h, (10, 8, 20))                      # outline
    c.rect(x + 1, y + 1, w - 2, h - 1, body)
    c.rect(x + 1, y + 1, 3, h - 1, dark)                 # side shade
    c.rect(x + 3, y + 2, w - 6, 7, marquee)              # lit marquee
    c.rect(x + 3, y + 2, w - 6, 1, (255, 255, 255))
    for i in range(x + 5, x + w - 5, 3):
        c.px(i, y + 5, tuple(v // 2 for v in marquee))
    c.rect(x + 4, y + 11, w - 8, 13, (10, 10, 20))       # bezel
    c.rect(x + 5, y + 12, w - 10, 11, screen)            # screen glow
    for _ in range(6):                                   # little game sprites
        c.px(x + 6 + int(r.integers(0, w - 12)), y + 13 + int(r.integers(0, 9)), (255, 255, 255))
    c.rect(x + 2, y + 25, w - 4, 5, (40, 30, 60))        # control panel
    c.px(x + 7, y + 27, NEON_PINK); c.px(x + w - 9, y + 27, NEON_CYAN)
    c.px(x + w - 7, y + 27, NEON_YEL); c.rect(x + 6, y + 26, 1, 2, (200, 200, 200))
    c.rect(x + w // 2 - 3, y + 33, 6, 6, dark)           # coin door
    c.px(x + w // 2 - 1, y + 35, (255, 60, 60)); c.px(x + w // 2 + 1, y + 35, (255, 60, 60))
    c.glow(x + 4, y + 24, w - 8, 3, screen, 0.3)


def draw_arcade(_ref_dir):
    c = Canvas()
    r = rng(7)
    # walls and ceiling
    c.vgrad(0, 0, W, 226, [(0, (8, 4, 24)), (0.3, (30, 10, 60)), (0.8, (60, 20, 90)), (1, (40, 10, 60))])
    c.rect(0, 0, W, 18, (12, 6, 28))
    for x in range(0, W, 40):                               # ceiling truss
        c.rect(x, 14, 30, 2, (50, 40, 80))
        c.px(x + 15, 17, (255, 255, 200))
    # light cones from the ceiling
    for x, col in ((60, NEON_PINK), (160, NEON_CYAN), (260, NEON_PINK)):
        for i in range(60):
            c.glow(x - i // 2, 18 + i, i + 2, 1, col, 0.10)
    # back wall neon stripes
    neon_line(c, 0, 66, W, 1, NEON_PINK)
    neon_line(c, 0, 70, W, 1, NEON_CYAN)
    # posters
    for x, col in ((8, NEON_YEL), (102, NEON_GRN), (196, NEON_CYAN), (290, NEON_PINK)):
        c.rect(x, 26, 22, 30, (20, 10, 40)); c.rect(x + 1, 27, 20, 28, col)
        c.rect(x + 3, 29, 16, 16, (20, 10, 40)); c.ellipse(x + 6, 32, x + 15, 41, col)
        c.rect(x + 3, 47, 16, 2, (20, 10, 40)); c.rect(x + 3, 51, 10, 2, (20, 10, 40))
    # Kardium neon on the back wall
    c.glow(118, 74, 86, 16, NEON_PINK, 0.15)
    c.text(139, 78, "KARDIUM", (255, 120, 220), 1)
    # back row of cabinets (silhouettes with glowing screens)
    for i, x in enumerate(range(-6, W, 22)):
        h = 46 + (i % 3) * 4
        col = [NEON_CYAN, NEON_PINK, NEON_GRN, NEON_YEL][i % 4]
        c.rect(x, 226 - h, 18, h, (24, 12, 44))
        c.rect(x + 2, 226 - h + 2, 14, 4, tuple(v // 2 for v in col))
        c.rect(x + 3, 226 - h + 9, 12, 9, tuple(v * 2 // 3 for v in col))
        c.glow(x - 2, 226 - h + 7, 22, 14, col, 0.08)
    # mezzanines: slabs with neon edge, railings, pillars
    for (x, y, w, _) in (ARCADE["platforms"][4], ARCADE["platforms"][5]):
        c.rect(x, y - 13, w, 1, (180, 180, 220))                 # rail
        for px_ in range(x + 2, x + w, 8):
            c.rect(px_, y - 12, 1, 12, (120, 110, 160))
        c.rect(x, y, w, 8, (30, 22, 50))
        c.rect(x, y + 8, w, 1, (10, 6, 20))
        neon_line(c, x, y, w, 1, NEON_CYAN)
        c.glow(x, y + 9, w, 10, NEON_CYAN, 0.12)
        for px_ in (x + 6, x + w - 10):
            c.rect(px_, y + 9, 4, 226 - y - 9, (36, 28, 60))
            c.rect(px_, y + 9, 1, 226 - y - 9, (70, 60, 110))
    # speaker shelves
    for (x, y, w, _) in (ARCADE["platforms"][7], ARCADE["platforms"][8]):
        c.rect(x, y, w, 4, (60, 50, 90)); c.rect(x, y, w, 1, (160, 150, 200))
        c.rect(x + 4, y + 4, 2, 6, (60, 50, 90)); c.rect(x + w - 6, y + 4, 2, 6, (60, 50, 90))
        for sx in (x + 6, x + 24):
            c.rect(sx, y - 18, 14, 18, (16, 14, 26))
            c.ellipse(sx + 3, y - 15, sx + 10, y - 8, (50, 50, 70))
            c.ellipse(sx + 5, y - 13, sx + 8, y - 10, (10, 10, 16))
            c.ellipse(sx + 5, y - 6, sx + 8, y - 3, (50, 50, 70))
    # hanging ARCADE sign (platform top = sign top)
    x, y, w, _ = ARCADE["platforms"][6]
    for cx in (x + 10, x + w - 11):
        c.rect(cx, 18, 1, y - 18, (110, 100, 140))
    c.rect(x, y, w, 20, (16, 8, 30)); c.rect(x + 1, y + 1, w - 2, 18, (40, 10, 50))
    neon_line(c, x, y, w, 1, NEON_PINK)
    c.glow(x + 6, y + 4, w - 12, 13, NEON_PINK, 0.15)
    c.text(x + 11, y + 6, "ARCADE", (255, 150, 230), 2)
    # claw machine
    x, y, w, _ = ARCADE["platforms"][3]
    c.rect(x, y, w, 226 - y, (10, 8, 20))
    c.rect(x + 1, y + 1, w - 2, 8, NEON_YEL); c.rect(x + 1, y + 1, w - 2, 1, (255, 255, 255))
    c.rect(x + 2, y + 10, w - 4, 26, (60, 100, 140))              # glass
    c.glow(x + 2, y + 10, w - 4, 26, (200, 240, 255), 0.2)
    c.rect(x + w // 2, y + 10, 1, 8, (200, 200, 200))             # claw
    c.rect(x + w // 2 - 3, y + 18, 7, 2, (200, 200, 200))
    for _ in range(26):
        px_, py_ = x + 4 + int(r.integers(0, w - 8)), y + 28 + int(r.integers(0, 7))
        c.rect(px_, py_, 2, 2, [NEON_PINK, NEON_YEL, NEON_GRN, NEON_CYAN, (255, 120, 60)][int(r.integers(0, 5))])
    c.rect(x + 1, y + 37, w - 2, 226 - y - 37, (120, 30, 140))
    c.rect(x + w // 2 - 4, y + 42, 8, 8, (20, 10, 30)); c.rect(x + 3, y + 40, w - 6, 1, (200, 100, 220))
    # foreground cabinet pairs (platform tops)
    for (x, y, w, _) in (ARCADE["platforms"][1], ARCADE["platforms"][2]):
        cabinet(c, x, y, 28, 226 - y, (150, 40, 160), NEON_YEL, (40, 180, 255), x)
        cabinet(c, x + 28, y, 28, 226 - y, (40, 70, 170), NEON_PINK, (80, 255, 140), x + 1)
    # carpet with the classic confetti pattern
    c.rect(0, 226, W, H - 226, (16, 10, 40))
    c.rect(0, 226, W, 1, (90, 60, 140))
    for _ in range(140):
        x, y = int(r.integers(0, W)), int(r.integers(228, H))
        col = [NEON_PINK, NEON_CYAN, NEON_YEL, (120, 60, 255)][int(r.integers(0, 4))]
        if r.random() < 0.5:
            c.rect(x, y, 2, 1, col)
        else:
            c.px(x, y, col); c.px(x + 1, y + 1, col)
    return dither(c.array())

# ============================================================================
# Stage 3: Snowy Ski Lodge
# ============================================================================

SKI = dict(
    name="SNOWY SKI LODGE", tagline="ROOFTOPS, CHAIRLIFT AND A LIFT TOWER.",
    platforms=[
        (0, 226, 320, True),     # packed snow
        (0, 180, 76, False),     # lodge porch roof
        (244, 180, 76, False),   # lift hut roof
        (0, 132, 56, False),     # lodge upper roof
        (264, 132, 56, False),   # lift hut upper deck
        (98, 150, 28, False),    # left chair
        (194, 150, 28, False),   # right chair
        (134, 106, 52, False),   # lift tower crossbar
        (132, 198, 56, False),   # snowbank / log pile
    ],
    spawn=(20, 290),
)

SNOW = (240, 248, 255)
SNOW_SH = (170, 200, 240)
LOG = (130, 70, 40)
LOG_D = (80, 40, 20)
WARM = (255, 190, 80)


def pine(c, x, base, h, col, snow):
    """Layered pine: three stacked triangles, snow on the left of each tier."""
    tiers = 3
    for t in range(tiers):
        top = base - h + t * h // (tiers + 1)
        bot = base - h + (t + 2) * h // (tiers + 1)
        half = 2 + (t + 1) * h // 7
        c.poly([(x, top), (x - half, bot), (x + half, bot)], col)
        c.poly([(x, top), (x - half, bot), (x - half + 2, bot), (x, top + 3)], snow)
        c.rect(x - half, bot, half * 2 + 1, 1, snow)
    c.rect(x - 1, base, 3, 3, (60, 40, 30))


def snowy_roof(c, x, y, w):
    c.rect(x, y, w, 5, SNOW)
    c.rect(x, y + 4, w, 1, SNOW_SH)
    for i in range(x + 3, x + w - 2, 7):                   # icicles
        c.rect(i, y + 5, 1, 3 + (i * 7) % 3, (200, 230, 255))


def log_wall(c, x, y, w, h):
    for row in range(y, y + h, 4):
        c.rect(x, row, w, 4, LOG)
        c.rect(x, row + 3, w, 1, LOG_D)
        c.px(x, row + 1, LOG_D); c.px(x + w - 1, row + 1, LOG_D)


def window(c, x, y, w, h):
    c.rect(x - 1, y - 1, w + 2, h + 2, LOG_D)
    c.rect(x, y, w, h, WARM)
    c.rect(x + w // 2, y, 1, h, LOG_D); c.rect(x, y + h // 2, w, 1, LOG_D)
    c.glow(x - 4, y - 3, w + 8, h + 8, WARM, 0.15)


def chair(c, x, y, w):
    """Chairlift chair whose seat top is y."""
    c.rect(x + w // 2, y - 30, 1, 30, (60, 60, 70))       # hanger
    c.rect(x, y, w, 3, (200, 40, 40)); c.rect(x, y, w, 1, (255, 120, 120))
    c.rect(x, y - 10, 2, 10, (200, 40, 40)); c.rect(x, y - 10, w, 2, (200, 40, 40))   # backrest
    c.rect(x + 2, y + 3, w - 4, 1, (60, 60, 70))          # footrest bar
    c.rect(x, y - 1, w, 1, SNOW)


def draw_ski(_ref_dir):
    c = Canvas()
    r = rng(11)
    c.vgrad(0, 0, W, 200, [(0, (30, 60, 150)), (0.45, (90, 150, 230)), (0.8, (190, 220, 255)), (1, (220, 240, 255))])
    # far mountains
    peaks = [(0, 120), (40, 70), (75, 100), (120, 50), (165, 95), (205, 60), (250, 105), (290, 72), (320, 110)]
    c.poly([(0, 200)] + peaks + [(320, 200)], (120, 150, 200))
    for (x0, y0), (x1, y1) in zip(peaks, peaks[1:]):       # snow caps
        if y0 < y1:
            c.poly([(x0, y0), (x0 + (x1 - x0) // 3, y0 + (y1 - y0) // 3 + 6), (x0 - 8, y0 + 14)], SNOW)
        else:
            c.poly([(x1, y1), (x1 - (x1 - x0) // 3, y1 + (y0 - y1) // 3 + 6), (x1 + 8, y1 + 14)], SNOW)
    peaks2 = [(0, 150), (55, 118), (100, 140), (150, 112), (210, 145), (260, 120), (320, 150)]
    c.poly([(0, 210)] + peaks2 + [(320, 210)], (80, 110, 170))
    c.glow(0, 150, W, 50, (220, 235, 255), 0.25)              # valley haze
    c.vgrad(0, 190, W, 36, [(0, (200, 220, 245)), (1, (235, 245, 255))])   # snowfield behind the trees
    # forest layers
    for x in range(-4, W + 8, 9):
        pine(c, x + int(r.integers(-2, 3)), 196, 22 + int(r.integers(0, 10)), (40, 80, 110), (150, 190, 230))
    for x in range(-8, W + 8, 14):
        pine(c, x + int(r.integers(-3, 4)), 212, 30 + int(r.integers(0, 14)), (20, 60, 70), (210, 230, 250))
    # chairlift cable and tower
    tx, tw = 134, 52
    c.line([(0, 112), (tx + tw // 2, 100), (W, 112)], (40, 40, 50))
    c.rect(tx + 22, 106, 8, 120, (90, 100, 120))                 # tower mast
    for yy in range(112, 226, 10):
        c.line([(tx + 22, yy), (tx + 29, yy + 10)], (60, 70, 90))
    c.rect(tx + 22, 106, 1, 120, (160, 170, 190))
    c.rect(tx, 106, tw, 4, (70, 80, 100)); c.rect(tx, 106, tw, 1, (190, 200, 220))   # crossbar
    c.rect(tx, 105, tw, 1, SNOW)
    for wx in (tx + 2, tx + tw - 8):
        c.ellipse(wx, 100, wx + 6, 106, (40, 40, 50))            # sheaves
    for (x, y, w, _) in (SKI["platforms"][5], SKI["platforms"][6]):
        chair(c, x, y, w)
    for x in (40, 280):                                          # distant decorative chairs
        c.rect(x, 108, 1, 8, (60, 60, 70)); c.rect(x - 4, 116, 9, 2, (180, 50, 50))
    # lodge (left)
    log_wall(c, 0, 137, 52, 43)
    log_wall(c, 0, 185, 72, 41)
    window(c, 8, 150, 12, 10); window(c, 30, 150, 12, 10)
    window(c, 10, 196, 14, 12); window(c, 42, 196, 14, 12)
    c.rect(28, 208, 10, 18, LOG_D); c.rect(29, 209, 8, 17, (100, 50, 30)); c.px(35, 217, WARM)
    c.rect(10, 112, 8, 20, (120, 110, 110)); c.rect(10, 112, 8, 2, SNOW)   # chimney
    for i in range(5):
        c.ellipse(11 + i * 3, 104 - i * 6, 16 + i * 3, 108 - i * 6, (225, 230, 240))
    snowy_roof(c, 0, 132, 56)
    snowy_roof(c, 0, 180, 76)
    c.rect(52, 137, 4, 43, LOG_D)
    c.rect(2, 120, 40, 9, (160, 30, 30)); c.text(4, 121, "LODGE", (255, 230, 200), 1)
    # lift hut (right)
    log_wall(c, 268, 137, 52, 43)
    log_wall(c, 248, 185, 72, 41)
    window(c, 278, 150, 12, 10); window(c, 300, 150, 12, 10)
    window(c, 262, 196, 14, 12)
    c.rect(286, 200, 26, 26, (60, 60, 80)); c.ellipse(290, 202, 308, 220, (110, 110, 130))   # bullwheel housing
    c.ellipse(295, 207, 303, 215, (40, 40, 50))
    snowy_roof(c, 264, 132, 56)
    snowy_roof(c, 244, 180, 76)
    c.rect(264, 137, 4, 43, LOG_D)
    c.rect(278, 120, 30, 9, (30, 80, 160)); c.text(281, 121, "LIFT", (255, 255, 255), 1)
    # log pile under snow (low center platform)
    x, y, w, _ = SKI["platforms"][8]
    for row, (inset, n) in enumerate(((0, 4), (7, 3), (14, 2))):
        ly = 220 - row * 8
        for i in range(n):
            lx = x + 4 + inset + i * 13
            c.rect(lx, ly - 7, 13, 8, LOG); c.rect(lx, ly, 13, 1, LOG_D)
            c.ellipse(lx + 8, ly - 7, lx + 13, ly, (210, 160, 110)); c.px(lx + 10, ly - 4, LOG_D)
    c.rect(x + 12, y, w - 24, 6, SNOW); c.rect(x + 10, y + 2, w - 20, 2, SNOW)
    c.rect(x + 12, y + 5, w - 24, 1, SNOW_SH)
    # ground
    c.rect(0, 226, W, H - 226, SNOW)
    c.rect(0, 226, W, 1, (255, 255, 255))
    for x in range(0, W, 3):
        c.px(x, 230 + (x * 5) % 7, SNOW_SH)
    c.line([(80, 239), (130, 228)], SNOW_SH); c.line([(86, 239), (136, 228)], SNOW_SH)   # ski tracks
    c.line([(200, 228), (250, 239)], SNOW_SH); c.line([(206, 228), (256, 239)], SNOW_SH)
    for sx in (84, 89):                                           # skis stuck in the snow
        c.rect(sx, 206, 2, 22, (220, 40, 40)); c.rect(sx, 206, 2, 1, (255, 200, 200))
    c.rect(226, 214, 2, 12, (90, 70, 50)); c.rect(222, 214, 10, 6, (255, 220, 0))        # trail sign
    c.px(226, 216, (0, 0, 0)); c.px(227, 217, (0, 0, 0))
    return dither(c.array())


STAGES = [(ATRIUM, draw_atrium), (ARCADE, draw_arcade), (SKI, draw_ski)]
