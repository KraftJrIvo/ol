"""Extract the transport device instance, collision box and destinations."""
import re

from pack_props import _sections, _tuple


def read_device(source):
    prefab = "res://scn/interactive/PortCube.tscn"
    script = (source / "src/PortCube.gd").read_text(encoding="utf-8")
    routes = re.findall(r'_destinations\[(\d+)\] = \["(\w+)", Vector3\(([^)]+)\)\]', script)
    rest = float(re.search(r"const POS_Y = ([\d.]+)", script)[1])
    height = float(re.search(r"_port_pos\.y = [^\n]+ \+ ([\d.]+)", script)[1])
    box = next(n for _, n in _sections(source / prefab.removeprefix("res://")) if n.get("type") == "BoxShape3D")
    half = " ".join(f"{length / 2:g}" for length in _tuple(box["size"]))
    for _, tag, _ in routes:
        sections = list(_sections(source / "lvl" / (tag + ".tscn")))
        resource_id = next((n["id"] for _, n in sections if n.get("path") == prefab), None)
        for header, node in sections:
            if resource_id and f'instance=ExtResource("{resource_id}")' in header:
                root = node["name"] if node["parent"] == "." else node["parent"] + "/" + node["name"]
                lines = ["OLROUTES 1", f"device {tag} {root} transport {half} {rest:g} {height:g}"]
                lines.extend(f"route {code} {room} " + coords.replace(",", "") for code, room, coords in routes)
                return root, "\n".join(lines) + "\n"
    raise ValueError("transport device prefab has no instance in the routed rooms")
