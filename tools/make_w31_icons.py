#!/usr/bin/env python3
# make_w31_icons.py - the Navigator 1.5 icon set, 32x32, 16 colours,
# and (2026-11-11) the 16x16 Gopher item-type icons.
#
# Part of Teletext Navigator.
# Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
# Licensed under the GNU Affero General Public License v3.0 or later.
#
# Each icon is drawn pixel by pixel in the standard Windows 16-colour
# (VGA) palette with a few primitives that never blend: no anti-aliasing,
# no gradients. The house style, so the set reads as one family:
#   - a 1px black outline round every object,
#   - flat VGA fills, a white highlight on the top/left of solid shapes,
#   - dark gray (#808080) for shading on the bottom/right,
#   - the background is button face #C0C0C0, which the shell treats as
#     see-through.
#
# Output: assets/w31icons/<name>.bmp (4 bpp BI_RGB, what windres embeds
# as BITMAP) and assets/w31icons/preview.png (8x, needs ImageMagick only
# to make the preview; the BMPs need nothing).
#
#   python tools/make_w31_icons.py

import os, struct, subprocess, sys

PAL = [  # Windows 16-colour order
    (0, 0, 0), (128, 0, 0), (0, 128, 0), (128, 128, 0),
    (0, 0, 128), (128, 0, 128), (0, 128, 128), (128, 128, 128),
    (192, 192, 192), (255, 0, 0), (0, 255, 0), (255, 255, 0),
    (0, 0, 255), (255, 0, 255), (0, 255, 255), (255, 255, 255),
]
K, MAR, GRN, OLI, NAV, PUR, TEA, DG, BG, RED, LIM, YEL, BLU, FUC, CYA, WHT = range(16)

FONT = {  # 3x5 pixel font, rows top to bottom
    'A': ["010", "101", "111", "101", "101"], 'B': ["110", "101", "110", "101", "110"],
    'C': ["011", "100", "100", "100", "011"], 'D': ["110", "101", "101", "101", "110"],
    'E': ["111", "100", "110", "100", "111"], 'I': ["111", "010", "010", "010", "111"],
    'K': ["101", "101", "110", "101", "101"], 'N': ["110", "101", "101", "101", "101"],
    'O': ["010", "101", "101", "101", "010"], 'R': ["110", "101", "110", "101", "101"],
    'S': ["011", "100", "010", "001", "110"], 'U': ["101", "101", "101", "101", "111"],
    'W': ["101", "101", "111", "111", "101"], '>': ["100", "010", "001", "010", "100"],
    '_': ["000", "000", "000", "000", "111"], '@': ["010", "101", "111", "100", "011"],
    '1': ["010", "110", "010", "010", "111"], '0': ["111", "101", "101", "101", "111"],
}


class Icon:
    def __init__(self, n=32):
        # n = 32 for the ribbon set; 16 for the Gopher item icons (2026-11-11)
        self.n = n
        self.p = [[BG] * n for _ in range(n)]
        # 2026-11-23 (Navigator 2.0): an icon may carry its own palette,
        # the VGA order with unused slots given exact colours (the Gopher+
        # badge, refshots/ref52). None = the plain VGA palette, so every
        # other bitmap is written byte for byte as before.
        self.pal = None

    def px(self, x, y, c):
        if 0 <= x < self.n and 0 <= y < self.n:
            self.p[y][x] = c

    def fill(self, x0, y0, x1, y1, c):  # inclusive
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                self.px(x, y, c)

    def frame(self, x0, y0, x1, y1, c=K):
        for x in range(x0, x1 + 1):
            self.px(x, y0, c); self.px(x, y1, c)
        for y in range(y0, y1 + 1):
            self.px(x0, y, c); self.px(x1, y, c)

    def box(self, x0, y0, x1, y1, fillc, hi=True):
        """Outlined solid with a white top/left and gray bottom/right."""
        self.fill(x0, y0, x1, y1, fillc)
        if hi:
            self.line(x0 + 1, y0 + 1, x1 - 1, y0 + 1, WHT)
            self.line(x0 + 1, y0 + 1, x0 + 1, y1 - 1, WHT)
            self.line(x0 + 1, y1 - 1, x1 - 1, y1 - 1, DG)
            self.line(x1 - 1, y0 + 1, x1 - 1, y1 - 1, DG)
        self.frame(x0, y0, x1, y1)

    def line(self, x0, y0, x1, y1, c):
        dx, dy = abs(x1 - x0), -abs(y1 - y0)
        sx, sy = (1 if x0 < x1 else -1), (1 if y0 < y1 else -1)
        err = dx + dy
        while True:
            self.px(x0, y0, c)
            if x0 == x1 and y0 == y1:
                break
            e2 = 2 * err
            if e2 >= dy:
                err += dy; x0 += sx
            if e2 <= dx:
                err += dx; y0 += sy

    def disc(self, cx, cy, rx, ry, c, outline=K):
        for y in range(self.n):
            for x in range(self.n):
                v = ((x - cx) / rx) ** 2 + ((y - cy) / ry) ** 2
                if v <= 1.0:
                    self.px(x, y, c)
        if outline is not None:
            for y in range(self.n):
                for x in range(self.n):
                    if self.inside(x, y, cx, cy, rx, ry) and any(
                            not self.inside(x + a, y + b, cx, cy, rx, ry)
                            for a, b in ((1, 0), (-1, 0), (0, 1), (0, -1))):
                        self.px(x, y, outline)

    @staticmethod
    def inside(x, y, cx, cy, rx, ry):
        return ((x - cx) / rx) ** 2 + ((y - cy) / ry) ** 2 <= 1.0

    def text(self, x, y, s, c):
        for ch in s:
            g = FONT.get(ch)
            if g:
                for r, row in enumerate(g):
                    for q, bit in enumerate(row):
                        if bit == '1':
                            self.px(x + q, y + r, c)
            x += 4

    def tri(self, pts, c):
        (ax, ay), (bx, by), (cx, cy) = pts
        def s(px_, py_, x1, y1, x2, y2):
            return (px_ - x2) * (y1 - y2) - (x1 - x2) * (py_ - y2)
        for y in range(self.n):
            for x in range(self.n):
                d1 = s(x, y, ax, ay, bx, by); d2 = s(x, y, bx, by, cx, cy)
                d3 = s(x, y, cx, cy, ax, ay)
                neg = d1 < 0 or d2 < 0 or d3 < 0
                pos = d1 > 0 or d2 > 0 or d3 > 0
                if not (neg and pos):
                    self.px(x, y, c)


def crt(ic, x0, y0, x1, y1, screen):
    """A period monitor: gray case, black screen well, foot."""
    ic.box(x0, y0, x1, y1, WHT)
    ic.fill(x0 + 2, y0 + 2, x1 - 2, y1 - 2, BG)
    ic.line(x0 + 1, y0 + 1, x1 - 1, y0 + 1, WHT)
    ic.line(x0 + 1, y0 + 1, x0 + 1, y1 - 1, WHT)
    ic.line(x0 + 1, y1 - 1, x1 - 1, y1 - 1, DG)
    ic.line(x1 - 1, y0 + 1, x1 - 1, y1 - 1, DG)
    ic.frame(x0 + 3, y0 + 3, x1 - 3, y1 - 5)
    ic.fill(x0 + 4, y0 + 4, x1 - 4, y1 - 6, screen)
    ic.px(x1 - 4, y1 - 3, LIM)                       # power lamp
    ic.box(x0 + 7, y1 + 1, x1 - 7, y1 + 3, BG, hi=False)  # foot


