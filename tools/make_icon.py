#!/usr/bin/env python3
"""Draws the Guitarrero app icon (assets/icon/icon.png, 1024x1024). Requires Pillow and numpy."""
import math
import pathlib

import numpy as np
from PIL import Image, ImageChops, ImageDraw, ImageFilter

SIZE = 1024
SS = 3  # supersampling factor
S = SIZE * SS


def gradient(top, bottom):
    t = np.linspace(0.0, 1.0, S)[:, None, None]
    rows = (1.0 - t) * np.array(top, dtype=float) + t * np.array(bottom, dtype=float)
    return Image.fromarray(np.broadcast_to(rows, (S, S, 3)).astype(np.uint8), "RGB")


def background():
    img = gradient((30, 22, 44), (8, 7, 14))
    # Soft vignette light behind the mark
    glow = Image.new("L", (S, S), 0)
    ImageDraw.Draw(glow).ellipse((S * 0.12, S * 0.10, S * 0.88, S * 0.86), fill=70)
    glow = glow.filter(ImageFilter.GaussianBlur(S * 0.14))
    return Image.composite(Image.new("RGB", (S, S), (110, 50, 120)), img, glow)


def letter_mask():
    """A bold geometric G: a ring open at the upper right, with a bar coming in from its right side."""
    mask = Image.new("L", (S, S), 0)
    d = ImageDraw.Draw(mask)
    cx, cy = S * 0.5, S * 0.5
    outer, stroke = S * 0.31, S * 0.10
    inner = outer - stroke
    d.ellipse((cx - outer, cy - outer, cx + outer, cy + outer), fill=255)
    d.ellipse((cx - inner, cy - inner, cx + inner, cy + inner), fill=0)
    # Open the ring between one and three o'clock, cut flat at the bar's top edge
    d.pieslice((cx - outer * 1.2, cy - outer * 1.2, cx + outer * 1.2, cy + outer * 1.2), -52, 0, fill=0)
    # The bar, kept inside the ring's outline
    bar_left, bar_height = cx + S * 0.075, stroke * 0.8
    bar = Image.new("L", (S, S), 0)
    ImageDraw.Draw(bar).rectangle((bar_left, cy, cx + outer, cy + bar_height), fill=255)
    disc = Image.new("L", (S, S), 0)
    ImageDraw.Draw(disc).ellipse((cx - outer, cy - outer, cx + outer, cy + outer), fill=255)
    mask = ImageChops.lighter(mask, ImageChops.multiply(bar, disc))
    return mask, (cx - inner, cy - inner, bar_left, cy + inner), cy + bar_height / 2


def wave_mask(inner, mid):
    """A sine wave driven into clipping, left to right, running into the bar of the G."""
    mask = Image.new("L", (S, S), 0)
    d = ImageDraw.Draw(mask)
    l, t, r, b = inner
    x0, x1 = l + S * 0.05, r - S * 0.035
    amp = S * 0.09
    radius = S * 0.014
    steps = 4000
    for i in range(steps + 1):
        u = i / steps
        drive = 1.0 + 11.0 * u ** 1.8
        y = math.tanh(drive * math.sin(2 * math.pi * 1.75 * u)) / math.tanh(drive)
        envelope = 0.5 + 0.5 * u
        x, yy = x0 + (x1 - x0) * u, mid - amp * envelope * y
        d.ellipse((x - radius, yy - radius, x + radius, yy + radius), fill=255)
    return mask


def main():
    img = background()
    letter, inner, mid = letter_mask()
    wave = wave_mask(inner, mid)

    hot = gradient((255, 196, 64), (255, 44, 110))      # amber to magenta
    cool = gradient((255, 244, 214), (255, 170, 190))   # the wave: almost white

    # Glow underneath
    both = ImageChops.lighter(letter, wave)
    for radius, strength in ((S * 0.045, 0.55), (S * 0.015, 0.6)):
        blurred = both.filter(ImageFilter.GaussianBlur(radius)).point(lambda v: int(v * strength))
        img = Image.composite(Image.new("RGB", (S, S), (255, 70, 90)), img, blurred)

    img = Image.composite(hot, img, letter)
    img = Image.composite(cool, img, wave)

    out = pathlib.Path(__file__).resolve().parent.parent / "assets" / "icon" / "icon.png"
    out.parent.mkdir(parents=True, exist_ok=True)
    img.resize((SIZE, SIZE), Image.LANCZOS).save(out)
    print("wrote", out)


if __name__ == "__main__":
    main()
