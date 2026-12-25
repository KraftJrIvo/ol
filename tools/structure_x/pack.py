"""Pack the output of export.gd for OL. Run: python pack.py export.json SOURCE OUTPUT."""
from pack_rooms import write_rooms
from pack_props import read_props, write_catalog
from cube_mesh import spring_faces, button_face
import collections
import json
import itertools
from pathlib import Path
import shutil
import struct
import sys

import numpy as np
from PIL import Image

LEVELS = ("lvl0", "test0", "yn0", "liminal0", "neu", "fs0")
source = Path(sys.argv[2])
out = Path(sys.argv[3])
out.mkdir(parents=True, exist_ok=True)
data = json.loads(Path(sys.argv[1]).read_text())
presentation = json.loads(Path(__file__).with_name("presentation.json").read_text())
write_rooms(source, LEVELS, presentation["rooms"], data, out / "rooms.olrooms")
props = read_props(source, LEVELS)
save_ids = {key: i for i, key in enumerate(presentation["prop_save_ids"])}
props.sort(key=lambda p: save_ids[p["tag"] + "/" + p["path"]])
write_catalog(props, out / "props.olprops")
prop_textures = {(p["tag"], p["path"]): p["texture"] for p in props}
# These existing content texture IDs are also used by the inventory.
inventory_images = {"res://gui/bg0.png": 137, "res://icon.png": 138}
textures = {}
noise_textures = {}
ppm = presentation["pixels_per_metre"]
palettes = presentation.get("material_palettes", {})


def material_image(resource, *, opaque=False):
    path = resource.removeprefix("res://")
    image = Image.open(source / path).convert("RGBA")
    if opaque:
        image.putalpha(255)
    repeat = presentation["material_repeat_metres"].get(path)
    if repeat:
        size = tuple(max(1, round(m * ppm)) for m in repeat)
        image = image.resize(size, Image.Resampling.LANCZOS)
    return image


def texture(resource):
    if not resource:
        return 0
    if resource not in textures:
        index = len(textures) + 128
        textures[resource] = index
        image = material_image(resource)
        image.save(out / f"tex{index}.png", optimize=True)
    return textures[resource]


def noise_texture(material):
    """Bake one world-space repeat of the source shader's static, quantized noise."""
    params = material["noise"]
    key = json.dumps([params, material["tex"]], sort_keys=True)
    if key in noise_textures:
        return noise_textures[key]
    size = int(params["noise_scale"])
    # A horizontal face uses the shader's X/Z inputs. Axis-aligned side faces
    # use the same baked field in their corresponding UV plane.
    y, x = np.indices((size, size))
    hashed = np.stack((x, x * 0, y), axis=-1).astype(np.uint32)
    for _ in range(3):
        hashed = ((hashed >> 8) ^ np.roll(hashed, -1, axis=-1)) * np.uint32(1664525)
    noise = hashed.astype(np.float64) / np.iinfo(np.uint32).max
    if material["tex"]:
        original = Image.open(source / material["tex"].removeprefix("res://")).convert("RGB")
        # Source sampler uses bilinear filtering at quantized metre coordinates.
        pixels = np.array(original, dtype=np.float64) / 255.0
        from scipy.ndimage import map_coordinates
        uv = [y * original.height / size - 0.5, x * original.width / size - 0.5]
        base = np.stack([map_coordinates(pixels[:,:,n], uv, order=1, mode="grid-wrap") for n in range(3)], axis=-1)
    else:
        base = np.ones((size, size, 3))
    tint = np.array(params["tint"])
    base = 0.792 * base**2.2 * tint**2.2
    val = noise[:, :, :1]
    near = base + ((noise if params["rgb"] else val)*2-1)*params["noise_alpha"]
    for name in ("c1", "c2"):
        if params["use_"+name]:
            lo, hi = params[name+"_interval"]
            a, b = params[name+"_alpha_spread"]
            alpha = np.where((val>lo) & (val<hi), a+val*(b-a), 0)
            near = near*(1-alpha)+np.array(params[name])**2.2*alpha
    # The source attenuates grain with distance. Retain it in the native
    # texture, while bounding deep channel noise in saturated materials.
    color = np.clip(near * 0.65 + base * 0.35, 0, 1)**(1/2.2)
    index = 140 + len(noise_textures)
    noise_textures[key] = index
    image = Image.fromarray(np.round(color*255).astype(np.uint8)).resize((ppm, ppm), Image.Resampling.BOX)
    palette = palettes.get(material["tex"].removeprefix("res://"), {})
    if material["tex"] and "ink_gain" in palette:
        # Thin black strokes disappear when a large tile is reduced to one
        # metre. Reinforce their fractional coverage at the target density.
        ink = Image.fromarray(np.max(pixels, axis=-1).astype(np.float32) < .25)
        coverage = np.asarray(ink.convert("L").resize((ppm, ppm), Image.Resampling.BOX)) / 255.
        scale = np.maximum(0, 1 - coverage * palette["ink_gain"])
        image = Image.fromarray(np.rint(np.asarray(image) * scale[:,:,None]).astype(np.uint8))
    image.save(out/f"tex{index}.png", optimize=True)
    return index


