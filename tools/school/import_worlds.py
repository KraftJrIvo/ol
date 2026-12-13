"""Bake School's original TLW terrain and artwork into OL's walkable 3D rooms.

Run with Python 3 and Pillow, e.g. python tools/school/import_worlds.py ../school/assets/worlds.
The original world directory is only read. Baked outputs are embedded at build time.
"""
import argparse
import math
import io
import re
import struct
import xml.etree.ElementTree as ET
from collections import defaultdict
from pathlib import Path
from statistics import median
from PIL import Image, ImageOps

OUTPUT = Path(__file__).resolve().parents[2] / "res" / "school"
AREAS = ("ultimatetest1", "hub", "again", "yn", "isle")
TILE = 1.6
WALL_HEIGHT = 2.65
DOOR_HEIGHT = 2.24
FLAT_DOOR_WIDTH = 1.32
# Room and object IDs from the TLW scripts. The tile offset towards the wall
# is independent of the direction the player faces when they emerge.
DOORS = {
    ("ultimatetest1", "corridor2", 1): (-.5, 1, FLAT_DOOR_WIDTH),
    ("ultimatetest1", "corridor2", 3): (-.5, 1, FLAT_DOOR_WIDTH),
    ("ultimatetest1", "toilet", 2): (.5, -1, FLAT_DOOR_WIDTH),
    ("ultimatetest1", "bathroom", 4): (.5, -1, FLAT_DOOR_WIDTH),
    ("hub", "room", 0): (.5, 1, 1.35),
}
PIXELS_PER_METRE = 16
# These are individual original RGBA sprites. Stable IDs keep saved sprite paint
# meaningful and let the renderer project cutouts through portals.
BILLBOARDS = (
    "mushroom", "mushroom_b", "mushroom_c", "green", "green_a", "green_small",
    "flower1", "flower2", "rock_big", "rock_small", "blue", "yellow", "clothes",
    "rod", "wooden_chair", "orange_chair", "sacs", "colabox", "slime_idle", "anim/candle",
    "ink_arch", "ink_cactus", "ink_tuft", "ink_grass", "cola_bottles",
    "fence_panel", "fence_gate",
)
FIRST_BILLBOARD = 400

EMPTY = 65535


def read_world(folder):
    data = iter((folder / "world1.tlw").read_bytes())

    def string():
        return bytes(next(data) for _ in range(next(data))).decode("utf8")

    palette = []
    for _ in range(next(data)):
        name = string().replace("\\", "/")
        dims = re.search(r"(\d+)[xX](\d+)", name) if "tileset" in name else None
        cols, rows = map(int, dims.groups()) if dims else (1, 1)
        for frame in range(cols * rows):
            palette.append((name, frame, cols, rows))
    name = string()
    platform, _, _, tw, th, rw, rh = (next(data) for _ in range(7))
    assert not platform
    rooms = {}
    for width in data:
        height, gx, gy, level = (next(data) for _ in range(4))
        room_name, ambient = string(), string()
        count = width * height
        layers = [struct.unpack(">" + "H" * count, bytes(next(data) for _ in range(2 * count))) for _ in range(3)]
        logic = list(struct.iter_unpack("6b", bytes(next(data) for _ in range(6 * count))))
        if gx != 246:  # Discard editor tombstones. Last duplicate wins, as in School's loader.
            rooms[gx, gy, level] = dict(name=room_name, width=width, height=height, x=gx * rw,
                z=-(gy + math.ceil(height / rh)) * rh, level=level, floor=layers[0],
                wall=layers[1], prop=layers[2], logic=logic)
    return palette, list(rooms.values()), tw, th


def rectangles(tiles):
    """Partition an occupied tile mask into rectangles without joining across holes."""
    tiles = set(tiles)
    while tiles:
        x, z = min(tiles, key=lambda p: (p[1], p[0]))
        w = 1
        while (x + w, z) in tiles:
            w += 1
        h = 1
        while all((a, z + h) in tiles for a in range(x, x + w)):
            h += 1
        yield x, z, w, h
        tiles.difference_update((a, b) for b in range(z, z + h) for a in range(x, x + w))


class Art:
    def __init__(self, folder, palette):
        self.folder, self.palette = folder, palette
        self.sheets, self.images = {}, {}
        self.animation_frames = {}
        for path in (folder/"objects").glob("*.xml"):
            for state in ET.parse(path).iter("state"):
                if state.get("texType")=="anim":
                    self.animation_frames["anim/"+state.get("tex")]=int(state.get("framesCount","1"))

    def tile(self, room, layer, x, z):
        index = room[layer][z * room["width"] + x]
        if index >= len(self.palette):
            return None
        name, frame, cols, rows = self.palette[index]
        if name not in self.sheets:
            file = self.folder / (name + ".png")
            self.sheets[name] = Image.open(file).convert("RGBA") if name and file.is_file() else None
        sheet = self.sheets[name]
        if sheet is None:
            return None
        flip = False
        if name.startswith("tiles/") and "tileset" not in name:
            cols, rows = 3, 4
            neighbors = ((x, z-1), (x, z+1), (x-1, z), (x+1, z))
            mask = sum(1 << i for i, (a, b) in enumerate(neighbors) if
                a < 0 or a >= room["width"] or b < 0 or b >= room["height"] or room[layer][b*room["width"] + a] == index)
            frame = (0,5,2,6,1,4,3,9,1,4,3,9,7,8,10,11)[mask]
            flip = mask in (4, 5, 6, 7)
        if name.startswith("anim/"):
            cols = self.animation_frames.get(name,1)
        key = (name, frame, flip)
        if key not in self.images:
            w, h = sheet.width // cols, sheet.height // rows
            a, b = frame % cols * w, frame // cols * h
            im = sheet.crop((a, b, a+w, b+h))
            self.images[key] = ImageOps.mirror(im) if flip else im
        return key

    def color(self, rgb):
        key = tuple(rgb)
        if key not in self.images:
            self.images[key] = Image.new("RGBA", (4, 4), (*key, 255))
        return key

    def pack(self, used, output):
        # Exact texel gutters protect the atlas gutters under bilinear minification.
        pad = 4
        size = 256
        images = sorted(used, key=lambda k: (-self.images[k].height, str(k)))
        while True:
            x = y = row = 0
            locations = {}
            for k in images:
                w, h = self.images[k].size
                if w + 2*pad > size:
                    break
                if x + w + 2*pad > size:
                    x, y, row = 0, y + row, 0
                if y + h + 2*pad > size:
                    break
                locations[k] = (x+pad, y+pad, w, h)
                x += w + 2*pad
                row = max(row, h + 2*pad)
            if len(locations) == len(images):
                break
            size *= 2
        atlas = Image.new("RGB", (size, size))
        for k, (x,y,w,h) in locations.items():
            im = self.images[k].convert("RGB")
            atlas.paste(im, (x,y))
            for edge, dest, src in [
                ((pad,h),(x-pad,y),(0,0,1,h)), ((pad,h),(x+w,y),(w-1,0,w,h)),
                ((w,pad),(x,y-pad),(0,0,w,1)), ((w,pad),(x,y+h),(0,h-1,w,h))]:
                atlas.paste(im.crop(src).resize(edge),dest)
            for dx in (0,w-1):
                for dy in (0,h-1):
                    lx, ly = (x-pad if dx==0 else x+w), (y-pad if dy==0 else y+h)
                    atlas.paste(im.getpixel((dx,dy)), (lx,ly,lx+pad,ly+pad))
        atlas.save(output, optimize=True)
        return locations, size


