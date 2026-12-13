"""Bake the concourse stonework and glazed station windows at their physical dimensions."""
from pathlib import Path
import argparse
import shlex

import numpy as np
from PIL import Image, ImageDraw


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
    # Brass-edged stone strips point at the actual gateways. Read the direction
    # and enamel from the same route records as the station builder.
    for line in (OUTPUT / "arrivals.olscene").read_text().splitlines():
        route = shlex.split(line, comments=True)
        if not route:
            continue
        bearing = np.deg2rad(float(route[3]))
        along = x * np.sin(bearing) - z * np.cos(bearing)
        across = np.abs(x * np.cos(bearing) + z * np.sin(bearing))
        span = (along > 3.03) & (along < 13.64)
        enamel = np.array(route[5:8], dtype=np.float32)
        color[span & (across < .106)] = enamel * .69
        metal |= span & (np.abs(across - .125) < .027)
        # The small diamonds remain legible where the paths cross the ring.
        diamond = across + np.abs(along - 9.77)
        color[diamond < .34] = enamel * .64
        metal |= (diamond < .13) | (np.abs(diamond - .35) < .046)
    for radius in (.18, 2.41, 2.72, 3.03, 9.27, 10.27, 14.83):
        metal |= np.abs(r - radius) < .033
    metal |= (r > 2.47) & (r < 2.64) & (np.cos(angle * 48) > .84)
    color[metal] = (215, 173, 104)
    tone[metal] *= .45
    material=Image.fromarray(np.clip(color + tone[..., None], 0, 255).astype("uint8"))
    material.resize((42*16,42*16),Image.Resampling.BOX).save(OUTPUT / "concourse.png")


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
    image.resize((24,53),Image.Resampling.LANCZOS).save(OUTPUT / "station_window.png")


def signs():
    names = ("Structure-X", "Playground", "Hills", "Cave", "Flat 207", "Dream Hub",
             "The Well", "White Room", "Isle", "Hub", "OL", "Structure-X", "School")
    # The smallest fitted return plates are less than a metre wide. Give
    # their text a single compact bitmap alphabet, with one cell per stroke.
    glyphs={
        "A":"25755", "B":"65656", "C":"34443", "D":"65556", "E":"74647",
        "F":"74644", "G":"34553", "H":"55755", "I":"72227", "L":"44447",
        "M":"57755", "N":"57775", "O":"25552", "P":"65644", "R":"65765",
        "S":"34616", "T":"72222", "U":"55557", "V":"55552", "W":"55775",
        "X":"55255", "Y":"55222", "0":"75557", "2":"71247", "7":"71122",
        "-":"00700"," ":"00000"
    }
    for index, name in enumerate(names):
        image = Image.new("RGB", (48,9), (33,58,60))
        d = ImageDraw.Draw(image)
        d.rectangle((0,0,47,8),outline=(147,133,95))
        text = name.upper()
        x = (48-(4*len(text)-1))//2
        for c in text:
            for y,row in enumerate(glyphs[c]):
                for col in range(3):
                    if int(row) & (4>>col):
                        d.point((x+col,y+2),fill=(246,231,198))
            x+=4
        image.save(OUTPUT / f"sign_{index}.png")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--font", help=argparse.SUPPRESS)  # Older bake scripts pass this option.
    parser.parse_args()
    OUTPUT.mkdir(exist_ok=True)
    concourse()
    glazed_panel()
    signs()