def columns(surfaces):
    """Decompose the closed CSG into OL box colliders, preserving passages and holes."""
    triangles = np.round(np.array(surfaces)[:, :3], 4).reshape(-1, 3, 3)
    xs, zs = (np.unique(triangles[:, :, i]) for i in (0, 2))
    cells = {}
    for x in range(len(xs)-1):
        for z in range(len(zs)-1):
            u, v = (xs[x]+xs[x+1])*0.5, (zs[z]+zs[z+1])*0.5
            heights = set()
            for a,b,c in triangles:
                dx1,_,dz1 = b-a
                dx2,_,dz2 = c-a
                det = dx1*dz2 - dz1*dx2
                if abs(det)<1e-9: continue
                k = ((u-a[0])*dz2 - (v-a[2])*dx2)/det
                l = (dx1*(v-a[2]) - dz1*(u-a[0]))/det
                if k>=-1e-6 and l>=-1e-6 and k+l<=1.000001:
                    heights.add(round(a[1]+k*(b[1]-a[1])+l*(c[1]-a[1]),4))
            heights=sorted(heights)
            for ymin,ymax in zip(heights[::2],heights[1::2]):
                if ymax-ymin>0.0001: cells[x,z,ymin,ymax]=True
    while cells:
        x,z,lo,hi = next(iter(cells))
        x1,z1=x+1,z+1
        while (x1,z,lo,hi) in cells: x1+=1
        while all((i,z1,lo,hi) in cells for i in range(x,x1)): z1+=1
        for i in range(x,x1):
            for j in range(z,z1): del cells[i,j,lo,hi]
        yield [(xs[x]+xs[x1])/2,(lo+hi)/2,(zs[z]+zs[z1])/2], [xs[x1]-xs[x],hi-lo,zs[z1]-zs[z]], [0,0,0,1]


def is_portal_surface(path):
    return path.startswith(("portal2/", "spacecut", "sc3_"))


def metric_tile_uv(tri, repeat, chart_origins):
    # UV-to-pixel orientation belongs to the artist; authored transforms
    # sometimes also stretch one axis. The polar factor of the world-space
    # gradient preserves rotation/reflection and removes scale and shear.
    positions, uv = tri[:,:3], tri[:,3:]
    gradient = np.linalg.pinv(positions[1:]-positions[0]) @ ((uv[1:]-uv[0])*repeat)
    u, singular, vt = np.linalg.svd(gradient, full_matrices=False)
    if singular[-1] < 1e-7:
        return
    axes = u @ vt
    # Shared phase across all coplanar triangles, including neighbors whose
    # old U/V densities differed. Decals and paintings retain their UV charts.
    key = tuple(np.round(axes,4).ravel())
    origin, phase = chart_origins.setdefault(key,(positions[0].copy(),uv[0].copy()))
    tri[:,3:] = phase + (positions-origin) @ axes / repeat