class Scene:
    def __init__(self, art, spawn, sprite_images):
        self.art = art
        self.spawn = spawn
        self.groups = defaultdict(list)
        self.boxes, self.portals, self.sprites, self.lights = [], [], [], []
        self.sprite_images = sprite_images
        self.light_fixture = False

    def quad(self, vertices, art, uv=((0,1),(0,0),(1,0),(1,1))):
        # A quad can cover just a subrectangle of a room-wide floor chart.
        # Size the complete chart from its UV-to-metre derivative so adjacent
        # quads still sample one shared atlas rectangle and its padded edges.
        if not all(isinstance(component,int) for component in art):
            du = (uv[1][0]-uv[0][0],uv[3][0]-uv[0][0])
            dv = (uv[1][1]-uv[0][1],uv[3][1]-uv[0][1])
            det = du[0]*dv[1]-du[1]*dv[0]
            if abs(det)>1e-9:
                a = [p-q for p,q in zip(vertices[1],vertices[0])]
                b = [p-q for p,q in zip(vertices[3],vertices[0])]
                width = math.hypot(*[(x*dv[1]-y*dv[0])/det for x,y in zip(a,b)])
                height = math.hypot(*[(y*du[0]-x*du[1])/det for x,y in zip(a,b)])
                size = tuple(max(1,round(m*PIXELS_PER_METRE)) for m in (width,height))
                key = ("physical",art,size)
                if key not in self.art.images:
                    self.art.images[key]=self.art.images[art].resize(size,Image.Resampling.LANCZOS)
                art=key
        center = [sum(p[i] for p in vertices)/4 for i in range(3)]
        chunk = tuple(math.floor(v / 12) for v in center)
        self.groups[(self.room, chunk, self.light_fixture)].append((vertices,art,uv))

    def top(self,x,z,w,d,y,art,uv=(0,0,1,1)):
        a,b,c,e = uv
        self.quad(((x,y,z),(x,y,z+d),(x+w,y,z+d),(x+w,y,z)),art,((a,b),(a,e),(c,e),(c,b)))

    def side(self,a,b,y,h,art):
        self.quad(((a[0],y,a[1]),(a[0],y+h,a[1]),(b[0],y+h,b[1]),(b[0],y,b[1])),art)

    def ceiling(self,x,z,w,d,height,art):
        self.quad(((x,height,z),(x+w,height,z),(x+w,height,z+d),(x,height,z+d)),art)

    def billboard(self,name,key,x,z,y,tw,orientation=0):
        image=self.art.images[key]
        texture=FIRST_BILLBOARD+BILLBOARDS.index(name)
        scale=TILE/tw
        size=tuple(max(1,round(n*scale*PIXELS_PER_METRE)) for n in image.size)
        if name=="cola_bottles" and tw==64:
            texture=FIRST_BILLBOARD+len(BILLBOARDS)
        material=image.resize(size,Image.Resampling.LANCZOS)
        existing=self.sprite_images.setdefault(texture,material)
        assert existing.size==material.size and existing.tobytes()==material.tobytes(), name
        self.sprites.append((texture,image.width,image.height,x,y+image.height*scale/2,z,scale,orientation))

    def collider(self,x,z,w,d,y,h):
        self.boxes.append((x+w/2,y+h/2,z+d/2,w/2,h/2,d/2))

    def solid(self,x,z,w,d,y,h,top,side,front=None,collision=True,facing="south"):
        self.top(x,z,w,d,y+h,top)
        self.side((x,z),(x+w,z),y,h,front if front and facing=="north" else side)
        self.side((x+w,z),(x+w,z+d),y,h,side)
        # The artwork faces south. Reverse U with the points so it reads as authored.
        self.quad(((x,y,z+d),(x+w,y,z+d),(x+w,y+h,z+d),(x,y+h,z+d)),
            front if front and facing=="south" else side, ((0,1),(1,1),(1,0),(0,0)))
        self.side((x,z+d),(x,z),y,h,front if front and facing=="west" else side)
        if collision:
            self.collider(x,z,w,d,y,h)

    def casing(self,x,z,y,width,height,trim=False):
        # The inside of the moulding follows the portal opening exactly.
        wood = self.art.color((162,111,67) if trim else (92,61,47))
        t,depth = (.04,.19) if trim else (.10,.14)
        inset = .10 if trim else 0
        half = width/2 + inset
        for side in (-half-t,half):
            self.solid(x+side,z-depth/2,t,depth,y,height+inset,wood,wood,collision=False)
        self.solid(x-half-t,z-depth/2,width+2*(inset+t),depth,
                   y+height+inset,t,wood,wood,collision=False)

    def portal(self,a,normal_a,b,normal_b,width,height=DOOR_HEIGHT,cuts=(0,0),periodic=False):
        self.portals.append((*a,*normal_a,*b,*normal_b,width,height,*cuts,periodic))

    def write(self, folder):
        groups = [(key[-1],v[i:i+24]) for key,v in self.groups.items() for i in range(0,len(v),24)]
        used = {art for _,group in groups for _,art,_ in group}
        regions, size = self.art.pack(used, folder.with_suffix(".png"))
        assert len(groups) <= 256 and len(self.boxes) <= 1024, (len(groups),len(self.boxes))
        with folder.with_suffix(".olmap").open("wb") as f:
            has_periods = any(p[-1] for p in self.portals)
            has_cuts = any(p[-3] or p[-2] for p in self.portals)
            f.write(b"OLSC4" if has_periods else b"OLSC3" if has_cuts else b"OLSC2")
            f.write(struct.pack("<5H",len(groups),len(self.boxes),len(self.portals),len(self.sprites),len(self.lights)))
            for lamp,group in groups:
                f.write(struct.pack("BB",len(group),lamp))
                for vertices, key, uvs in group:
                    x,y,w,h = regions[key]
                    for v,(u,t) in zip(vertices,uvs):
                        # Both sides of each chart have replicated edge pixels.
                        f.write(struct.pack("<3f2H",*v,round((x+u*w)/size*65535),
                            round((y+t*h)/size*65535)))
            for box in self.boxes:
                f.write(struct.pack("<6f",*box))
            for portal in self.portals:
                if has_periods:
                    f.write(struct.pack("<14fB",*portal))
                else:
                    f.write(struct.pack("<14f",*portal[:14]) if has_cuts else struct.pack("<12f",*portal[:12]))
            for sprite in self.sprites:
                f.write(struct.pack("<3H4fB",*sprite))
            for position in self.lights:
                f.write(struct.pack("<3f",*position))
        print(folder.name, "billboards",len(self.sprites),"mesh batches",len(groups),"quads",sum(len(v) for _,v in groups),"colliders",len(self.boxes),"paired portals",len(self.portals),"atlas",size)