def icon_home():
    ic = Icon()
    ic.fill(21, 4, 24, 12, MAR); ic.frame(21, 4, 24, 12)            # chimney
    ic.tri(((15, 3), (1, 16), (30, 16)), RED)                       # roof
    ic.line(15, 3, 1, 16, K); ic.line(16, 3, 30, 16, K); ic.line(1, 16, 30, 16, K)
    ic.line(15, 5, 4, 15, YEL)                                      # sunlit edge
    ic.box(5, 16, 26, 28, WHT)
    ic.box(8, 19, 14, 24, CYA, hi=False)                            # window
    ic.line(11, 19, 11, 24, K); ic.line(8, 21, 14, 21, K)
    ic.box(17, 19, 23, 28, NAV, hi=False)                           # door
    ic.px(21, 24, YEL)
    ic.fill(0, 29, 31, 30, GRN); ic.line(0, 29, 31, 29, LIM)        # lawn
    return ic


def icon_start():                                 # 2026-11-23: a checkered flag
    """START, Navigator 2.0 review round 1 (docs/2026-11-23_NAVIGATOR_2.0_UI.md):
    a checkered flag on a pole. The flag waves (each column drops by a
    sine), black and white squares of 4 px, a black outline; the pole dark
    gray with a white highlight, a yellow knob on top. The power button it
    replaces is kept as icon_start_power() (the not-connected watermark is
    drawn from the same glyph in suite_w31.c)."""
    import math
    ic = Icon()
    x0, top, cols, rows = 9, 5, 5, 4                 # 5 x 4 squares of 4 px
    # the wave steps by whole columns of squares, so every square stays whole
    drops = [0, -1, -2, -1, 1]
    for c in range(cols):
        d = drops[c]
        for r in range(rows):
            col = WHT if (c + r) % 2 == 0 else K
            ic.fill(x0 + 4 * c, top + d + 4 * r, x0 + 4 * c + 3, top + d + 4 * r + 3, col)
        xa, xb = x0 + 4 * c, x0 + 4 * c + 3
        ic.line(xa, top + d - 1, xb, top + d - 1, K)                 # outline, top
        ic.line(xa, top + d + 4 * rows, xb, top + d + 4 * rows, K)   # outline, bottom
        if c > 0 and drops[c - 1] != d:                              # join the steps
            p = drops[c - 1]
            ic.line(xa, top + min(p, d) - 1, xa, top + max(p, d) - 1, K)
            ic.line(xa, top + min(p, d) + 4 * rows, xa, top + max(p, d) + 4 * rows, K)
    xe = x0 + 4 * cols                                               # the free end
    ic.line(xe, top + drops[-1] - 1, xe, top + drops[-1] + 4 * rows, K)
    ic.fill(5, 4, 7, 30, DG); ic.frame(4, 3, 8, 30)  # the pole
    ic.line(5, 4, 5, 29, WHT)
    ic.disc(6, 2.5, 2.4, 2.4, YEL)                   # the knob, outlined
    ic.px(5, 1, WHT)
    return ic


def icon_start_power():                           # 2026-11-21 .. 2026-11-23
    """The START icon until 2026-11-23 (kept, not used by the ribbon): a
    round green power button. Black rim, a lime crescent of light at the
    top left, the IEC 5009 power symbol in white."""
    import math
    ic = Icon()
    cx, cy, r = 15.5, 15.5, 14.6
    for y in range(32):
        for x in range(32):
            d = math.hypot(x - cx, y - cy)
            if d > r:
                continue
            c = GRN
            if math.hypot(x - (cx + 2.6), y - (cy + 2.6)) > r - 0.4:
                c = LIM                                  # the light
            ic.px(x, y, c)
    # the rim: every disc pixel with an outside 4-neighbour
    for y in range(32):
        for x in range(32):
            if math.hypot(x - cx, y - cy) <= r and any(
                    math.hypot(x + a - cx, y + b - cy) > r
                    for a, b in ((1, 0), (-1, 0), (0, 1), (0, -1))):
                ic.px(x, y, K)
    # the power symbol: a broken ring and a stem through the gap
    for y in range(32):
        for x in range(32):
            dx, dy = x - cx, y - (cy + 1)
            d = math.hypot(dx, dy)
            if 6.0 <= d <= 8.3 and not (dy < 0 and abs(dx) < 4.2):
                ic.px(x, y, WHT)
    ic.fill(15, 5, 16, 15, WHT)
    return ic


def icon_ripscrip():
    ic = Icon()
    crt(ic, 2, 2, 29, 25, BLU)
    ic.disc(22, 9, 2.6, 2.6, YEL, outline=None)                     # sun
    ic.fill(6, 15, 25, 18, GRN)                                     # hills
    ic.disc(11, 15, 5, 3, GRN, outline=None)
    ic.fill(7, 10, 14, 13, BG); ic.line(7, 10, 14, 10, WHT)         # a RIP button
    ic.line(7, 10, 7, 13, WHT); ic.line(7, 13, 14, 13, DG); ic.line(14, 10, 14, 13, DG)
    ic.fill(9, 11, 12, 12, RED)
    ic.fill(6, 6, 25, 6, BLU)
    return ic


def icon_nabu():
    # 2026-11-15 (operator): the NABU came by cable: a TV set standing on a
    # cable-TV box (the adaptor), its channel display lit.
    ic = Icon()
    ic.box(3, 1, 28, 19, OLI)                                       # wooden TV
    ic.frame(5, 3, 22, 17); ic.fill(6, 4, 21, 16, TEA)
    ic.text(6, 8, "NABU", WHT)
    ic.fill(24, 4, 26, 5, K); ic.fill(24, 8, 26, 9, K)              # knobs
    ic.line(24, 14, 26, 14, YEL)
    ic.fill(7, 20, 9, 21, K); ic.fill(22, 20, 24, 21, K)            # feet
    ic.box(1, 22, 30, 30, DG)                                       # the cable box
    ic.line(2, 23, 29, 23, BG)
    ic.fill(4, 25, 12, 28, K)                                       # channel display
    ic.fill(5, 26, 6, 27, RED); ic.fill(8, 26, 9, 27, RED); ic.px(11, 27, RED)
    for x in (16, 19, 22, 25):                                      # channel buttons
        ic.fill(x, 26, x + 1, 27, BG); ic.px(x + 1, 27, K)
    ic.px(28, 26, LIM)                                              # power lamp
    return ic


