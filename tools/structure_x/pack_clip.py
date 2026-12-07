"""Convert Godot's fixed-step probe to a native OL animation clip."""
from pathlib import Path
import json
import re
import sys
from pack_routes import read_device

clip = json.loads(Path(sys.argv[1]).read_text())
source = Path(sys.argv[2])
out = Path(sys.argv[3])
rate = clip["hz"]
root, route_asset = read_device(source)
def num(n):
    return f"{float(n):.7f}f"

def values(xs):
    return ", ".join(num(x) for x in xs)

# OL clips contain node-local deltas against the scene's baked rest pose.
# Sample the physics and emissive display from the same original gameplay run.
lines=[f"clip transport * {clip['length']} 0 0"]
for event,time in clip["events"].items():
    lines.append(f"event {event} {time:.8f}")
def curve(name,samples):
    while len(samples)>1 and samples[-1]==samples[-2]:
        samples.pop()
    lines.append(f"curve {name} {rate} {len(samples)} "+" ".join(f"{v:.8f}" for v in samples))
curve("lift",[row[0] for row in clip["live"]])
open_frame=round(clip["events"]["open_portal"]*rate)
for digit in range(10):
    for index, letter in enumerate("abcdefg"):
        # Opening the portal duplicates the source display. All numerals have
        # settled to a dash by then; the clone briefly changes its intensity.
        levels=[frame[digit][index] if tick<open_frame else clip["live"][tick][2][0][index]
                for tick,frame in enumerate(clip["display"])]
        curve(f"digit{digit}{letter}",levels)

parts={}
for track in clip["tracks"]:
    parts.setdefault(track["path"], {})[track["kind"]]=track
for path,tracks in parts.items():
    keys=list(zip(tracks["pos"]["keys"],tracks["scale"]["keys"]))
    lines.append("track "+root+"/"+path)
    for p,s in keys:
        assert p[0]==s[0]
        offset=[p[i]-keys[0][0][i] for i in (1,2,3)]
        scale=[s[i]/keys[0][1][i] for i in (1,2,3)]
        lines.append("key "+" ".join(f"{v:.8f}" for v in [p[0],*offset,0,0,0,1,*scale]))

# The room's autoplay Node3D animation also goes through the same OL playback.
room=(source/"lvl/fs0.tscn").read_text()
anim=room.split('resource_name = "bump"',1)[1].split("[sub_resource",1)[0]
target=re.search(r'tracks/0/path = NodePath\("([^"]+)"\)',anim)[1]
packed=re.search(r'tracks/0/keys = PackedFloat32Array\(([^)]+)\)',anim)[1]
raw=list(map(float,packed.split(',')))
rest_text=re.search(r'\[node name="'+target+r'"[^\]]+\]\s*transform = Transform3D\(([^)]+)\)',room)[1]
rest=list(map(float,rest_text.split(',')))[-3:]
lines += ["clip bump fs0 1 1 1","track "+target]
for t,_,x,y,z in zip(*[iter(raw)]*5):
    lines.append("key "+" ".join(f"{v:.8f}" for v in [t,x-rest[0],y-rest[1],z-rest[2],0,0,0,1,1,1,1]))
out.write_text("\n".join(lines)+"\n")
out.with_name("routes.olroutes").write_text(route_asset, encoding="utf-8")
# Reference samples are interpolated by Godot itself. Keep them independent of
# the OL interpolator so the native integration test catches transform errors.
if len(sys.argv)>4:
    rows=[]
    for f in range(round(clip["length"]*rate)+1):
        height, room, lit = clip["live"][f]
        def value(part,kind):
            return parts["cube/"+part][kind]["reference"][f][1]
        rows.append((height,value("leg","pos"),value("spring","pos"),value("spring","scale"),
                     int(room!=clip["live"][0][1]),*(v for digit in lit for v in digit)))
    Path(sys.argv[4]).write_text("// Godot AnimationPlayer and fixed physics reference at 60 Hz.\n"
                                 +",\n".join("{"+values(row)+"}" for row in rows)+"\n")
