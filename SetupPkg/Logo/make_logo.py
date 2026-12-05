#!/usr/bin/env python3
"""Render NutriaBoot.svg into the boot logo bitmap NutriaBoot.bmp.

The mark is cropped to its outline, set on black (the boot screen) and
scaled to HEIGHT pixels. Needs cairosvg and Pillow:
    pip install cairosvg pillow
    python3 make_logo.py
"""
import io
import sys
from pathlib import Path

import cairosvg
from PIL import Image

HEIGHT = 120
HERE = Path(__file__).resolve().parent


def main():
    png = cairosvg.svg2png(url=str(HERE / "NutriaBoot.svg"), output_width=2508, output_height=2508)
    im = Image.open(io.BytesIO(png)).convert("RGBA")
    im = im.crop(im.getchannel("A").getbbox())
    width = round(im.width * HEIGHT / im.height)
    im = im.resize((width, HEIGHT), Image.LANCZOS)
    out = Image.new("RGB", im.size, (0, 0, 0))
    out.paste(im, mask=im.getchannel("A"))
    out.save(HERE / "NutriaBoot.bmp")
    print("NutriaBoot.bmp %dx%d" % out.size, file=sys.stderr)


if __name__ == "__main__":
    main()