def icon_videotex():
    ic = Icon()
    ic.box(4, 1, 27, 20, MAR)                                       # Minitel case
    ic.frame(7, 3, 24, 17); ic.fill(8, 4, 23, 16, K)
    blocks = [(9, 5, RED), (12, 5, YEL), (15, 5, LIM), (18, 5, CYA), (21, 5, FUC),
              (9, 9, BLU), (12, 9, WHT), (15, 9, WHT), (18, 9, WHT),
              (9, 13, LIM), (12, 13, LIM), (15, 13, YEL), (18, 13, RED), (21, 13, RED)]
    for x, y, c in blocks:
        ic.fill(x, y, x + 1, y + 2, c)
    ic.tri(((2, 31), (6, 21), (25, 21)), OLI)                       # keyboard flap
    ic.tri(((2, 31), (25, 21), (29, 31)), OLI)
    ic.line(2, 31, 6, 21, K); ic.line(6, 21, 25, 21, K)
    ic.line(25, 21, 29, 31, K); ic.line(2, 31, 29, 31, K)
    for y in (24, 27):
        for x in range(8 if y == 24 else 6, 25 if y == 24 else 26, 3):
            ic.fill(x, y, x + 1, y + 1, WHT)
    ic.fill(21, 29, 24, 30, LIM)                                    # Envoi
    return ic


def icon_web():
    ic = Icon()
    ic.disc(15.5, 15.5, 13.5, 13.5, BLU)
    land = [(9, 6, 15, 9), (7, 9, 13, 14), (10, 14, 13, 18), (11, 18, 13, 23),
            (18, 8, 22, 10), (17, 11, 24, 15), (19, 15, 22, 21), (23, 19, 25, 22)]
    for x0, y0, x1, y1 in land:
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                if Icon.inside(x, y, 15.5, 15.5, 12.5, 12.5):
                    ic.px(x, y, GRN)
    for y in range(32):                                             # meridians
        for x in range(32):
            if Icon.inside(x, y, 15.5, 15.5, 12.5, 12.5) and (
                    abs(((x - 15.5) / 6.5) ** 2 + ((y - 15.5) / 12.5) ** 2 - 1) < 0.12
                    or y == 15 or x == 15):
                ic.px(x, y, CYA)
    ic.disc(10, 9, 2, 1.5, WHT, outline=None)                       # shine
    for y in range(32):
        for x in range(32):
            if Icon.inside(x, y, 15.5, 15.5, 13.5, 13.5) and any(
                    not Icon.inside(x + a, y + b, 15.5, 15.5, 13.5, 13.5)
                    for a, b in ((1, 0), (-1, 0), (0, 1), (0, -1))):
                ic.px(x, y, K)
    return ic


def icon_gopher():
    # 2026-11-15 (operator): a gopher's incisors are white and square, not
    # yellow triangles; the muzzle is the fur's own colour, the two teeth a
    # white block with a black outline and a parting line.
    ic = Icon()
    ic.disc(16, 27, 13, 3.5, K, outline=None)                       # burrow
    ic.disc(16, 17, 9, 10, OLI)                                     # body
    ic.disc(9, 7, 2.5, 2.5, OLI); ic.disc(23, 7, 2.5, 2.5, OLI)     # ears
    ic.px(9, 7, MAR); ic.px(23, 7, MAR)
    ic.disc(16, 13, 8, 7, OLI)                                      # head
    ic.fill(12, 10, 13, 11, K); ic.fill(19, 10, 20, 11, K)          # eyes
    ic.px(12, 10, WHT); ic.px(19, 10, WHT)
    ic.fill(15, 14, 17, 15, K)                                      # nose
    ic.line(13, 16, 15, 17, K); ic.line(19, 16, 17, 17, K)          # mouth
    ic.fill(14, 18, 18, 21, WHT); ic.frame(13, 17, 19, 22)          # two square incisors
    ic.line(16, 18, 16, 21, K)
    ic.fill(9, 21, 12, 22, OLI); ic.fill(20, 21, 23, 22, OLI)       # paws
    ic.frame(9, 21, 12, 22); ic.frame(20, 21, 23, 22)
    ic.fill(0, 28, 31, 31, GRN)
    ic.disc(16, 27, 12, 2.5, K, outline=None)
    for x in range(0, 32, 3):
        ic.px(x, 27 if x < 4 or x > 27 else 31, LIM)
    ic.fill(9, 25, 23, 26, OLI); ic.line(8, 25, 24, 25, K)          # body into hole
    # 2026-11-23 (Navigator 2.0, the tab is "Gopher+"): the Gopher+ badge of
    # refshots/ref52 at the lower right, an 11x11 lamp panel: a 1px #565656
    # border, the #060b07 panel and a 7x7 plus three pixels thick in the
    # lamp's lit green #49ff78. Those three colours are exact, put in three
    # palette slots this icon never uses (navy, purple, teal), so the
    # bitmap stays 4 bpp and no other icon changes.
    pal = list(PAL)
    pal[NAV] = (0x06, 0x0B, 0x07)                                    # panel
    pal[PUR] = (0x56, 0x56, 0x56)                                    # border
    pal[TEA] = (0x49, 0xFF, 0x78)                                    # glyph
    ic.pal = pal
    ic.fill(21, 21, 31, 31, NAV); ic.frame(21, 21, 31, 31, PUR)
    ic.fill(25, 23, 27, 29, TEA); ic.fill(23, 25, 29, 27, TEA)      # the plus
    return ic


def icon_arpanet():
    ic = Icon()
    ic.box(2, 9, 26, 27, WHT, hi=False)                             # envelope
    ic.line(2, 9, 14, 19, K); ic.line(26, 9, 14, 19, K)
    ic.line(2, 27, 11, 17, DG); ic.line(26, 27, 17, 17, DG)
    for x in range(3, 26, 4):                                       # air mail edge
        ic.px(x, 26, RED); ic.px(x + 1, 26, RED); ic.px(x + 2, 26, BLU)
    ic.box(19, 11, 24, 16, RED, hi=False)                           # stamp
    ic.px(21, 13, YEL); ic.px(22, 14, YEL)
    nodes = [(20, 2), (29, 4), (27, 11)]                            # ARPANET IMPs
    ic.line(20, 2, 29, 4, NAV); ic.line(29, 4, 27, 11, NAV); ic.line(20, 2, 27, 11, NAV)
    for x, y in nodes:
        ic.fill(x - 1, y - 1, x + 1, y + 1, BLU); ic.frame(x - 1, y - 1, x + 1, y + 1)
    return ic


