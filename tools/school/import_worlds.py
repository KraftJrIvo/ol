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

    def solid(self,x,z,w,d,y,h,top,side,front=None,collision=True):
        self.top(x,z,w,d,y+h,top)
        self.side((x,z),(x+w,z),y,h,side)
        self.side((x+w,z),(x+w,z+d),y,h,side)
        # The artwork faces south. Reverse U with the points so it reads as authored.
        self.quad(((x,y,z+d),(x+w,y,z+d),(x+w,y+h,z+d),(x,y+h,z+d)),
            front or side, ((0,1),(1,1),(1,0),(0,0)))
        self.side((x,z+d),(x,z),y,h,side)
        if collision:
            self.collider(x,z,w,d,y,h)

    def portal(self,a,normal_a,b,normal_b,width,height=2.24):
        self.portals.append((*a,*normal_a,*b,*normal_b,width,height))

    def write(self, folder):
        groups = [(key[-1],v[i:i+24]) for key,v in self.groups.items() for i in range(0,len(v),24)]
        used = {art for _,group in groups for _,art,_ in group}
        regions, size = self.art.pack(used, folder.with_suffix(".png"))
        assert len(groups) <= 256 and len(self.boxes) <= 1024, (len(groups),len(self.boxes))
        with folder.with_suffix(".olmap").open("wb") as f:
            f.write(b"OLSC2")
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
                f.write(struct.pack("<12f",*portal))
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
    if name in BILLBOARDS:
        s.billboard(name,key,x,z,y,tw)
        return
    face = opaque_art(art, key)
    wood = art.color((117,83,60))
    dark = art.color((70,65,62))
    if name in ("well", "well2"):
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
    elif "bed" in name:
        w,d=width,2.6
        if footprint:
            left,back,w,d=footprint
            x,z=left+w/2,back+d
        cloth=image_region(art,face,"quilt",(2,4,image.width-3,image.height-12))
        s.solid(x-w/2,z-d,w,d,y,.27,wood,wood)
        s.solid(x-w/2,z-d,w,d,y+.27,.23,cloth,art.color((164,137,122)))
        s.solid(x-w/2-.04,z-d-.07,w+.08,.10,y,.71,wood,wood)
    elif "table" in name:
        w,d=min(width,3.25),.90
        if footprint:
            left,back,w,d=footprint
            x,z=left+w/2,back+d
        s.solid(x-w/2,z-d,w,d,y+.77,.11,wood,wood)
        for a in (-1,1):
            for b in (-1,1):
                s.solid(x+a*(w/2-.11)-.05,z-d/2+b*(d/2-.10)-.05,.10,.10,y,.77,wood,wood)
        screen=image_region(art,face,"desktop display",(0,0,image.width,max(1,image.height//2)))
        s.solid(x-w*.27,z-d+.12,w*.54,.11,y+.88,.55,dark,dark,screen)
    elif "chair" in name:
        seat = art.color((186,112,72) if "orange" in name else (138,103,73))
        s.solid(x-.31,z-.54,.62,.56,y,.47,seat,wood)
        s.solid(x-.31,z-.54,.62,.11,y+.47,.46,seat,seat)
    elif name in ("home0","home1"):
        w = image.width*TILE/tw
        roof_cut = 105 if name=="home0" else 65
        d = roof_cut*TILE/tw*1.5
        h = (image.height-roof_cut)*TILE/tw*.56
        roof=image_region(art,face,"roof",(7,2,image.width-7,roof_cut))
        facade=image_region(art,face,"facade",(5,roof_cut,image.width-5,image.height-2))
        side=image_region(art,face,"side",(9,roof_cut+4,max(15,image.width//4),image.height-9))
        s.solid(x-w/2,z-d,w,d,y,h,roof,side,facade)
        eave=art.color((105,73,33))
        left,right=x-w/2-.10,x+w/2+.10
        front,back=z+.10,z-d-.10
        mid=(front+back)*.5
        crest=y+h+(.48 if name=="home0" else .96)
        s.solid(left,back,right-left,front-back,y+h,.11,roof,eave,collision=False)
        s.quad(((left,y+h+.11,front),(left,crest,mid),(right,crest,mid),(right,y+h+.11,front)),roof)
        s.quad(((right,y+h+.11,back),(right,crest,mid),(left,crest,mid),(left,y+h+.11,back)),roof)
        for edge in (left,right):
            s.quad(((edge,y+h+.11,back),(edge,crest,mid),(edge,y+h+.11,front),(edge,y+h+.11,mid)),eave)
    elif name.startswith("fence_"):
        side=name in ("fence_left","fence_right")
        gate=name=="fence_door"
        panel="fence_gate" if gate else "fence_panel"
        if panel not in art.images:
            im=Image.open(art.folder/("fence_door.png" if gate else "fence_front.png")).convert("RGBA")
            art.images[panel]=im.crop(im.getchannel("A").getbbox())
        s.billboard(panel,panel,x,z,y,tw,2 if side else 1)
    elif name in ("door","door1","door1_back","door2","door2_back","doorframe_front","open_door","hatch"):
        # Walkable frame; the aperture itself is owned by the portal geometry.
        if name=="hatch":
            s.top(x-.52,z-.52,1.04,1.04,y+.017,face)
        else:
            for dx in (-.68,.59):
                s.solid(x+dx,z-.08,.09,.16,y,2.27,wood,wood,collision=False)
            s.solid(x-.68,z-.08,1.36,.16,y+2.27,.09,wood,wood,collision=False)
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
    while cells:
        start=cells.pop(); group={start}; queue=[start]
        while queue:
            x,z=queue.pop()
            for other in ((x-1,z),(x+1,z),(x,z-1),(x,z+1)):
                if other in cells:
                    cells.remove(other);group.add(other);queue.append(other)
        anchors=sorted(p for p in group if room["prop"][p[1]*w+p[0]]!=EMPTY)
        if not anchors: continue
        owned=defaultdict(list)
        for x,z in group:
            key=min(anchors,key=lambda p:(p[0]-x)**2+(p[1]-z)**2)
            owned[key].append((x,z))
        for key,tiles in owned.items():
            xs,zs=zip(*tiles)
            # Only use exact rectangular occupied footprints.
            box=min(xs),min(zs),max(xs)-min(xs)+1,max(zs)-min(zs)+1
            if box[2]*box[3]==len(tiles): footprints[key]=box
    return footprints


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


def build(folder, destination, sprite_images):
    palette, rooms, tw, th = read_world(folder)
    area = folder.name
    start = next((r,i) for r in rooms for i,c in enumerate(r["logic"]) if c[0]==0)
    first, i = start
    sx = first["x"] + i%first["width"] + .5
    sz = first["z"] + i//first["width"] + .5
    art = Art(folder,palette)
    s = Scene(art,(sx,sz),sprite_images)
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
        footprints=furniture_footprints(r)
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
                        props.append((name,key,a,b,shape))
                obj=angle%256-100
                if obj>=0:
                    apertures[(r["name"],obj)] = (r,x,z)
        if area=="isle":
            # This source paints the whole island as one oversized floor sprite. Its
            # silhouette, not the one cell that anchors the sprite, defines the land.
            floor_tiles = {(x,z) for z in range(height) for x in range(width)
                if floor_image.getpixel((int((x+.5)*tw),int((z+.5)*th)))[3] >= 128}
            open_tiles = floor_tiles - walls.keys()
        # Origin black/transparent areas are empty space; only backed, playable cells become ground.
        backing = {"again":(225,222,219),"hub":(91,80,107),"yn":(250,250,249),
                   "ultimatetest1":(90,74,62),"isle":(147,109,60)}[area]
        paper = Image.new("RGBA",floor_image.size,(*backing,255))
        paper.alpha_composite(floor_image)
        art.images[floor_key]=paper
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
        for name,key,x,z,shape in props:
            add_prop(s,name,key,x,z,base,tw,shape)

    def entrance(room, obj, offset=(0,0), normal=(0,1)):
        r,x,z=apertures[(room,obj)]
        # Place the aperture on the walkable side of the source door tile.
        return ((r["x"]+x+.5-sx)*TILE+offset[0],
            (r["level"]-first["level"])*5+1.12,(r["z"]+z+.5-sz)*TILE+offset[1]),normal
    if area=="ultimatetest1":
        for a,b,room in [(1,2,"toilet"),(3,4,"bathroom")]:
            pa,na=entrance("corridor2",a,(0,.12),(0,1))
            pb,nb=entrance(room,b,(0,-.62),(0,-1))
            s.portal(pa,na,pb,nb,1.32)
    if area=="hub":
        pa,na=entrance("room",0,(0,1.50))
        r=next(r for r in rooms if r["name"]=="hub0")
        pb=((r["x"]+6.5-sx)*TILE,1.12,(r["z"]+6.5-sz)*TILE)
        s.portal(pa,na,pb,(0,1),1.35)
    for r in rooms:
        looping = folder/"looping"
        entries = looping.read_text(encoding="utf8").splitlines()[1:] if looping.exists() else []
        axes = dict(zip(entries[::2],entries[1::2])).get(r["name"],"")
        if not axes: continue
        w,h=r["width"],r["height"]
        y=(r["level"]-first["level"])*5+1.12
        def edge_walk(x,z):
            i=z*w+x
            return r["logic"][i][0] not in (-1,2) and r["wall"][i]==EMPTY
        for axis,n in (("x",h),("y",w)):
            if axis not in axes: continue
            runs=[]
            for v in range(n):
                good=(edge_walk(0,v) and edge_walk(w-1,v)) if axis=="x" else (edge_walk(v,0) and edge_walk(v,h-1))
                if good:
                    if runs and runs[-1][1]==v: runs[-1][1]+=1
                    else: runs.append([v,v+1])
            for lo,hi in runs:
                center=(lo+hi)/2
                ox,oz=(r["x"]-sx)*TILE,(r["z"]-sz)*TILE
                if axis=="x":
                    s.portal((ox+.07,y,oz+center*TILE),(1,0),(ox+w*TILE-.07,y,oz+center*TILE),(-1,0),(hi-lo)*TILE,3.2)
                else:
                    s.portal((ox+center*TILE,y,oz+.07),(0,1),(ox+center*TILE,y,oz+h*TILE-.07),(0,-1),(hi-lo)*TILE,3.2)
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