def mesh_parts(tag, surfaces, nodes):
    grouped=collections.defaultdict(list)
    transforms = {node["path"]: node["transform"] for node in nodes if "transform" in node}
    cylinders = {n["path"] for n in nodes if n.get("primitive") == "CylinderMesh"}
    for surface in surfaces:
        path=surface["path"]
        if path == "water":
            # The animated normal field is evaluated in metres in the shader.
            # The source plane has a convex boundary and no internal obstacles.
            # Do not duplicate water as opaque ray geometry. That proxy casts
            # a solid shadow over the submerged steps in the lit renderer.
            from scipy.spatial import ConvexHull
            pos = np.unique(np.array(surface["faces"])[:,:3], axis=0)
            boundary = pos[ConvexHull(pos[:,[0,2]]).vertices]
            fan = np.column_stack((boundary, np.zeros((len(boundary),2))))
            for i in range(1,len(fan)-1):
                tri = fan[[0,i+1,i]]
                grouped["water",(255,255,255,255),0,()].append(tri)
            continue
        if is_portal_surface(path) or "/dbg_mesh/" in path or "/rpos/" in path: continue
        # LED segments have independent emission. Keep their names so native button
        # logic can switch each authored segment. Other static surfaces share a batch.
        mat=surface["material"]
        tint=np.clip(np.array(mat["color"])*255,0,255).astype(int).tolist()+[255]
        palette = palettes.get(mat["tex"].removeprefix("res://"), {})
        tint[:3] = palette.get("tints", {}).get(bytes(tint[:3]).hex(), tint[:3])
        tex=texture(mat["tex"])
        if "noise" in mat:
            tex=noise_texture(mat)
            tint=[255,255,255,255]
        prop_texture = prop_textures.get((tag,path.rsplit("/",1)[0]))
        if prop_texture:
            tex = inventory_images[prop_texture] if prop_texture in inventory_images else texture(prop_texture)
        if path=="portal1/mesh": tint=[40,46,63,255]
        keypath=path
        if path in ("combiner","CSGCombiner3D","long_corridor"):
            keypath="world"
        tris=np.array(surface["faces"]).reshape(-1,3,5)
        repeat = presentation["material_repeat_metres"].get(mat["tex"].removeprefix("res://"))
        cylindrical = repeat and path in cylinders
        metric_repeat = ([1,1] if "noise" in mat else repeat if mat.get("triplanar") or
                         mat["tex"].removeprefix("res://") in presentation["tiled_uv_materials"] else None)
        chart_origins = {}
        if cylindrical:
            xyz = tris[:, :, :3].reshape(-1,3)
            extent = xyz.max(axis=0) - xyz.min(axis=0)
            circumference = np.pi * (extent[0] + extent[2]) * 0.5
            turns = circumference / repeat[0]
            # Finish a whole pattern at the wrap seam. Some images contain
            # several pairs of repeating checks across one texture.
            if periods := palette.get("angular_periods"):
                turns = max(1, round(turns * periods)) / periods
        if path == "port_cube/cube/spring":
            tris = spring_faces(source, transforms[path])
        if mat.get("triplanar"):
            transform = np.array(transforms[path])
            inverse = np.linalg.inv(transform[:3])
        for tri in tris:
            # Godot is clockwise, OL uses counter-clockwise triangles.
            tri=tri[[0,2,1]].copy()
            n=np.cross(tri[1,:3]-tri[0,:3],tri[2,:3]-tri[0,:3])
            if np.linalg.norm(n)<1e-8: continue
            if mat.get("shader","").endswith("/noise_base.gdshader"):
                axes=[(2,1),(0,2),(0,1)][np.argmax(abs(n))]
                tri[:,3:]=tri[:,axes]
            elif mat.get("triplanar"):
                # Godot projects triplanar materials in the mesh's coordinate system.
                # The CSG faces have already been transformed to world metres above.
                p = tri[:, :3]
                if not mat.get("world_triplanar"):
                    p = (p - transform[3]) @ inverse
                normal = np.cross(p[1] - p[0], p[2] - p[0])
                axis = int(np.argmax(abs(normal)))
                coordinates = p * mat["uv_scale"] + mat["uv_offset"]
                coordinates[:, 1] *= -1
                tri[:, 3:] = coordinates[:, [(2, 1), (0, 2), (0, 1)][axis]]
                if axis == 0:
                    tri[:, 3] *= -1
            elif cylindrical:
                if abs(n[1]) > 0.99 * np.linalg.norm(n):
                    tri[:,3:] = tri[:,[0,2]] / repeat
                else:
                    # Godot's cylinder atlas dedicates half the texture height
                    # to the side. Convert its angular UV to physical metres.
                    tri[:,3:] *= [turns, 2 * extent[1] / repeat[1]]
            else:
                tri[:,3:]*=mat.get("uv_scale",[1,1])[:2]
                tri[:,3:]+=mat.get("uv_offset",[0,0])[:2]
            if metric_repeat and not cylindrical:
                metric_tile_uv(tri,metric_repeat,chart_origins)
            cell=tuple(np.floor(tri[:,:3].mean(axis=0)/16).astype(int)) if keypath=="world" else ()
            if path == "port_cube/cube/button/button" and n[1] > .99*np.linalg.norm(n):
                tri=button_face(tri,transforms[path+"/icon"],tint,source,out)
                grouped[keypath,(255,255,255,255),179,cell].append(tri)
            else:
                grouped[keypath,tuple(tint),tex,cell].append(tri)
    for (path,tint,tex,_),triangles in grouped.items():
        vertices={}
        faces=[]
        for tri in triangles:
            keys=[tuple(np.round(v[:3],6)) for v in tri]
            if faces and (len(vertices)+len(set(keys)-vertices.keys())>96 or len(faces)==160):
                yield path,tint,tex,vertices,faces
                vertices={};faces=[]
            indices=[vertices.setdefault(k,len(vertices)) for k in keys]
            faces.append((indices,tri[:,3:].flatten()))
        if faces:yield path,tint,tex,vertices,faces