def icon_gemini():                                # 2026-12-01: the Gemini tab (2.1)
    # Candidate 6 of docs/2026-12-01_NAVIGATOR_21_GEMINI_ICON_VARIANTS.md,
    # "Night sky, Castor + Pollux", the publisher's pick (2026-12-01): a
    # round coin with the house's BLACK rim, a 1 px gold ring #FFCC00, a
    # dark-lavender disc #463C92, the Gemini twins sign in white with a
    # black outline and a lavender #8A7BE0 shade bottom/right, and the two
    # stars of Gemini (Castor and Pollux) as gold twinkles above and below.
    # Everything outside the coin stays BG (#C0C0C0), which w31_draw_icon
    # and the desktop's TransparentBlt leave out. The three colours take
    # palette slots this icon never uses (navy, purple, olive): still a
    # 16-colour bitmap. Replaces the lavender coin of refshots/ref66
    # (b89607dd), whose dark-lavender rim sank into the navy desktop.
    import math
    ic = Icon()
    pal = list(PAL)
    pal[NAV] = (0x46, 0x3C, 0x92)                # dark lavender: the disc
    pal[PUR] = (0x8A, 0x7B, 0xE0)                # lavender: the sign's shade
    pal[OLI] = (0xFF, 0xCC, 0x00)                # gold: the ring, the stars
    ic.pal = pal
    DISC, SHADE, GOLD = NAV, PUR, OLI
    C, R = 16.0, 15.4                            # pixel centres at x + 0.5
    # the coin: 1 px black rim, 1 px gold ring, the disc (depth = 4-neighbour
    # steps to the outside)
    d = {(x, y) for y in range(32) for x in range(32)
         if math.hypot(x + 0.5 - C, y + 0.5 - C) <= R}
    def depth(x, y):
        k = 0
        while all((x + a * j, y + b * j) in d for j in range(1, k + 2)
                  for a, b in ((1, 0), (-1, 0), (0, 1), (0, -1))):
            k += 1
            if k > 6: break
        return k
    for (x, y) in d:
        k = depth(x, y)
        ic.px(x, y, K if k < 1 else GOLD if k < 2 else DISC)
    # the twins: a top bar bowed up (ends 1.8 px lower), a bottom bar bowed
    # down, two 3 px pillars 3 px either side of the centre
    x0, x1, ytop, ybot, tb, pw, inset, bow = 7, 24, 8.0, 24.0, 3, 3, 3.0, 1.8
    cx, hw = (x0 + x1 + 1) / 2.0, (x1 + 1 - x0) / 2.0
    m = set()
    for y in range(32):
        for x in range(32):
            fx, fy = x + 0.5, y + 0.5
            if x0 <= x <= x1:
                u = (fx - cx) / hw
                t, b = ytop + bow * u * u, ybot - bow * u * u
                if t <= fy < t + tb or b - tb <= fy < b:
                    m.add((x, y))
            for pa in (cx - inset - pw, cx + inset):
                if pa <= fx < pa + pw and ytop + tb - 0.5 <= fy < ybot - tb + 0.5:
                    m.add((x, y))
    for (x, y) in m:                             # white, shaded bottom/right
        ic.px(x, y, SHADE if ((x + 1, y) not in m or (x, y + 1) not in m) else WHT)
    for y in range(32):                          # the black outline
        for x in range(32):
            if (x, y) not in m and any((x + a, y + b) in m
                                       for a, b in ((1, 0), (-1, 0), (0, 1), (0, -1))):
                ic.px(x, y, K)
    for sx, sy in ((15, 5), (16, 26)):           # Castor and Pollux
        for a, b in ((0, -1), (-1, 0), (1, 0), (0, 1)):
            ic.px(sx + a, sy + b, GOLD)
        ic.px(sx, sy, WHT)
    return ic


def icon_wais():
    ic = Icon()
    books = [(2, 20, 25, 23, RED), (4, 24, 27, 27, BLU), (1, 28, 24, 31, GRN)]
    for x0, y0, x1, y1, c in books:
        ic.box(x0, y0, x1, y1, c, hi=False)
        ic.line(x0 + 2, y0 + 1, x1 - 2, y0 + 1, WHT)
        ic.fill(x1 - 3, y0 + 1, x1 - 1, y1 - 1, WHT)
    ic.disc(12, 10, 8, 8, CYA)                                      # lens
    ic.disc(12, 10, 6, 6, CYA, outline=None)
    ic.line(8, 6, 10, 5, WHT); ic.line(7, 7, 7, 9, WHT)
    for i in range(7):                                              # handle
        ic.fill(17 + i, 16 + i, 19 + i, 17 + i, MAR)
    ic.line(18, 14, 26, 22, K); ic.line(16, 16, 24, 24, K); ic.line(24, 24, 26, 22, K)
    ic.line(17, 16, 23, 22, RED)
    return ic


def icon_archie():
    ic = Icon()
    ic.box(4, 1, 25, 30, DG)                                        # cabinet
    for y0 in (3, 12, 21):
        ic.box(6, y0, 23, y0 + 7, BG)
        ic.box(11, y0 + 2, 18, y0 + 4, WHT, hi=False)               # label
        ic.line(13, y0 + 5, 16, y0 + 5, K)                          # handle
    ic.line(12, 5, 17, 5, NAV); ic.line(12, 14, 16, 14, NAV); ic.line(12, 23, 17, 23, NAV)
    ic.box(20, 16, 30, 30, YEL)                                     # a found file
    ic.fill(27, 16, 30, 19, BG); ic.line(27, 16, 27, 19, K); ic.line(27, 19, 30, 19, K)
    ic.line(26, 16, 30, 20, K)
    for y in (22, 24, 26):
        ic.line(22, y, 27, y, DG)
    return ic



def icon_ftp():                                  # 2026-11-12: the FTP tab
    """A folder on the server, a green arrow down, a floppy disk: download."""
    ic = Icon()
    ic.fill(2, 3, 8, 6, YEL); ic.frame(2, 3, 8, 6)                  # folder tab
    ic.box(2, 6, 16, 16, YEL)                                       # folder
    ic.line(3, 7, 15, 7, WHT)
    ic.fill(19, 2, 23, 11, LIM)                                     # arrow shaft
    ic.line(19, 2, 23, 2, K); ic.line(19, 2, 19, 11, K); ic.line(23, 2, 23, 11, K)
    ic.tri(((15, 11), (27, 11), (21, 18)), LIM)                     # arrow head
    ic.line(15, 11, 19, 11, K); ic.line(23, 11, 27, 11, K)
    ic.line(15, 11, 21, 18, K); ic.line(27, 11, 21, 18, K)
    ic.line(20, 3, 20, 10, WHT)                                     # shaft shine
    ic.box(8, 19, 28, 31, NAV, hi=False)                            # floppy
    ic.fill(12, 20, 23, 24, BG); ic.frame(12, 19, 23, 24)           # shutter
    ic.fill(19, 21, 21, 23, NAV)                                    # its window
    ic.fill(11, 26, 25, 30, WHT); ic.frame(11, 26, 25, 31)          # label
    ic.line(13, 28, 22, 28, DG)
    ic.px(9, 20, BG)                                                # write-protect notch
    return ic


