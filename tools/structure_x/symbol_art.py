"""Prepare the source cursor, board, and word art for the native renderer."""
from pathlib import Path
import shutil
import sys
from PIL import Image, ImageDraw, ImageFont
source, out = map(Path,sys.argv[1:])
for name in ("crosshair", "hand", "hand_grab", "hand_point", "hand_press"):
    shutil.copyfile(source/f"gui/{name}.png",out/f"cursor_{name}.png")
font=ImageFont.truetype(str(source/"font/times.ttf"),96)
for i,word in enumerate(("One","+","Two","=","Three")):
    width=round(font.getlength(word))
    image=Image.new("RGBA",(width,106),(0,0,0,0))
    ImageDraw.Draw(image).text((width*.5,53),word,font=font,fill="white",anchor="mm")
    image.resize((96,96),Image.Resampling.LANCZOS).save(out/f"symbol{i}.png",optimize=True)
for i,name in enumerate(("plus","minus"),5):
    image=Image.open(source/f"sym/img/{name}.png").convert("RGBA")
    image.thumbnail((96,96),Image.Resampling.LANCZOS)
    image.resize((96,96),Image.Resampling.LANCZOS).save(out/f"symbol{i}.png",optimize=True)

# One light/dark pair fits the small physical pieces at the room's density.
# Average each original check before taking a pair to avoid grey mip aliasing.
image=Image.open(source/"lvl/liminal0/checker.jpg").convert("L")
pair=image.resize((8,8),Image.Resampling.BOX).crop((0,0,2,2))
pair.point(lambda x: min(255, 105 + x * .77)).convert("RGB").save(out/"symbol7.png",optimize=True)

for i,name in enumerate(("arrow","darrow"),8):
    image=Image.open(source/f"sym/img/{name}.png").convert("RGBA")
    image.resize((96,96),Image.Resampling.LANCZOS).save(out/f"symbol{i}.png",optimize=True)