def opaque_art(art, key):
    """Use a solid backing on upright furniture. Its outline is built as geometry."""
    out = ("backed", key)
    if out not in art.images:
        im = art.images[key]
        pixels = [p for p in im.getdata() if p[3] >= 180]
        color = tuple(int(median(c)) for c in zip(*pixels)) if pixels else (100,100,100,255)
        backing = Image.new("RGBA",im.size,color)
        backing.alpha_composite(im)
        art.images[out] = backing
    return out


def image_region(art,key,label,box):
    region=(label,key)
    if region not in art.images:
        art.images[region]=art.images[key].crop(box)
    return region


def interior_wall(art,key,default):
    # The editor's top-down autotiles show only the edge facing the 2D camera.
    # Its straight front frame contains the wallpaper and skirting for every 3D face.
    if not key or not key[0].startswith("tiles/wall_"):
        return default
    name=key[0]
    result=("wall elevation",name)
    if result not in art.images:
        sheet=art.sheets[name]
        w,h=sheet.width//3,sheet.height//4
        art.images[result]=sheet.crop((0,h//4,w,h))
    return result


def isle_house(s, name, face, x, z, y, tw, size):
    # The 2D drawings combine a view of the roof and the elevation below it.
    # Keep the painted door and cracks on the front. Build the two roof
    # slopes with outward normals so the sky cannot show through the eaves.
    art=s.art
    width,height=size
    cut=105 if name=="home0" else 65
    w,d,h=width*TILE/tw,cut*TILE/tw*1.5,(height-cut)*TILE/tw*.56
    roof=image_region(art,face,"roof",(7,2,width-7,cut))
    facade=image_region(art,face,"facade",(5,cut,width-5,height-2))
    side=image_region(art,face,"side",(9,cut+4,max(15,width//4),height-9))
    s.solid(x-w/2,z-d,w,d,y,h,roof,side,facade)
    timber=art.color((89,53,33))
    clay=art.color((157,70,40))
    left,right=x-w/2-.24,x+w/2+.24
    front,back=z+.32,z-d-.32
    mid=(front+back)*.5
    eave=y+h+.15
    crest=eave+(.84 if name=="home0" else 1.08)
    s.solid(left,back,right-left,front-back,y+h,.15,timber,timber,collision=False)
    s.ceiling(left,back,right-left,front-back,y+h,timber)
    s.quad(((left,eave,front),(right,eave,front),(right,crest,mid),(left,crest,mid)),
           roof,((0,1),(1,1),(1,0),(0,0)))
    s.quad(((right,eave,back),(left,eave,back),(left,crest,mid),(right,crest,mid)),
           roof,((0,1),(1,1),(1,0),(0,0)))
    for edge,a,b in ((left,back,front),(right,front,back)):
        s.quad(((edge,eave,mid),(edge,eave,b),(edge,crest,mid),(edge,eave,a)),clay)
    # Blue panes, red tile and wood follow the cottage in the Isle backdrop.
    # Bake the narrow backing, muntins and glints at the same density as OL
    # paint. One chart per bay keeps their detail out of the lighting pass.
    pane=("isle window",)
    if pane not in art.images:
        im=Image.new("RGBA",(19,17),(72,42,30,255))
        for i in (2,10):
            for j in (2,9):
                im.paste((101,157,170,255),(i,j,i+7,j+6))
                im.paste((147,197,191,255),(i,j+3,i+7,j+6))
                im.paste((215,226,188,255),(i+1,j+1,i+2,j+4))
        art.images[pane]=im
    for sign in (-1,1):
        cx=x+sign*w*.32
        sill=y+1.04
        s.solid(cx-.594,z,1.188,.08,sill,1.0625,timber,timber,pane,collision=False)
        s.solid(cx-.71,z,1.42,.22,sill-.12,.12,clay,clay,collision=False)
        s.ceiling(cx-.71,z,1.42,.22,sill-.12,timber)
    # The sprite's black opening has no interior on this map. Inset a pair
    # of closed shutters behind the posts so it reads as a solid frontage.
    shutters=("isle shutters",)
    if shutters not in art.images:
        im=Image.new("RGBA",(25,35),(49,28,23,255))
        for i in range(6):
            u=1+i*4
            im.paste((111+7*(i%3),59+4*(i%3),34,255),(u,1,u+3,34))
            im.paste((158,90,48,255),(u,1,u+1,34))
        for u in (1,13):
            for v in (5,27):
                im.paste((67,37,26,255),(u,v,u+11,v+3))
                im.paste((165,100,58,255),(u,v,u+11,v+1))
                for i in (1,9): im.putpixel((u+i,v+1),(202,152,77,255))
        for u in (9,14):
            im.paste((195,128,55,255),(u,17,u+2,20))
            im.putpixel((u,17),(238,201,125,255))
        art.images[shutters]=im
    s.solid(x-.77,z,1.54,.06,y,2.16,timber,timber,shutters,collision=False)
    for sign in (-1,1):
        s.solid(x+sign*.84-.07,z,.14,.18,y,2.16,timber,timber,collision=False)
    s.solid(x-1.11,z,2.22,.67,y+2.16,.16,clay,clay,collision=False)
    s.ceiling(x-1.11,z,2.22,.67,y+2.16,timber)


def add_prop(s, name, key, x, z, y, tw, footprint):
    # Widths are derived from the original sprite in tile units. Furniture,
    # buildings and plants receive their own volume and material-facing side.
    art = s.art
    image = art.images[key]
    width = min(12.0, max(.22, image.width / tw * TILE))
    height = min(5, max(.2, image.height / tw * TILE))
    if name=="colabox":
        # The lower half of the original is a blue case. Place its drawn bottle
        # rows inside a box so they read as bottles when approached from the side.
        bottles=image_region(art,key,"cola bottles",(0,0,image.width,43))
        drawn_tw=tw*2
        w=image.width*TILE/drawn_tw
        d=1.85
        case=image_region(art,key,"cola case",(4,45,image.width-4,image.height-1))
        s.solid(x-w/2,z-d,w,d,y,1.05,art.color((12,14,89)),case)
        for row in range(3):
            s.billboard("cola_bottles",bottles,x,z-.36-.58*row,y+1.01,drawn_tw,1)
        return
    if name in ("wooden_chair", "orange_chair", "yellow", "clothes", "rod", "sacs"):
        # A top-down cell includes both the footprint and the full upright
        # silhouette. Fit that silhouette below the ceiling at human scale.
        limits = {"wooden_chair": 1.05, "orange_chair": 1.26, "yellow": 1.05,
                  "clothes": 2.30, "rod": 2.30, "sacs": 1.38}
        mounted = name in ("clothes", "rod")
        if mounted:
            # These two drawings hang on the side wall of their source cell.
            # Keep the plane a small distance off the wallpaper at any yaw.
            x += (1 if name=="clothes" else -1) * (TILE/2-.018)
        s.billboard(name,key,x,z,y,max(tw,image.height*TILE/limits[name]),2 if mounted else 0)
        return
    if name in BILLBOARDS:
        s.billboard(name,key,x,z,y,tw)
        return
    face = opaque_art(art, key)
    wood = art.color((117,83,60))
    dark = art.color((70,65,62))
    if name in ("well", "well2"):
        if footprint:
            left, back, w, d = footprint
            x, z = left+w/2, back+d/2
        stone=image_region(art,face,"well masonry",(12,32,50,47))
        rim=image_region(art,face,"well rim",(16,4,30,10))
        inner=art.color((51,64,65))
        for i in range(12):
            a, b = i * math.tau / 12, (i+1) * math.tau / 12
            def point(t, r):
                return x+math.cos(t)*r, z+math.sin(t)*r
            v, w = point(a, 1.34), point(b, 1.34)
            u, t = point(a,.89),point(b,.89)
            s.side(v,w,y,.9,stone)
            s.side(t,u,y,.9,inner)
            s.quad(((u[0],y+.9,u[1]),(t[0],y+.9,t[1]),(w[0],y+.9,w[1]),(v[0],y+.9,v[1])),rim)
        s.top(x-.88,z-.88,1.76,1.76,y+.07,inner)
        # Three strips approximate the round masonry without a square ledge
        # poking out of it or leaving the player inside a non-walkable rim.
        for dz, w, d in ((0, 2.60, 1.20), (-.92, 1.88, .64), (.92, 1.88, .64)):
            s.collider(x-w/2,z+dz-d/2,w,d,y,.90)
    elif "bed" in name:
        w,d=1.76,2.18
        if footprint:
            left, back, _, depth = footprint
            x,z=left+.12+w/2,back+(depth+d)/2
        cloth=image_region(art,face,"quilt",(2,4,image.width-3,image.height-12))
        s.solid(x-w/2,z-d,w,d,y,.27,wood,wood)
        s.solid(x-w/2,z-d,w,d,y+.27,.23,cloth,art.color((164,137,122)))
        s.solid(x-w/2-.04,z-d-.07,w+.08,.10,y,.71,wood,wood)
    elif name=="bookshelf":
        # The source is drawn from above. Only the small elevation at the
        # top of the sprite contains books. Repeat the shelves down the case.
        shelves = ("bookcase",key)
        row = art.images[face].crop((6,10,30,45))
        art.images[shelves] = Image.new("RGBA",(row.width,row.height*2))
        for i in range(2):
            art.images[shelves].paste(row,(0,i*row.height))
        if footprint:
            left, back, w, d = footprint
            x, z = left+w-.44,back+d/2
        s.solid(x,z-.62,.39,1.24,y,1.93,wood,wood,shelves,facing="west")
        s.solid(x-.025,z-.65,.44,1.30,y+1.93,.07,dark,dark,collision=False)
    elif name in ("tv", "tv2"):
        panel = image_region(art,face,"tv cabinet",(32,8,95,89))
        if footprint:
            left, back, _, _ = footprint
            x,z = left+.04,back+.04
        s.solid(x,z,1.49,.48,y,1.75,wood,wood,panel)
    elif "table" in name:
        laptop = name=="laptop_table"
        w,d=(.78,1.58) if laptop else (2.18,.88)
        if laptop and footprint:
            left, back, width, depth=footprint
            x,z=left+width-w/2-.045,back+(depth+d)/2
        s.solid(x-w/2,z-d,w,d,y+.77,.11,wood,wood)
        for a in (-1,1):
            for b in (-1,1):
                s.solid(x+a*(w/2-.11)-.05,z-d/2+b*(d/2-.10)-.05,.10,.10,y,.77,wood,wood)
        if laptop:
            screen=image_region(art,face,"laptop display",(8,41,21,59))
            s.solid(x+.15,z-d/2-.25,.055,.50,y+.88,.35,dark,dark,screen,facing="west")
        else:
            screen=image_region(art,face,"desktop display",(19,14,55,34))
            s.solid(x-.43,z-.20,.86,.09,y+.88,.50,dark,dark,screen,facing="north")
    elif "chair" in name:
        seat = art.color((186,112,72) if "orange" in name else (138,103,73))
        s.solid(x-.31,z-.54,.62,.56,y,.47,seat,wood)
        s.solid(x-.31,z-.54,.62,.11,y+.47,.46,seat,seat)
    elif name in ("home0","home1"):
        isle_house(s,name,face,x,z,y,tw,image.size)
    elif name.startswith("fence_"):
        side=name in ("fence_left","fence_right")
        gate=name=="fence_door"
        panel="fence_gate" if gate else "fence_panel"
        if panel not in art.images:
            im=Image.open(art.folder/("fence_door.png" if gate else "fence_front.png")).convert("RGBA")
            art.images[panel]=im.crop(im.getchannel("A").getbbox())
        s.billboard(panel,panel,x,z,y,tw,2 if side else 1)
    elif name=="hatch":
        s.top(x-.52,z-.52,1.04,1.04,y+.017,face)
    elif name=="open_door":
        s.solid(x,z,.08,1.27,y,DOOR_HEIGHT,dark,wood)
    elif name=="doorframe_front":
        s.casing(x,z,y,FLAT_DOOR_WIDTH,DOOR_HEIGHT)
    elif name.startswith("separator_") or name=="slime_idle":
        return
    else:
        w = min(2.25,width)
        h = min(1.95,height)
        if name.startswith("rock"):
            w,h=min(.95,w),min(.6,h)
        d = min(1.05,max(.28,w*.58))
        body = art.color(art.images[face].resize((1,1), Image.Resampling.BOX).getpixel((0,0))[:3])
        s.solid(x-w/2,z-d,w,d,y,h,body,body,face,collision=not name.startswith(("rock","colabox")))


def furniture_footprints(room):
    # Fixed furniture is painted atop separate collision-only cells. Split a shared
    # bank (e.g. bookshelf next to a desk) at the nearest authored object anchor.
    w=room["width"]
    cells={(i%w,i//w) for i,c in enumerate(room["logic"])
           if c[0]==2 and room["floor"][i]!=EMPTY and room["wall"][i]==EMPTY}
    footprints={}
    occupied=set()
    while cells:
        start=cells.pop(); group={start}; queue=[start]
        while queue:
            x,z=queue.pop()
            for other in ((x-1,z),(x+1,z),(x,z-1),(x,z+1)):
                if other in cells:
                    cells.remove(other);group.add(other);queue.append(other)
        anchors=sorted(p for p in group if room["prop"][p[1]*w+p[0]]!=EMPTY)
        if not anchors: continue
        occupied.update(group)
        owned=defaultdict(list)
        for x,z in group:
            key=min(anchors,key=lambda p:(p[0]-x)**2+(p[1]-z)**2)
            owned[key].append((x,z))
        for key,tiles in owned.items():
            xs,zs=zip(*tiles)
            # Only use exact rectangular occupied footprints.
            box=min(xs),min(zs),max(xs)-min(xs)+1,max(zs)-min(zs)+1
            if box[2]*box[3]==len(tiles): footprints[key]=box
    return footprints,occupied


def white_drawings(scene,room,world_pos,base,tw,th):
    # The TLW stores these continuous drawings as individual cells across
    # both wall and prop layers. Assemble their source pixels before standing
    # them upright. The ground ripple and the penned enclosure stay on the floor.
    covered=set()
    for name,x0,z0,w,h in (("ink_arch",7,3,3,3),("ink_cactus",11,6,2,3),
                           ("ink_tuft",6,5,1,1),("ink_tuft",10,5,1,1),("ink_grass",3,8,1,1)):
        drawing=Image.new("RGBA",(w*tw,h*th))
        for dy in range(h):
            for dx in range(w):
                x,z=x0+dx,z0+dy
                covered.add((x,z))
                key=scene.art.tile(room,"prop",x,z) or scene.art.tile(room,"wall",x,z)
                drawing.alpha_composite(scene.art.images[key],(dx*tw,dy*th))
        scene.art.images[name]=drawing
        a,b=world_pos(x0+w*.5,z0+h)
        scene.billboard(name,name,a,b,base,tw)
    return covered


def dream_landing(s, mouths, far_edge):
    """Frame the imported hatch positions without crossing a portal plane."""
    s.room="dream landing"
    art=s.art
    stone=art.color((96,83,125))
    band=art.color((58,48,78))
    brass=art.color((212,166,113))
    # The room and landing occupy separate islands of the same TLW. Close
    # the sightline into the back of the room with the original city windows.
    sheet=Image.open(art.folder/"tiles/balcony_tileset_30x16.png").convert("RGBA")
    city=("balcony city",)
    art.images[city]=sheet.crop((250,64,315,117))
    left,right,edge=far_edge
    pitch=(right-left)/4
    s.solid(left,edge-.34,right-left,.34,0,.54,stone,band)
    for i in range(4):
        s.solid(left+i*pitch,edge-.28,pitch,.22,.54,2.86,stone,stone,city,facing="north")
    s.solid(left-.08,edge-.38,right-left+.16,.42,3.40,.16,brass,band)
    s.ceiling(left-.08,edge-.38,right-left+.16,.42,3.40,band)

    # Neighbouring apertures share a pier. The two lateral slabs sit on
    # the landing and support one continuous lintel under the capstone.
    rows=defaultdict(list)
    for x,y,z,w,h in mouths:
        rows[round(z,4),y-h/2,h].append((x-w/2,x+w/2))
    for (z,y,h),spans in rows.items():
        spans.sort()
        lo,hi=spans[0][0]-.43,spans[-1][1]+.43
        cursor=lo
        for a,b in spans+[(hi,hi)]:
            assert a>cursor
            s.solid(cursor,z-.18,a-cursor,.36,y,h,stone,stone)
            cursor=b
        # One inlaid band per opening, baked into the lintel to avoid
        # coplanar overlays and extra lightmap targets around the trim.
        band_width=round((hi-lo)*PIXELS_PER_METRE)
        inlay=("inlay",tuple(spans))
        strip=Image.new("RGBA",(band_width,5),(75,63,95,255))
        for a,b in spans:
            center=round(((a+b)*.5-lo)*PIXELS_PER_METRE)
            strip.paste((193,148,92,255),(center-8,2,center+9,3))
            strip.paste((247,210,141,255),(center-1,1,center+2,4))
        art.images[inlay]=strip
        s.solid(lo,z-.18,hi-lo,.36,y+h,.34,stone,stone,inlay)
        s.solid(lo-.12,z-.28,hi-lo+.24,.56,y+h+.34,.12,brass,brass)
        s.solid(lo-.16,z-.30,hi-lo+.32,.6,y+h+.46,.16,band,band)
        # solid() omits the bottom for ground-supported blocks. Exposed
        # overhangs need their soffits to close the view from below.
        s.ceiling(lo,z-.18,hi-lo,.36,y+h,stone)
        s.ceiling(lo-.12,z-.28,hi-lo+.24,.56,y+h+.34,brass)
        s.ceiling(lo-.16,z-.30,hi-lo+.32,.6,y+h+.46,band)


def build(folder, destination, sprite_images):
    palette, rooms, tw, th = read_world(folder)
    area = folder.name
    start = next((r,i) for r in rooms for i,c in enumerate(r["logic"]) if c[0]==0)
    first, i = start
    sx = first["x"] + i%first["width"] + .5
    sz = first["z"] + i//first["width"] + .5
    art = Art(folder,palette)
    s = Scene(art,(sx,sz),sprite_images)
    looping = folder/"looping"
    entries = looping.read_text(encoding="utf8").splitlines()[1:] if looping.exists() else []
    periods = dict(zip(entries[::2],entries[1::2]))
    apertures = {}
    for r in rooms:
        s.room = r["name"]
        width,height = r["width"],r["height"]
        base = (r["level"]-first["level"])*5.0
        ox,oz = (r["x"]-sx)*TILE, (r["z"]-sz)*TILE
        def world_pos(x,z):
            return ox+x*TILE, oz+z*TILE
        drawings=white_drawings(s,r,world_pos,base,tw,th) if area=="yn" else set()
        def at(layer,x,z):
            if x<0 or x>=width or z<0 or z>=height: return None
            return r[layer][z*width+x]
        floor_key = ("floor",r["name"])
        floor_image = Image.new("RGBA",(width*tw,height*th))
        floor_tiles, open_tiles = set(),set()
        walls = {}
        props=[]
        doors={}
        footprints,furniture_cells=furniture_footprints(r)
        for z in range(height):
            for x in range(width):
                key = art.tile(r,"floor",x,z)
                tile_type,angle,dx,dy,cw,ch = at("logic",x,z)
                if key:
                    im = art.images[key]
                    floor_image.alpha_composite(im,(round((x+.5)*tw-im.width/2),z*th))
                if at("floor",x,z)!=EMPTY or tile_type==1:
                    floor_tiles.add((x,z))
                block = tile_type==2 or at("wall",x,z)!=EMPTY
                if (x,z) in floor_tiles and not block:
                    open_tiles.add((x,z))
                wall_art = art.tile(r,"wall",x,z)
                if block:
                    walls[x,z] = wall_art
                key = art.tile(r,"prop",x,z)
                if key:
                    name = key[0]
                    if (x,z) in drawings:
                        pass
                    elif "tileset" in name: # Marks spanning adjacent atlas cells retain their painted composition.
                        floor_image.alpha_composite(art.images[key],(x*tw,z*th))
                    else:
                        px=(x+.5)*tw + dx
                        py=(z+.5)*th+dy
                        if tile_type==5:
                            px=(x+.5)*tw+(dx-art.images[key].width)/2
                            py=(z+.5)*th+(4 if dy>=15 else -2)
                        if tile_type==4:
                            px=(x+.5)*tw+(dx+cw)/2
                            py+=ch-8
                        if tile_type in (1,11,13): py+=art.images[key].height/2
                        if tile_type==2 or tile_type < -1: py+=th*.5
                        a,b=world_pos(px/tw,py/th)
                        shape=footprints.get((x,z))
                        if shape:
                            fx,fz=world_pos(*shape[:2])
                            shape=(fx,fz,shape[2]*TILE,shape[3]*TILE)
                        props.append((name,key,a,b,shape,x))
                obj=angle%256-100
                mount = DOORS.get((area,s.room,obj))
                if mount:
                    shift,normal,span = mount
                    a,b=world_pos(x+.5,z+.5+shift)
                    # A wall face exactly on a mesh-batch boundary must always
                    # hash to the same slot for previously painted surfaces.
                    b=round(b,4)
                    doors[x]=(b,span)
                    apertures[s.room,obj]=((a,base+DOOR_HEIGHT/2,b),(0,normal))
        if area=="isle":
            # This source paints the whole island as one oversized floor sprite. Its
            # silhouette, not the one cell that anchors the sprite, defines the land.
            floor_tiles = {(x,z) for z in range(height) for x in range(width)
                if floor_image.getpixel((int((x+.5)*tw),int((z+.5)*th)))[3] >= 128}
            open_tiles = floor_tiles - walls.keys()
        if area=="hub" and s.room=="hub0":
            last=max(z for x,z in floor_tiles)
            row=[x for x,z in floor_tiles if z==last]
            landing_edge=(world_pos(min(row),last)[0],world_pos(max(row)+1,last)[0],world_pos(0,last+1)[1])
        # Origin black/transparent areas are empty space; only backed, playable cells become ground.
        backing = {"again":(225,222,219),"hub":(91,80,107),"yn":(250,250,249),
                   "ultimatetest1":(90,74,62),"isle":(147,109,60)}[area]
        paper = Image.new("RGBA",floor_image.size,(*backing,255))
        paper.alpha_composite(floor_image)
        art.images[floor_key]=paper
        # Wrap cells have no exterior. Back the gaps between authored islands
        # with the map's paper colour and keep a continuous collision floor.
        if periods.get(r["name"]):
            floor_tiles={(x,z) for z in range(height) for x in range(width)}
        for x,z,w,d in rectangles(floor_tiles):
            a,b=world_pos(x,z)
            s.top(a,b,w*TILE,d*TILE,base,floor_key,(x/width,z/height,(x+w)/width,(z+d)/height))
            s.collider(a,b,w*TILE,d*TILE,base-.32,.32)
        if area=="isle":
            cliff=art.color((122,88,48))
            for x,z in floor_tiles:
                a,b=world_pos(x,z)
                sides = [((x,z-1),(a,b),(a+TILE,b)),((x+1,z),(a+TILE,b),(a+TILE,b+TILE)),
                    ((x,z+1),(a+TILE,b+TILE),(a,b+TILE)),((x-1,z),(a,b+TILE),(a,b))]
                for cell, left, right in sides:
                    if cell not in floor_tiles: s.side(left,right,base-3.7,3.7,cliff)
        indoor = (area=="ultimatetest1" and r["name"] not in ("garden","kitchenbalcony","krovinosbalcony")) or (area=="hub" and r["name"]=="room")
        default_wall = art.color((180,168,151))
        if indoor:
            default_wall = next((interior_wall(art,wall,default_wall) for wall in walls.values()
                                 if wall and wall[0].startswith("tiles/wall_")),default_wall)
            ceiling = art.color((221,216,201) if area=="ultimatetest1" else (155,132,155))
            for x,z,w,d in rectangles(floor_tiles):
                a,b=world_pos(x,z)
                s.ceiling(a,b,w*TILE,d*TILE,base+WALL_HEIGHT,ceiling)
            # Put a luminous ceiling panel above each occupied bay of a long room.
            # Select an open tile near its middle so light reaches both sides.
            if open_tiles:
                zmin,zmax=min(z for x,z in open_tiles),max(z for x,z in open_tiles)
                lamps=[]
                for band in range(zmin,zmax+1,5):
                    cells=sorted((x,z) for x,z in open_tiles if band<=z<band+5)
                    if not cells: continue
                    cx=sum(x for x,z in cells)/len(cells);cz=sum(z for x,z in cells)/len(cells)
                    tx,tz=min(cells,key=lambda p:(p[0]-cx)**2+(p[1]-cz)**2)
                    a,b=world_pos(tx+.5,tz+.5)
                    s.light_fixture=True
                    s.ceiling(a-.8,b-.36,1.6,.72,base+WALL_HEIGHT-.035,art.color((255,244,220)))
                    s.light_fixture=False
                    lamps.append((a,base+WALL_HEIGHT-.4,b))
                if lamps and (area=="hub" or r["name"] in ("ivosroom","kitchen","parentsroom","krovinosroom","corridor2","bathroom","toilet","corridor1")):
                    s.lights.append(lamps[len(lamps)//2] if r["name"]!="ivosroom" else lamps[0])
        # Collision-only footprint cells under the bed and desks do not hide the
        # wallpaper behind those objects. Only another architectural cell hides it.
        # Remove the editor's coarse footprint under each fitted 3D object.
        # A square block under the well or desk protrudes into the walkable floor.
        if area=="again" or (indoor and area=="ultimatetest1"):
            for cell in furniture_cells: walls.pop(cell,None)
        structural={cell for cell,artwork in walls.items() if not indoor or artwork or cell not in floor_tiles}
        wall_groups=defaultdict(set)
        for (x,z), wall in walls.items():
            neighbors=((x,z-1),(x+1,z),(x,z+1),(x-1,z))
            if area=="yn" and (not wall or (x,z) in drawings):
                # Invisible 2D collision cells belong to the cola case and the
                # mural. The case has its own 3D hull; the mural uses its feet.
                if (x,z) in drawings: wall_groups[.24].add((x,z))
                continue
            if area=="isle" and wall and wall[0]=="fence_door":
                a,b=world_pos(x+.5,z+.5)
                add_prop(s,wall[0],wall,a,b,base,tw,None)
            if wall and wall[0] in BILLBOARDS:
                a,b=world_pos(x+.5,z+1)
                s.billboard(wall[0],wall,a,b,base,tw)
                wall_groups[.45].add((x,z))
                continue
            if not any(n in floor_tiles and n not in structural for n in neighbors) and (x,z) in structural:
                continue
            # An invisible collision tile on an authored floor frequently belongs to
            # furniture. Retain its footprint, presenting the furniture art above it.
            if area=="isle" or (not wall and (x,z) in floor_tiles and area=="ultimatetest1"):
                wall_groups[.48].add((x,z))
                continue
            h = {"again":.52,"yn":.24,"hub":2.55}.get(area,WALL_HEIGHT)
            if indoor: h=WALL_HEIGHT
            if r["name"] in ("garden","kitchenbalcony","krovinosbalcony"): h=.78
            surface = opaque_art(art,wall) if wall else art.color(tuple(int(c*.8) for c in backing))
            if indoor:
                surface=interior_wall(art,wall,surface if wall else default_wall)
            cap = art.color(tuple(min(255,int(c*.95)+14) for c in backing))
            if area=="yn" and wall:
                cap=("ink rail",wall)
                art.images[cap]=Image.new("RGBA",art.images[wall].size,(249,248,245,255))
                art.images[cap].alpha_composite(art.images[wall])
                surface=art.color((222,221,216))
            a,b=world_pos(x,z)
            s.top(a,b,TILE,TILE,base+h,cap)
            boundaries=[((a,b),(a+TILE,b)),((a+TILE,b),(a+TILE,b+TILE)),
                        ((a+TILE,b+TILE),(a,b+TILE)),((a,b+TILE),(a,b))]
            for n,(left,right) in zip(neighbors,boundaries):
                if n not in structural: s.side(left,right,base,h,surface)
            wall_groups[h].add((x,z))
        for h,tiles in wall_groups.items():
            for x,z,w,d in rectangles(tiles):
                a,b=world_pos(x,z)
                s.collider(a,b,w*TILE,d*TILE,base,h)
        # The original tiles are split across the wall and prop layers. Use
        # the authored link endpoint for both the trim and the portal surface.
        frames = [(x,z) for name,_,x,z,_,_ in props if name=="doorframe_front"]
        for name,key,x,z,shape,column in props:
            if name.startswith("door") and column in doors:
                center,width=doors[column]
                s.casing(x,center,base,width,DOOR_HEIGHT,trim=name=="doorframe_front")
            else:
                if name=="open_door" and frames:
                    hinge = min(frames,key=lambda p:math.hypot(p[0]-x,p[1]-z))
                    x,z = hinge[0]+FLAT_DOOR_WIDTH/2,hinge[1]+.07
                add_prop(s,name,key,x,z,base,tw,shape)
    if area=="ultimatetest1":
        for a,b,room in [(1,2,"toilet"),(3,4,"bathroom")]:
            pa,na=apertures["corridor2",a]
            pb,nb=apertures[room,b]
            s.portal(pa,na,pb,nb,FLAT_DOOR_WIDTH,cuts=(.55,.55))
    if area=="hub":
        pa,na=apertures["room",0]
        r=next(r for r in rooms if r["name"]=="hub0")
        pb=((r["x"]+6.5-sx)*TILE,1.12,(r["z"]+6.5-sz)*TILE)
        s.portal(pa,na,pb,(0,1),1.35,cuts=(.55,0))
        landing_mouths=[(*pb,1.35,DOOR_HEIGHT)]
    # Cross-map hatches have no door sprite in the 2D source. Keep their
    # trim together after the imported batches so old paint keeps its mesh IDs.
    records = [row.split() for row in (OUTPUT/"areas.olscene").read_text().splitlines() if row.strip()]
    session = next(row[1] for row in records if row[0]=="area" and row[2]==area)
    s.room = "hatch trim"
    for row in records:
        if row[0]!="link": continue
        for end in (1,7):
            if row[end]!=session: continue
            x,y,z,nx,nz = map(float,row[end+1:end+6])
            w,h = map(float,row[13:15])
            if area=="hub":
                landing_mouths.append((x,y,z,w,h))
            elif nx==0 and abs(nz)==1:
                s.casing(x,z,y-h/2,w,h)
    if area=="hub":
        dream_landing(s,landing_mouths,landing_edge)
    for r in rooms:
        axes=periods.get(r["name"],"")
        if not axes: continue
        # TLW repeats a full cell, including the scenery beyond low walls.
        # Align opposite planes exactly with the floor so the translation
        # preserves the tile pitch. The walls still define the walking paths.
        w,d=r["width"]*TILE,r["height"]*TILE
        x,z=(r["x"]-sx)*TILE,(r["z"]-sz)*TILE
        base=(r["level"]-first["level"])*5.0
        # Include tall billboards, airborne observers and a small floor overlap.
        y=base+3.
        if "x" in axes:
            s.portal((x,y,z+d/2),(1,0),(x+w,y,z+d/2),(-1,0),d,6.4,periodic=True)
        if "y" in axes:
            s.portal((x+w/2,y,z),(0,1),(x+w/2,y,z+d),(0,-1),w,6.4,periodic=True)
    s.write(destination / area)


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("worlds",type=Path)
    args=parser.parse_args()
    OUTPUT.mkdir(parents=True,exist_ok=True)
    sprite_images = {}
    for area in AREAS:
        build(args.worlds/area,OUTPUT,sprite_images)
    with (OUTPUT/"sprites.olart").open("wb") as out:
        out.write(b"OLSA1"+struct.pack("<H",len(sprite_images)))
        for texture,image in sorted(sprite_images.items()):
            data=io.BytesIO()
            image.save(data,"PNG",optimize=True)
            png=data.getvalue()
            out.write(struct.pack("<HI",texture,len(png))+png)
