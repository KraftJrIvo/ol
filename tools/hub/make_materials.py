"""Bake the concourse stonework and glazed station windows at their physical dimensions."""
from pathlib import Path
import argparse

import numpy as np
from PIL import Image, ImageDraw, ImageFont


OUTPUT = Path(__file__).resolve().parents[2] / "res" / "hub"
rng = np.random.default_rng(8402)


def concourse():
    # One texture covers the 42 m foundation. Inlaid metals share its surface
    # so the camera can see them at grazing angles without a second depth layer.
    size = 1344
    z, x = (np.indices((size, size), dtype=np.float32) + .5) / 32 - 21
    r = np.hypot(x, z)
    angle = np.arctan2(x, -z)
    row = np.floor(z / .75).astype(int)
    offset = x + .72 * (row % 2)
    column = np.floor(offset / 1.44).astype(int)
    tone = np.sin(row * 43 + column * 17) * 3.4 + np.cos(x * 2.2 + z * .6) * 1.7
    tone += rng.normal(0, 2.7, r.shape).astype(np.float32)
    # Narrow chalk joints between staggered limestone flags.
    joint = np.minimum(np.abs((z + .375) % .75 - .375),
                       np.abs((offset + .72) % 1.44 - .72))
    tone -= 23 * np.clip(1 - joint / .026, 0, 1)
    color = np.empty((*r.shape, 3), dtype=np.float32)
    color[:] = (191, 180, 155)
    color[(r > 9.3) & (r < 10.25)] = (128, 148, 142)
    color[(r > 14.85) | (r < 3.05)] = (148, 159, 149)
    color[r < 2.75] = (70, 101, 101)
    color[r < 2.40] = (196, 180, 146)
    # Alternating points in the compass rose have two stone facets each.
    spoke = np.rint(angle / (np.pi / 4)).astype(int)
    delta = angle - spoke * np.pi / 4
    tip = np.where(spoke % 2 == 0, 2.28, 1.62)
    inside = r * (np.cos(delta) / tip + np.abs(np.sin(delta)) / .34) < 1
    color[inside & (delta < 0)] = (79, 102, 103)
    color[inside & (delta >= 0)] = (169, 125, 75)
    metal = np.zeros(r.shape, dtype=bool)
    for radius in (.18, 2.41, 2.72, 3.03, 9.27, 10.27, 14.83):
        metal |= np.abs(r - radius) < .033
    metal |= (r > 2.47) & (r < 2.64) & (np.cos(angle * 48) > .84)
    color[metal] = (215, 173, 104)
    tone[metal] *= .45
    Image.fromarray(np.clip(color + tone[..., None], 0, 255).astype("uint8")).save(OUTPUT / "concourse.png")


def glazed_panel():
    # A 1.5 m x 3.3 m bay. The glass, sash and brick belong to one facade
    # surface, so their proportions and joints survive every viewing distance.
    w, h = 150, 330
    pixels = np.empty((h, w, 3))
    for y in range(h):
        row = y // 8
        for x in range(w):
            j = x + (row % 2) * 13
            variation = (np.sin(row * 44 + (j // 26) * 23) * 8 + rng.normal(0, 2))
            color = (178, 108, 78) if y % 8 and j % 26 else (188, 157, 128)
            pixels[y, x] = np.array(color) + variation
    image = Image.fromarray(pixels.clip(0, 255).astype("uint8"))
    d = ImageDraw.Draw(image)
    d.rectangle((0, 300, 149, 329), fill=(113, 110, 95))
    d.rectangle((0, 0, 149, 11), fill=(213, 190, 148))
    d.rectangle((9, 46, 140, 228), fill=(207, 181, 137))
    d.rectangle((13, 50, 136, 223), fill=(57, 74, 70))
    for row, (y0, y1) in enumerate(((55, 83), (89, 157), (163, 217))):
        for x0, x1 in ((18, 71), (78, 131)):
            for y in range(y0, y1 + 1):
                t = y / 220
                glass = (int(111 - 45*t), int(152 - 44*t), int(151 - 39*t))
                d.line((x0, y, x1, y), fill=glass)
            if row > 0:
                d.polygon(((x0, y0), (x0 + 24, y0), (x0 + 10, y1), (x0, y1)), fill=(114, 148, 142))
            d.line((x0, y1, x1, y1), fill=(138, 153, 129))
            d.line((x0, y0, x0, y1), fill=(131, 158, 143))
    d.rectangle((6, 228, 143, 233), fill=(224, 206, 171))
    d.rectangle((6, 234, 143, 239), fill=(146, 119, 88))
    d.rectangle((16, 252, 133, 283), outline=(193, 146, 107), width=2)
    image.save(OUTPUT / "station_window.png")


def signs(font_path):
    names = ("Structure-X", "Playground", "Hills", "Cave", "Flat 207", "Dream Hub",
             "The Well", "White Room", "Isle", "Hub", "OL", "Structure-X", "School")
    font = ImageFont.truetype(font_path, 49)
    for index, name in enumerate(names):
        image = Image.new("RGB", (512, 88), (33, 58, 60))
        d = ImageDraw.Draw(image)
        d.rectangle((3, 3, 508, 84), outline=(184, 154, 102), width=2)
        for x in (14, 497):
            d.ellipse((x-2, 41, x+2, 45), fill=(193, 172, 126))
        text = name.upper()
        gap = 4
        width = sum(font.getlength(c) for c in text) + gap * (len(text)-1)
        x = (512-width)/2
        for c in text:
            d.text((x, 60), c, fill=(246, 231, 198), font=font, anchor="ls")
            x += font.getlength(c) + gap
        image.save(OUTPUT / f"sign_{index}.png")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--font", default="DejaVuSans.ttf", help="path to DejaVu Sans")
    args = parser.parse_args()
    OUTPUT.mkdir(exist_ok=True)
    concourse()
    glazed_panel()
    signs(args.font)