def packed(s):
    b=s.encode("utf-8")
    return struct.pack("<H",len(b))+b


def quaternion(matrix):
    from scipy.spatial.transform import Rotation
    return Rotation.from_matrix(matrix).as_quat()


def write_presentation(f, style, nodes):
    transforms = {n["path"]: n["transform"] for n in nodes}
    def frame(value, half):
        basis = np.array(transforms[value] if isinstance(value, str) else value, dtype=float)
        basis[:2] *= np.array(half)[:,None]
        return basis.flatten()
    gates = []
    for spec in style.get("portals", []):
        sphere = "sphere" in spec
        a,b = spec["sphere" if sphere else "pair"]
        half = spec.get("half", [1,1])
        pairs = [(a,b)] if sphere else [(a,b),(b,a)]
        for src,dst in pairs:
            gates.append((sphere,spec.get("enabled",True),frame(src,half),frame(dst,half)))
    sky_color = style.get("sky_color",[166,166,166])
    fog_color = style.get("fog_color",sky_color)
    f.write(struct.pack("<i3Bx3BxfffI",style["sky"],*sky_color,*fog_color,style.get("fog_end",0),
                        0.69,style.get("diffuse_fill",0),len(gates)))
    for sphere,enabled,src,dst in gates:
        f.write(struct.pack("<II24f",sphere,enabled,*src,*dst))
    lights = [n for n in nodes if n["type"] in ("OmniLight3D", "SpotLight3D")]
    f.write(struct.pack("<I", len(lights)))
    for n in lights:
        pose = np.array(n["transform"])
        axis = -pose[2] / np.linalg.norm(pose[2])
        # OL's lamps use inverse-square attenuation and a filmic display curve.
        # Calibrate their exposure per environment without moving the source.
        intensity = np.array(n["color"]) ** 2.2 * n["energy"] * style.get("punctual_gain", 1)
        cutoff = np.cos(np.deg2rad(n["angle"])) if "angle" in n else -1.
        f.write(struct.pack("<11f", *pose[3], *axis, *intensity, n["range"], cutoff))


