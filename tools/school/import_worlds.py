"""Bake School's original TLW terrain and artwork into OL's walkable 3D rooms.

Run with Python 3 and Pillow, e.g. python tools/school/import_worlds.py ../school/assets/worlds.
The original world directory is only read. Baked outputs are embedded at build time.
"""
import argparse
import math
import re
import struct
from collections import defaultdict
from pathlib import Path
from statistics import median
from PIL import Image, ImageOps

OUTPUT = Path(__file__).resolve().parents[2] / "res" / "school"
AREAS = ("ultimatetest1", "hub", "again", "yn", "isle")
TILE = 1.6
WALL_HEIGHT = 2.8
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
            cols = max(1, sheet.width // sheet.height)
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
    def __init__(self, art, spawn):
        self.art = art
        self.spawn = spawn
        self.groups = defaultdict(list)
        self.boxes, self.portals = [], []

    def quad(self, vertices, art, uv=((0,1),(0,0),(1,0),(1,1))):
        center = [sum(p[i] for p in vertices)/4 for i in range(3)]
        chunk = tuple(math.floor(v / 12) for v in center)
        self.groups[(self.room, chunk)].append((vertices,art,uv))

    def top(self,x,z,w,d,y,art,uv=(0,0,1,1)):
        a,b,c,e = uv
        self.quad(((x,y,z),(x,y,z+d),(x+w,y,z+d),(x+w,y,z)),art,((a,b),(a,e),(c,e),(c,b)))

    def side(self,a,b,y,h,art):
        self.quad(((a[0],y,a[1]),(a[0],y+h,a[1]),(b[0],y+h,b[1]),(b[0],y,b[1])),art)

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
        groups = [v[i:i+24] for v in self.groups.values() for i in range(0,len(v),24)]
        used = {art for group in groups for _,art,_ in group}
        regions, size = self.art.pack(used, folder.with_suffix(".png"))
        assert len(groups) <= 256 and len(self.boxes) <= 1024, (len(groups),len(self.boxes))
        with folder.with_suffix(".olmap").open("wb") as f:
            f.write(b"OLSC1")
            f.write(struct.pack("<HHH",len(groups),len(self.boxes),len(self.portals)))
            for group in groups:
                f.write(struct.pack("B",len(group)))
                for vertices, key, uvs in group:
                    x,y,w,h = regions[key]
                    for v,(u,t) in zip(vertices,uvs):
                        # Half-texel insets keep the last row/column inside the tile.
                        f.write(struct.pack("<3f2H",*v,round((x+.5+u*(w-1))/size*65535),
                            round((y+.5+t*(h-1))/size*65535)))
            for box in self.boxes:
                f.write(struct.pack("<6f",*box))
            for portal in self.portals:
                f.write(struct.pack("<12f",*portal))
        print(folder.name, "mesh batches",len(groups),"quads",sum(map(len,groups)),"colliders",len(self.boxes),"paired portals",len(self.portals),"atlas",size)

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


def add_prop(s, name, key, x, z, y, tw):
    # Widths are derived from the original sprite in tile units. Furniture,
    # buildings and plants receive their own volume and material-facing side.
    art = s.art
    image = art.images[key]
    width = min(12.0, max(.22, image.width / tw * TILE))
    height = min(5, max(.2, image.height / tw * TILE))
    face = opaque_art(art, key)
    wood = art.color((117,83,60))
    dark = art.color((70,65,62))
    if name in ("well", "well2"):
        stone, inner = art.color((193,190,184)), art.color((107,116,118))
        for i in range(12):
            a, b = i * math.tau / 12, (i+1) * math.tau / 12
            def point(t, r):
                return x+math.cos(t)*r, z+math.sin(t)*r
            v, w = point(a, 1.34), point(b, 1.34)
            u, t = point(a,.89),point(b,.89)
            s.side(v,w,y,.9,stone)
            s.side(t,u,y,.9,inner)
            s.quad(((u[0],y+.9,u[1]),(t[0],y+.9,t[1]),(w[0],y+.9,w[1]),(v[0],y+.9,v[1])),stone)
        s.top(x-.88,z-.88,1.76,1.76,y+.07,inner)
    elif "flower" in name or "mushroom" in name or name in ("green_small","blue","yellow"):
        # A cluster of source-coloured petals or a mushroom cap over a stalk.
        colors = sorted([p[:3] for p in image.getdata() if p[3] > 180], key=sum)
        if not colors: return
        cap = art.color(colors[len(colors)*3//5])
        stem = art.color((125,143,101) if "flower" in name else (157,144,126))
        s.solid(x-.06,z-.06,.12,.12,y,.32,stem,stem,collision=False)
        s.solid(x-.22,z-.18,.44,.36,y+.3,.14,cap,cap,collision=False)
    elif "bed" in name:
        w,d=min(width,2.35),2.1
        s.solid(x-w/2,z-d,w,d,y,.31,wood,wood)
        s.solid(x-w/2,z-d,w,d,y+.31,.19,face,art.color((164,137,122)))
    elif "table" in name:
        w,d=min(width,2.45),.8
        s.solid(x-w/2,z-d,w,d,y+.77,.11,wood,wood)
        for a in (-1,1):
            for b in (-1,1):
                s.solid(x+a*(w/2-.11)-.05,z-d/2+b*(d/2-.10)-.05,.10,.10,y,.77,wood,wood)
        s.solid(x-.36,z-d+.12,.72,.11,y+.88,.52,art.color((94,90,86)),dark,face)
    elif "chair" in name:
        seat = art.color((186,112,72) if "orange" in name else (138,103,73))
        s.solid(x-.31,z-.54,.62,.56,y,.47,seat,wood)
        s.solid(x-.31,z-.54,.62,.11,y+.47,.46,seat,seat)
    elif name in ("home0","home1"):
        w,d = width, min(width*.66,6.8)
        earth,trim = art.color((144,103,52)),art.color((157,121,65))
        s.solid(x-w/2,z-d,w,d,y,min(3.85,height),trim,earth,face)
    elif name.startswith("fence_"):
        horizontal = name not in ("fence_left","fence_right")
        w,d=(TILE,.10) if horizontal else (.10,TILE)
        post = art.color((99,75,48))
        for lift in (.25,.60):
            s.solid(x-w/2,z-d/2,w,d,y+lift,.12,post,post,collision=False)
        s.solid(x-w*.45-.07,z-d*.45-.07,.14,.14,y,.9,wood,wood,collision=False)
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


def build(folder, destination):
    palette, rooms, tw, th = read_world(folder)
    area = folder.name
    start = next((r,i) for r in rooms for i,c in enumerate(r["logic"]) if c[0]==0)
    first, i = start
    sx = first["x"] + i%first["width"] + .5
    sz = first["z"] + i//first["width"] + .5
    art = Art(folder,palette)
    s = Scene(art,(sx,sz))
    apertures = {}
    for r in rooms:
        s.room = r["name"]
        width,height = r["width"],r["height"]
        base = (r["level"]-first["level"])*5.0
        ox,oz = (r["x"]-sx)*TILE, (r["z"]-sz)*TILE
        def world_pos(x,z):
            return ox+x*TILE, oz+z*TILE
        def at(layer,x,z):
            if x<0 or x>=width or z<0 or z>=height: return None
            return r[layer][z*width+x]
        floor_key = ("floor",r["name"])
        floor_image = Image.new("RGBA",(width*tw,height*th))
        floor_tiles, open_tiles = set(),set()
        walls = {}
        props=[]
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
                    if "tileset" in name: # Marks spanning adjacent atlas cells retain their painted composition.
                        floor_image.alpha_composite(art.images[key],(x*tw,z*th))
                    elif not name.startswith("anim/"):
                        px=(x+.5)*tw + dx
                        py=(z+.5)*th+dy
                        if tile_type==5:
                            px=(x+.5)*tw+(dx-art.images[key].width)/2
                            py=(z+.5)*th+(4 if dy>=15 else -2)
                        if tile_type==4: px=(x+.5)*tw+(dx+cw)/2
                        if tile_type in (1,2): py+=th*.5
                        a,b=world_pos(px/tw,py/th)
                        props.append((name,key,a,b))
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
        wall_groups=defaultdict(set)
        for (x,z), wall in walls.items():
            neighbors=((x,z-1),(x+1,z),(x,z+1),(x-1,z))
            if not any(n in open_tiles for n in neighbors): continue
            # An invisible collision tile on an authored floor frequently belongs to
            # furniture. Retain its footprint, presenting the furniture art above it.
            if area=="isle" or (not wall and (x,z) in floor_tiles and area=="ultimatetest1"):
                wall_groups[.48].add((x,z))
                continue
            h = {"again":.52,"yn":1.28,"hub":2.55}.get(area,WALL_HEIGHT)
            if r["name"] in ("garden","kitchenbalcony","krovinosbalcony"): h=.78
            surface = opaque_art(art,wall) if wall else art.color(tuple(int(c*.8) for c in backing))
            cap = art.color(tuple(min(255,int(c*.95)+14) for c in backing))
            a,b=world_pos(x,z)
            s.top(a,b,TILE,TILE,base+h,cap)
            boundaries=[((a,b),(a+TILE,b)),((a+TILE,b),(a+TILE,b+TILE)),
                        ((a+TILE,b+TILE),(a,b+TILE)),((a,b+TILE),(a,b))]
            for n,(left,right) in zip(neighbors,boundaries):
                if n not in walls: s.side(left,right,base,h,surface)
            wall_groups[h].add((x,z))
        for h,tiles in wall_groups.items():
            for x,z,w,d in rectangles(tiles):
                a,b=world_pos(x,z)
                s.collider(a,b,w*TILE,d*TILE,base,h)
        for name,key,x,z in props:
            add_prop(s,name,key,x,z,base,tw)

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
    for area in AREAS:
        build(args.worlds/area,OUTPUT)