def icon_newsgroups():                           # 2026-11-13: the Newsgroups tab
    """A cork bulletin board with three notes pinned to it: a newsgroup is
    a board of postings (not a newspaper: three other tabs carry one)."""
    ic = Icon()
    ic.box(1, 3, 30, 28, OLI, hi=False)                             # the board
    ic.frame(2, 4, 29, 27)                                          # its inner edge
    ic.fill(3, 5, 28, 26, OLI)
    for x, y in ((5, 24), (12, 6), (19, 25), (26, 13), (8, 15), (24, 21)):
        ic.px(x, y, MAR)                                            # cork grain
    ic.line(1, 3, 30, 3, K); ic.line(2, 2, 29, 2, DG)               # top rail
    notes = [(4, 7, 14, 18, WHT), (16, 6, 27, 15, YEL), (12, 17, 24, 26, CYA)]
    for x0, y0, x1, y1, c in notes:
        ic.box(x0, y0, x1, y1, c, hi=False)
        for y in range(y0 + 4, y1 - 1, 2):
            ic.line(x0 + 2, y, x1 - 2 - (y % 3), y, NAV if c != CYA else K)
    for cx, cy in ((9, 8), (21, 7), (18, 18)):                      # red pins
        ic.fill(cx - 1, cy - 1, cx + 1, cy + 1, RED); ic.frame(cx - 1, cy - 1, cx + 1, cy + 1)
        ic.px(cx, cy - 1, WHT)
    ic.box(11, 28, 20, 30, DG, hi=False)                            # the stand
    return ic


def icon_irc():
    ic = Icon()
    ic.box(1, 2, 21, 15, WHT, hi=False)                             # balloon 1
    ic.tri(((5, 15), (9, 15), (4, 20)), WHT)
    ic.line(5, 16, 4, 20, K); ic.line(4, 20, 9, 16, K); ic.line(6, 15, 8, 15, WHT)
    for y, x1 in ((5, 17), (8, 14), (11, 18)):
        ic.line(4, y, x1, y, NAV)
    ic.box(11, 14, 30, 26, YEL, hi=False)                           # balloon 2
    ic.tri(((23, 26), (27, 26), (28, 31)), YEL)
    ic.line(23, 27, 28, 31, K); ic.line(28, 31, 27, 26, K); ic.line(24, 26, 26, 26, YEL)
    for y, x1 in ((17, 26), (20, 23), (23, 27)):
        ic.line(14, y, x1, y, MAR)
    return ic


def icon_cuseeme():
    # 2026-11-15 (operator): the camera without the lens hood on the right.
    ic = Icon()
    ic.box(7, 9, 25, 25, DG)                                        # camera body
    ic.box(9, 5, 17, 9, DG, hi=False)                               # viewfinder
    ic.disc(19, 17, 5, 5, K, outline=None)                          # lens
    ic.disc(19, 17, 3.5, 3.5, BLU, outline=None)
    ic.px(18, 16, CYA); ic.px(17, 15, WHT)
    ic.fill(10, 12, 11, 13, RED)                                    # on air lamp
    ic.fill(13, 26, 19, 27, K); ic.line(16, 27, 16, 30, K)          # tripod
    ic.line(16, 28, 12, 31, K); ic.line(16, 28, 20, 31, K)
    return ic


def icon_terminal():
    # 2026-11-15 (operator): the screen alone, no keyboard strip under it.
    ic = Icon()
    crt(ic, 1, 3, 30, 26, K)
    ic.text(6, 8, ">", YEL)
    ic.line(11, 10, 19, 10, YEL); ic.line(6, 14, 22, 14, YEL)
    ic.line(6, 17, 16, 17, YEL)
    ic.text(18, 16, "_", YEL)
    return ic


def icon_bbs():                                  # 2026-11-15: the BBS tab (1.7)
    """An external modem, the caller's half of a bulletin board call: a
    beige-gray case with its row of red status lamps lit across the front.
    (Operator, 2026-11-15: the modem alone, nothing hanging below it.)"""
    ic = Icon()
    ic.box(1, 12, 30, 24, BG)                                       # the case
    ic.line(2, 13, 29, 13, WHT)
    ic.fill(3, 10, 28, 11, BG); ic.line(3, 10, 28, 10, K)           # sloped top
    ic.line(2, 11, 3, 10, K); ic.line(28, 10, 29, 11, K)
    ic.fill(3, 16, 28, 20, K)                                       # the lamp panel
    for i, c in enumerate((RED, RED, MAR, RED, RED, RED, MAR, RED)):
        ic.fill(5 + 3 * i, 17, 6 + 3 * i, 18, c)                    # HS AA CD OH RD SD TR MR
    ic.line(4, 22, 9, 22, DG)                                       # the badge
    return ic


def icon_newspaper():                            # 2026-11-21: the Newspaper (1.8)
    """A folded broadsheet: a second sheet behind, the masthead, a bold
    headline, a picture and columns of text. (Not a bulletin board: that is
    the Newsgroups icon.)"""
    ic = Icon()
    ic.box(8, 5, 29, 30, WHT, hi=False)                             # the sheet behind
    ic.line(9, 29, 28, 29, DG); ic.line(28, 6, 28, 29, DG)
    ic.box(3, 2, 25, 27, WHT, hi=False)                             # the front page
    ic.line(4, 26, 24, 26, DG); ic.line(24, 3, 24, 26, DG)          # its shade
    ic.fill(5, 4, 22, 7, NAV)                                       # masthead
    ic.line(6, 5, 21, 5, WHT)                                       # its lettering band
    ic.px(7, 6, WHT); ic.px(10, 6, WHT); ic.px(13, 6, WHT); ic.px(16, 6, WHT); ic.px(19, 6, WHT)
    ic.line(5, 9, 22, 9, K)                                         # the rule
    ic.line(5, 11, 22, 11, K); ic.line(5, 12, 18, 12, K)            # the headline
    ic.fill(5, 14, 12, 21, CYA); ic.frame(5, 14, 12, 21)            # the picture
    ic.fill(6, 19, 11, 20, GRN); ic.px(7, 18, GRN); ic.px(8, 18, GRN)
    ic.px(10, 16, YEL)
    for y in (14, 16, 18, 20):                                      # a column
        ic.line(14, y, 22, y, DG)
    for y in (23, 25):                                              # the body
        ic.line(5, y, 22 - (y % 3), y, DG)
    return ic


def icon_dictionary():                           # 2026-12-06: the Dictionary (2.1)
    """An open dictionary seen from the front: a red cover, two white pages,
    a capital A over its entry on the left, thumb-index tabs down the
    right edge."""
    ic = Icon()
    ic.box(1, 6, 30, 28, RED, hi=False)                             # cover
    ic.line(2, 27, 29, 27, MAR); ic.line(29, 7, 29, 27, MAR)
    ic.fill(3, 4, 15, 25, WHT); ic.frame(3, 4, 15, 25)              # left page
    ic.fill(16, 4, 28, 25, WHT); ic.frame(16, 4, 28, 25)            # right page
    ic.line(14, 5, 14, 24, DG); ic.line(17, 5, 17, 24, BG)          # the gutter's shade
    ic.line(13, 5, 13, 24, BG)
    ic.line(4, 25, 14, 25, K); ic.line(17, 25, 27, 25, K)
    for x, y in ((7, 7), (8, 7), (6, 9), (9, 9), (6, 8), (9, 8),    # a capital A
                 (5, 10), (6, 10), (9, 10), (10, 10), (5, 11), (6, 11), (7, 11), (8, 11),
                 (9, 11), (10, 11), (5, 12), (10, 12), (5, 13), (10, 13), (7, 6), (8, 6)):
        ic.px(x, y, NAV)
    for y in (16, 18, 20, 22):                                      # its entry
        ic.line(5, y, 11 - (y == 22) * 3, y, DG)
    ic.line(19, 7, 23, 7, NAV)                                      # headwords, right
    ic.line(19, 9, 24, 9, DG); ic.line(19, 11, 22, 11, DG)
    ic.line(19, 14, 22, 14, NAV)
    ic.line(19, 16, 24, 16, DG); ic.line(19, 18, 24, 18, DG); ic.line(19, 20, 21, 20, DG)
    for k, y in enumerate((6, 11, 16, 21)):                         # thumb index
        ic.fill(26, y, 27, y + 2, (YEL, LIM, CYA, YEL)[k]); ic.line(25, y, 25, y + 2, K)
        ic.line(25, y + 3, 27, y + 3, K)
    return ic


