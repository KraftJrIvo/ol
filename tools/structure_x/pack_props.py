"""Read grabbable body instances and authored materials from Godot text scenes."""
import re
from pathlib import Path


def _sections(path):
    text = Path(path).read_text(encoding="utf-8-sig")
    for match in re.finditer(r"^\[([^\n]+)\]\s*\n([^\[]*)", text, re.MULTILINE):
        header, body = match.groups()
        fields = dict(re.findall(r'(\w+)="([^"]*)"', header))
        fields.update(re.findall(r'^([\w/]+)\s*=\s*([^\n]+)', body, re.MULTILINE))
        yield header, fields


def _tuple(text):
    return [float(x) for x in text[text.index("(") + 1:text.rindex(")")].split(",")]


def read_props(source, levels):
    props = []
    for scene, tag in enumerate(levels):
        resources = {}
        for header, node in _sections(source / "lvl" / (tag + ".tscn")):
            if header.startswith("ext_resource "):
                resources[node["id"]] = node["path"]
                continue
            instance = re.search(r'instance=ExtResource\("([^"]+)"\)', header)
            if not instance:
                continue
            prefab = source / resources[instance[1]].removeprefix("res://")
            if prefab.suffix != ".tscn":
                continue
            parts = list(_sections(prefab))
            roots = [n for h, n in parts if h.startswith("node ") and "parent" not in n and '"grabbable"' in h]
            if not roots:
                continue
            root = roots[0]
            shapes = [p for _, p in parts if p.get("type") in ("SphereShape3D", "BoxShape3D")]
            shape = shapes[0]
            radius = float(shape["radius"]) if "radius" in shape else min(_tuple(shape["size"])) / 2
            material = next((p for _, p in parts if p.get("type") == "PhysicsMaterial"), {})
            color = _tuple(node.get("color", "Color(1,0,0,1)"))
            texture = re.search(r'ExtResource\("([^"]+)"\)', node.get("texture", ""))
            parent = node["parent"]
            props.append(dict(scene=scene, tag=tag, path=node["name"] if parent=="." else parent+"/"+node["name"],
                              radius=radius, mass=float(root.get("mass",1)), friction=float(material.get("friction",1)),
                              bounce=float(material.get("bounce",0)), color=[round(255*x) for x in color],
                              texture=resources[texture[1]] if texture else ""))
    return props


def write_catalog(props, target):
    with target.open("w", encoding="utf-8", newline="\n") as out:
        out.write("OLPROPS 1\n")
        for index, prop in enumerate(props):
            out.write(f'{index} {prop["scene"]} "{prop["path"]}" {prop["radius"]} {prop["mass"]} '
                      f'{prop["friction"]} {prop["bounce"]} ' + " ".join(map(str,prop["color"])) + "\n")