for name in LEVELS:
    items=data[name]
    surfaces=items["surfaces"]
    nodes=items["nodes"]
    meshes=list(mesh_parts(name,surfaces,nodes))
    boxes=[]
    collision=[]
    for _,ss in itertools.groupby((s for s in surfaces if s["csg"]),key=lambda s:s["path"]):
        faces=[v for s in ss for v in s["faces"]]
        tris=np.array(faces)[:,:3].reshape(-1,3,3)
        normals=np.cross(tris[:,1]-tris[:,0],tris[:,2]-tris[:,0])
        lengths=np.linalg.norm(normals,axis=1)
        planar=np.max(abs(normals),axis=1) >= lengths*0.999999
        if all(planar): boxes.extend(columns(faces))
        else: collision.extend(tris[lengths > 1e-7])
    for n in nodes:
        if n.get("static_collision"):
            b=np.array(n["transform"][:3]).T
            size=np.array(n["box"])*np.linalg.norm(b,axis=0)
            boxes.append((n["transform"][3],size,quaternion(b/np.linalg.norm(b,axis=0))))
    with (out/(name+".sx")).open("wb") as f:
        f.write(b"SX03"+struct.pack("<IIII",len(meshes),len(boxes),len(nodes),len(collision)))
        for path,color,tex,vertices,faces in meshes:
            f.write(packed(path)+struct.pack("<4BHHH",*color,tex,len(vertices),len(faces)))
            for p in vertices:f.write(struct.pack("<3f",*p))
            for ids,uv in faces:f.write(struct.pack("<3H6f",*ids,*uv))
        for pos,size,quat in boxes:f.write(struct.pack("<10f",*pos,*size,*quat))
        for n in nodes:f.write(packed(n["path"])+struct.pack("<12f",*sum(n["transform"],[])))
        for tri in collision:f.write(struct.pack("<9f",*tri[[0,2,1]].flatten()))
        write_presentation(f,presentation["rooms"][name],nodes)
    print(name,len(meshes),"mesh batches,",len(boxes),"collision boxes")
shutil.copyfile(source / "LICENSE",out/"LICENSE.txt")

# Ball and Cube use default.gdshader, which only reads albedo RGB. Discard
# alpha before resampling so the solid prop faces remain visible and pickable.
# Other materials using the same source image retain their cutouts.
for path,id_ in inventory_images.items():
    material_image(path, opaque=True).save(out/f"tex{id_}.png",optimize=True)

for i,p in enumerate(sorted((source/"lvl/env/skybox").glob("*.png"))):
    image = Image.open(p).convert("RGB")
    image.thumbnail((1024,512),Image.Resampling.LANCZOS)
    image.save(out/f"sky{i}.png",optimize=True)
    if p.name == "nebula.png":
        # The compatibility renderer applies background_energy_multiplier
        # directly to the LDR panorama. The panorama's azimuth origin is
        # one quarter of a turn ahead of OL's.
        panorama = np.roll(np.asarray(image), round(image.width / 4), axis=1)
        Image.fromarray(np.rint(panorama * .25).astype(np.uint8)).save(out/"tex139.png", optimize=True)
    print("sky",180+i,p.name)

from scipy.io import wavfile
from scipy.signal import resample_poly
for p in sorted((source/"snd").rglob("*.wav")):
    name=p.relative_to(source/"snd").with_suffix("").as_posix().replace("/","_")
    rate,samples=wavfile.read(p)
    if np.issubdtype(samples.dtype,np.unsignedinteger): samples=samples.astype(float)-128.0
    if np.issubdtype(samples.dtype,np.floating): samples=samples*32767.0 if abs(samples).max()<=1.0 else samples
    elif samples.dtype.itemsize>2: samples=samples.astype(float)/(2**(samples.dtype.itemsize*8-16))
    samples=samples.astype(float)
    if samples.ndim>1: samples=samples.mean(axis=1)
    samples=resample_poly(samples,22050,rate)
    wavfile.write(out/(name+".wav"),22050,np.clip(samples,-32768,32767).astype(np.int16))