def icon_gwbasic():
    ic = Icon()
    ic.box(2, 2, 29, 29, K, hi=False)                               # 5.25" floppy
    ic.line(3, 3, 28, 3, DG); ic.line(3, 3, 3, 28, DG)
    ic.disc(15.5, 18.5, 3.5, 3.5, BG, outline=DG)                   # hub
    ic.disc(15.5, 18.5, 1.6, 1.6, K, outline=None)
    ic.fill(14, 24, 17, 28, DG); ic.frame(14, 24, 17, 28, DG)       # head slot
    ic.fill(14, 25, 17, 27, K)
    ic.fill(5, 5, 26, 13, WHT)                                      # label
    ic.line(5, 13, 26, 13, BLU)
    ic.text(6, 6, "BASIC", NAV)
    ic.disc(9, 18.5, 0.9, 0.9, BG, outline=None)                    # index hole
    ic.fill(2, 7, 2, 9, BG)                                         # write notch
    return ic


ICONS = [
    ("home", icon_home), ("start", icon_start), ("ripscrip", icon_ripscrip), ("bbs", icon_bbs), ("nabu", icon_nabu),
    ("videotex", icon_videotex), ("web", icon_web), ("gopher", icon_gopher),
    ("arpanet", icon_arpanet), ("wais", icon_wais), ("archie", icon_archie),
    ("ftp", icon_ftp), ("newsgroups", icon_newsgroups), ("irc", icon_irc), ("cuseeme", icon_cuseeme), ("terminal", icon_terminal),
    ("gwbasic", icon_gwbasic), ("gemini", icon_gemini), ("newspaper", icon_newspaper),
    ("dictionary", icon_dictionary),
]


# ---------------------------------------------------------------------
# Gopher item-type icons, 16x16 (2026-11-11,
# docs/2026-11-11_W31_MENUS_GOPHER_ICONS.md). Same palette, same house
# style as the ribbon set above, at the size of a Gopher menu row (22px,
# the icon centred on the 18px text). They sit on the white document, so
# every object has its black outline; #C0C0C0 is see-through as above.
# Mapped by the Gopher item-type character in src/gopher_module.c.
# ---------------------------------------------------------------------

def gt_menu():                                   # type 1: a yellow folder
    ic = Icon(16)
    ic.fill(1, 2, 6, 5, YEL); ic.frame(1, 2, 6, 5)              # the tab
    ic.box(1, 5, 14, 13, YEL)                                   # the folder
    ic.line(2, 6, 13, 6, WHT)
    return ic


def gt_text():                                   # type 0: a page with lines
    ic = Icon(16)
    ic.fill(3, 1, 12, 14, WHT)
    ic.line(3, 1, 9, 1, K); ic.line(3, 1, 3, 14, K)
    ic.line(3, 14, 12, 14, K); ic.line(12, 4, 12, 14, K)
    ic.line(9, 1, 12, 4, K)                                     # dog-ear
    ic.fill(9, 2, 9, 4, BG); ic.px(10, 3, BG); ic.px(10, 4, BG); ic.px(11, 4, BG)
    ic.line(9, 1, 9, 4, K); ic.line(9, 4, 12, 4, K)
    ic.px(10, 2, DG); ic.px(10, 3, DG); ic.px(11, 3, DG)
    for y in (6, 8, 10, 12):
        ic.line(5, y, 10 if y != 12 else 8, y, DG)
    return ic


def gt_search():                                 # type 7: a magnifying glass
    ic = Icon(16)
    ic.disc(6, 6, 4.6, 4.6, CYA)                                # the lens
    ic.px(4, 4, WHT); ic.px(5, 4, WHT); ic.px(4, 5, WHT)        # its glint
    for d in range(0, 5):                                       # the handle
        ic.px(9 + d, 10 + d, K); ic.px(10 + d, 10 + d, MAR); ic.px(10 + d, 9 + d, K)
        ic.px(11 + d, 10 + d, K)
    return ic


def gt_telnet():                                 # types 8, T: a terminal
    ic = Icon(16)
    ic.box(1, 1, 14, 11, BG)                                    # the case
    ic.fill(3, 3, 12, 9, K)                                     # the screen
    ic.px(4, 4, LIM); ic.px(5, 5, LIM); ic.px(4, 6, LIM)        # ">"
    ic.line(7, 6, 9, 6, LIM)                                    # "_"
    ic.fill(5, 12, 10, 12, DG); ic.box(3, 13, 12, 14, BG, hi=False)   # the stand
    return ic


def gt_image():                                  # types I, g: a framed picture
    ic = Icon(16)
    ic.fill(1, 2, 14, 13, CYA)
    ic.disc(11, 5, 1.6, 1.6, YEL, outline=None)                 # the sun
    ic.tri([(1, 12), (6, 6), (11, 12)], GRN)                    # the hill
    ic.tri([(6, 12), (10, 8), (14, 12)], LIM)
    ic.fill(2, 12, 13, 12, GRN)
    ic.frame(1, 2, 14, 13)
    ic.frame(0, 1, 15, 14, OLI)                                 # the frame
    return ic


def gt_video():                                  # type ;: a strip of film
    ic = Icon(16)
    ic.fill(2, 0, 13, 15, K)
    for y in range(1, 16, 3):                                   # sprocket holes
        ic.px(3, y, WHT); ic.px(12, y, WHT)
    ic.fill(5, 1, 10, 6, BLU); ic.fill(5, 9, 10, 14, BLU)       # two frames
    ic.px(6, 2, CYA); ic.px(6, 10, CYA)
    return ic


def gt_binary():                                 # types 5, 9: a zipped package
    ic = Icon(16)
    ic.box(1, 4, 14, 14, OLI)                                   # the box
    ic.fill(1, 2, 14, 4, YEL); ic.frame(1, 2, 14, 4)            # the lid
    for y in range(3, 14):                                      # the zip
        ic.px(7, y, K if y % 2 else WHT); ic.px(8, y, WHT if y % 2 else K)
    ic.fill(6, 9, 9, 11, WHT); ic.frame(6, 9, 9, 11)            # the pull
    return ic


