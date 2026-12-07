"""Simplify the source helix and project the original button marking onto its cap."""
import numpy as np
from PIL import Image
from functools import lru_cache

def spring_faces(source, transform):
    # The Blender OBJ has eight vertices per tubular ring and two cap centers.
    points = np.array([list(map(float,line.split()[1:4])) for line in
                       (source/"obj/helix.obj").read_text().splitlines() if line.startswith("v ")])
    rings = points[:-2].reshape(-1,8,3)[::2, [2,0,1,3]]
    faces=[]
    for a,b in zip(rings,rings[1:]):
        for j in range(4):
            k=(j+1)%4
            faces.extend(((a[j],b[k],a[k]),(a[j],b[j],b[k])))
    # Godot's exported triangle order is clockwise; pack.py converts it to OL.
    faces.extend(((rings[0][0],rings[0][2],rings[0][1]),(rings[0][0],rings[0][3],rings[0][2]),
                  (rings[-1][0],rings[-1][1],rings[-1][2]),(rings[-1][0],rings[-1][2],rings[-1][3])))
    xyz=np.asarray(faces).reshape(-1,3) @ np.asarray(transform[:3]) + np.asarray(transform[3])
    return np.column_stack((xyz,np.zeros((len(xyz),2)))).reshape(-1,3,5)

@lru_cache(maxsize=8)
def _button_texture(source, material, output):
    image=Image.open(source/"obj/button/icons/ivo.png").convert("RGBA")
    base=Image.new("RGB",image.size,material)
    base.paste(image,mask=image.getchannel("A"))
    base.resize((12,12),Image.Resampling.LANCZOS).save(output/"tex179.png",optimize=True)
    return np.array(image.size)

def button_face(triangle, transform, material, source, output):
    # The Godot Sprite3D floats 3 mm above the cap. Project it onto the actual
    # cap triangles so visible pixels, ray hits, and shadows use one surface.
    resolution=_button_texture(source,tuple(material[:3]),output)
    plane=np.asarray(transform)
    local=(triangle[:,:3]-plane[3])@np.linalg.inv(plane[:3])
    uv=local[:,:2]/(resolution*.01)
    triangle[:,3:]=[.5,.5]+uv*[1,-1]
    return triangle