def gt_sound():                                  # type s: a loudspeaker
    ic = Icon(16)
    ic.box(1, 5, 4, 10, DG, hi=False)                           # the magnet
    ic.tri([(4, 7), (9, 2), (9, 13)], K)                        # the cone
    ic.tri([(5, 7), (8, 4), (8, 11)], DG)
    ic.line(11, 5, 11, 10, NAV); ic.px(12, 3, NAV); ic.px(12, 12, NAV)   # sound
    ic.line(13, 4, 13, 11, NAV); ic.px(14, 6, NAV); ic.px(14, 9, NAV)
    return ic


def gt_link():                                   # type h: a chain link
    ic = Icon(16)
    # two rounded links, each a 4-wide band outlined in black, crossing
    # on the diagonal; navy with a white glint (operator, 2026-11-11)
    def link(x0, y0, c):
        ic.fill(x0 + 1, y0, x0 + 6, y0 + 1, c)          # top band
        ic.fill(x0 + 1, y0 + 6, x0 + 6, y0 + 7, c)      # bottom band
        ic.fill(x0, y0 + 1, x0 + 1, y0 + 6, c)          # left band
        ic.fill(x0 + 6, y0 + 1, x0 + 7, y0 + 6, c)      # right band
        for x in range(x0 + 1, x0 + 7):                 # black outline
            ic.px(x, y0 - 1, K); ic.px(x, y0 + 8, K)
            ic.px(x, y0 + 2, K) if 1 < x - x0 < 6 else None
            ic.px(x, y0 + 5, K) if 1 < x - x0 < 6 else None
        for y in range(y0 + 1, y0 + 7):
            ic.px(x0 - 1, y, K); ic.px(x0 + 8, y, K)
            ic.px(x0 + 2, y, K) if 1 < y - y0 < 6 else None
            ic.px(x0 + 5, y, K) if 1 < y - y0 < 6 else None
        ic.px(x0, y0, K); ic.px(x0 + 7, y0, K); ic.px(x0, y0 + 7, K); ic.px(x0 + 7, y0 + 7, K)
        ic.px(x0 + 1, y0, WHT); ic.px(x0 + 2, y0, WHT); ic.px(x0, y0 + 1, WHT)
    link(1, 1, NAV)
    link(7, 7, BLU)
    # where they cross, the first link passes over the second
    ic.fill(7, 7, 8, 8, NAV); ic.px(6, 8, K); ic.px(8, 6, K)
    return ic


def gt_web():                                    # type h: a wire globe
    # 2026-11-25 (operator, "design A", locked): a plain wire globe in the
    # spirit of a modern Gopher browser's web-link glyph. ORIGINAL pixels:
    # a 13 px circle, white fill, 1 px navy outline; inside, navy 1 px
    # lines only: the centre meridian, a narrow upright ellipse (the
    # curved meridians, 6 px between its sides), the equator and one
    # parallel above and below it. No land, no arrow, no page, no shading.
    # Only Gopher type h uses it; the chain link (gt_link) stays the FTP
    # tab's symbolic-link icon.
    ic = Icon(16)
    g = ["....#####....",
         "..##.###.##..",
         ".#..#.#.#..#.",
         ".###########.",
         "#..#..#..#..#",
         "#..#..#..#..#",
         "#############",
         "#..#..#..#..#",
         "#..#..#..#..#",
         ".###########.",
         ".#..#.#.#..#.",
         "..##.###.##..",
         "....#####...."]
    inside = [(5, 9), (3, 11), (2, 12), (2, 12), (1, 13), (1, 13), (1, 13),
              (1, 13), (1, 13), (2, 12), (2, 12), (3, 11), (5, 9)]
    for r, (a, b) in enumerate(inside):                         # white fill
        ic.fill(a, r + 1, b, r + 1, WHT)
    for r, row in enumerate(g):
        for c, ch in enumerate(row):
            if ch == '#':
                ic.px(1 + c, 1 + r, NAV)
    return ic


def wais_run():                                  # 2026-11-30: the WAIS tab's RUN button
    # Navigator 2.1 (docs/2026-11-30_NAVIGATOR_21_WAIS_TAB.md s4.6): the
    # approved concept refshots/ref59, layout A2: ONE magnifier, the globe
    # seen THROUGH its lens. ORIGINAL 16-colour pixels at the native 32 x 32
    # icon size, ref59's composition: the lens fills most of the tile, a
    # double ring (black outside, gold, black inside) round the whole globe,
    # nothing of the globe outside it; the globe fills the lens: navy, green
    # land (a large mass upper left, a smaller one lower right), cyan centre
    # meridian, equator and meridian ellipse; a short brown handle off the
    # ring's lower right at 45 degrees, outlined in black.
    # Brown is not in the VGA set: it takes the magenta slot, which this
    # icon never uses (the Gopher+ badge's precedent, ref52), so the bitmap
    # stays 4 bpp.
    ic = Icon()
    pal = list(PAL)
    pal[FUC] = (0xA0, 0x52, 0x00)                    # the handle's brown
    ic.pal = pal
    BRN = FUC
    cx = cy = 12.0
    R_OUT, R_GOLD, R_GLOBE = 12.5, 11.5, 8.6

    def r2(x, y):
        return (x - cx) ** 2 + (y - cy) ** 2

    # the handle first, so the ring overlaps its root: 3 px wide, 45 degrees
    for i in range(10):
        x, y = 20 + i, 20 + i
        for dx, dy in ((0, 0), (1, 0), (0, 1), (1, 1), (-1, 1), (1, -1)):
            ic.px(x + dx, y + dy, BRN)
    for i in range(11):                               # its black outline
        ic.px(21 + i, 18 + i, K); ic.px(22 + i, 18 + i, K)
        ic.px(18 + i, 21 + i, K); ic.px(18 + i, 22 + i, K)
    ic.line(29, 31, 31, 29, K); ic.px(30, 31, K); ic.px(31, 30, K)

    # the lens: black outer ring, gold, black inner ring, then the globe
    for y in range(32):
        for x in range(32):
            d = r2(x, y)
            if d <= R_OUT ** 2:
                if d > R_GOLD ** 2:
                    ic.px(x, y, K)
                elif d > (R_GLOBE + 1.0) ** 2:
                    ic.px(x, y, YEL)
                elif d > R_GLOBE ** 2:
                    ic.px(x, y, K)
                else:
                    ic.px(x, y, NAV)
    # land, kept inside the globe
    land = ["...GGGG...",
            ".GGGGGGGG.",
            "GGGGGGGGG.",
            "GGGGGGGGG.",
            "GGGGGGGG..",
            ".GGGGGGG..",
            "..GGGGG...",
            "...GGGG...",
            "....GG...."]
    for r, row in enumerate(land):
        for c, ch in enumerate(row):
            if ch == 'G' and r2(3 + c, 4 + r) <= (R_GLOBE - 0.6) ** 2:
                ic.px(3 + c, 4 + r, GRN)
    land2 = [".GGGG.",
             "GGGGGG",
             "GGGGGG",
             ".GGGGG",
             "..GGG.",
             "...G.."]
    for r, row in enumerate(land2):
        for c, ch in enumerate(row):
            if ch == 'G' and r2(14 + c, 13 + r) <= (R_GLOBE - 0.6) ** 2:
                ic.px(14 + c, 13 + r, GRN)
    # cyan: the centre meridian, the equator and the meridian ellipse
    import math
    for t in range(720):
        a = math.radians(t / 2.0)
        x = int(round(cx + 4.4 * math.cos(a)))
        y = int(round(cy + 8.2 * math.sin(a)))
        if r2(x, y) <= R_GLOBE ** 2:
            ic.px(x, y, CYA)
    for i in range(32):
        if r2(12, i) <= R_GLOBE ** 2:
            ic.px(12, i, CYA)
        if r2(i, 12) <= R_GLOBE ** 2:
            ic.px(i, 12, CYA)
    # a white glint on the gold, upper left
    ic.px(4, 4, WHT); ic.px(5, 3, WHT); ic.px(3, 5, WHT); ic.px(6, 2, WHT); ic.px(2, 6, WHT)
    return ic


def gt_unknown():                                # anything else: a page with ?
    ic = gt_text()
    ic.fill(4, 5, 11, 13, WHT)
    q = ["0110", "1001", "0001", "0010", "0100", "0000", "0100"]
    for r, row in enumerate(q):
        for c, bit in enumerate(row):
            if bit == '1':
                ic.px(6 + c, 6 + r, RED)
    return ic


# ---------------------------------------------------------------------
# 2026-11-23 (Navigator 2.0, Part B): the Gopher+ column icons of
# refshots/ref52 (ref51's option C, extended): ORIGINAL art. A 16-colour
# button tile (the face, a dark gray shadow right and below), a white info
# card with three text lines, and at its lower right a small lamp badge
# (a #565656 border round a #060b07 panel) whose glyph tells the item's
# Gopher+ state, green #49ff78 except the moved/error one, amber #ffb000.
# The four exact colours take palette slots these icons never use (navy,
# purple, teal, olive), so each stays 4 bpp. The tile's face is the
# Windows gray #C0C0C0: gopher_module.c blits these opaque (BitBlt), not
# with the see-through gray of the type icons.
# ---------------------------------------------------------------------

def gp_base():
    ic = Icon(16)
    pal = list(PAL)
    pal[NAV] = (0x06, 0x0B, 0x07)                    # badge panel
    pal[PUR] = (0x56, 0x56, 0x56)                    # badge border
    pal[TEA] = (0x49, 0xFF, 0x78)                    # glyph green
    pal[OLI] = (0xFF, 0xB0, 0x00)                    # glyph amber
    ic.pal = pal
    ic.fill(0, 0, 14, 14, BG)                        # the tile's face
    ic.line(15, 1, 15, 15, DG); ic.line(1, 15, 15, 15, DG)    # its shadow
    ic.fill(1, 1, 9, 12, WHT); ic.frame(1, 1, 9, 12)          # the info card
    ic.line(3, 3, 7, 3, K); ic.line(3, 5, 7, 5, K); ic.line(3, 7, 4, 7, K)
    ic.fill(6, 6, 15, 15, NAV); ic.frame(6, 6, 15, 15, PUR)   # the badge, 10x10
    return ic


def gp_glyph(ic, rows, c, x0=8, y0=8):               # 6x6, 1px inside the panel
    for r, row in enumerate(rows):
        for k, bit in enumerate(row):
            if bit == '#':
                ic.px(x0 + k, y0 + r, c)


def gp_plus():                                   # 1: a Gopher+ item ('+')
    ic = gp_base()
    gp_glyph(ic, ["..##..", "..##..", "######", "######", "..##..", "..##.."], TEA)
    return ic


def gp_form():                                   # 2: a form item ('?', +ASK)
    ic = gp_base()
    gp_glyph(ic, [".####.", "##..##", "...##.", "..##..", "......", "..##.."], TEA)
    return ic


def gp_views():                                  # 3: several views (+VIEWS > 1)
    ic = gp_base()
    gp_glyph(ic, ["####..", "#..#..", "#.####", "###..#", "..#..#", "..####"], TEA)
    return ic


def gp_langs():                                  # 4: views in several languages
    ic = gp_base()
    gp_glyph(ic, [".####.", "#.##.#", "######", "#.##.#", ".####.", "......"], TEA)
    return ic


def gp_error():                                  # 5: moved or error (codes 1-3)
    ic = gp_base()
    gp_glyph(ic, ["..##..", "..##..", "..##..", "..##..", "......", "..##.."], OLI)
    return ic


GT_ICONS = [
    ("gt_menu", gt_menu), ("gt_text", gt_text), ("gt_search", gt_search),
    ("gt_telnet", gt_telnet), ("gt_image", gt_image), ("gt_video", gt_video),
    ("gt_binary", gt_binary), ("gt_sound", gt_sound), ("gt_unknown", gt_unknown),
    ("gt_link", gt_link), ("gt_web", gt_web),
    ("gp_plus", gp_plus), ("gp_form", gp_form), ("gp_views", gp_views),
    ("gp_langs", gp_langs), ("gp_error", gp_error),
    ("wais_run", wais_run),                      # 32 x 32 (2026-11-30)
]


def write_bmp(path, ic):
    n = ic.n
    rows = []
    for y in range(n - 1, -1, -1):
        r = ic.p[y]
        b = bytes((r[x] << 4) | r[x + 1] for x in range(0, n, 2))
        rows.append(b + b"\0" * ((4 - len(b) % 4) % 4))
    pixels = b"".join(rows)
    pal = b"".join(struct.pack("<BBBB", b, g, r, 0) for r, g, b in (ic.pal or PAL))
    off = 14 + 40 + len(pal)
    hdr = struct.pack("<2sIHHI", b"BM", off + len(pixels), 0, 0, off)
    info = struct.pack("<IiiHHIIiiII", 40, n, n, 1, 4, 0, len(pixels),
                       3780, 3780, 16, 16)
    with open(path, "wb") as f:
        f.write(hdr + info + pal + pixels)


def main():
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    out = os.path.join(root, "assets", "w31icons")
    os.makedirs(out, exist_ok=True)
    paths = []
    for name, fn in ICONS:
        p = os.path.join(out, name + ".bmp")
        write_bmp(p, fn())
        paths.append(p)
        print("  " + os.path.relpath(p, root))
    gpaths = []
    for name, fn in GT_ICONS:
        p = os.path.join(out, name + ".bmp")
        write_bmp(p, fn())
        gpaths.append(p)
        print("  " + os.path.relpath(p, root))
    if "--preview" in sys.argv:
        gprev = os.path.join(out, "gt_preview.png")
        subprocess.run(["magick", "montage"] + gpaths + [
            "-filter", "point", "-resize", "800%", "-tile", "10x1",
            "-geometry", "+8+8", "-background", "#FFFFFF", gprev], check=True)
        print("  " + os.path.relpath(gprev, root))
        prev = os.path.join(out, "preview.png")
        cmd = ["magick", "montage"] + paths + [
            "-filter", "point", "-resize", "800%", "-tile", "9x2",
            "-geometry", "+8+8", "-background", "#C0C0C0", prev]
        subprocess.run(cmd, check=True)
        print("  " + os.path.relpath(prev, root))


if __name__ == "__main__":
    main()
