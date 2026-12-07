"""Compile room metadata, switch outputs and spatial audio from the authored scenes."""
import json
import re

from pack_props import _sections, _tuple


def write_rooms(source, levels, rooms, nodes_by_room, target):
    lines = ["OLROOMS 1"]
    for tag in levels:
        settings = rooms[tag]
        sections = list(_sections(source / "lvl" / (tag + ".tscn")))
        nodes = {node["path"]: node for node in nodes_by_room[tag]["nodes"]}
        scene = next(n for h, n in sections if h.startswith("node ") and "parent" not in n)
        xyz = " ".join(str(v) for v in settings.get("spawn", [0, 0, 0]))
        lines.append(f'room {tag} {json.dumps(settings["title"])} {xyz}')
        ambient = scene.get("amb_name", '""').strip('"')
        footstep = scene.get("default_step", '"default"').strip('"')
        lines.append(f'audio {footstep} {json.dumps("amb_" + ambient if ambient else "")} {scene.get("amb_vol", 1)}')
        for h, n in sections:
            if not h.startswith("node "):
                continue
            path = n["name"] if n.get("parent", ".") == "." else n["parent"] + "/" + n["name"]
            if "steps" in n:
                for child in nodes.values():
                    if child["path"].rpartition("/")[0] == path and "box" in child:
                        dims = " ".join(str(length / 2) for length in child["box"])
                        lines.append(f'zone {child["path"]} {n["steps"].strip(chr(34))} {dims}')
            signal = settings.get("indicator_values", {}).get(n.get("val_name", "").strip('"'))
            if signal and "color" in n:
                rgb = " ".join(str(round(v * 255)) for v in _tuple(n["color"])[:3])
                lines.append(f'indicator {path}/LED {signal} {rgb}')
        for name, value in settings.get("defaults", {}).items():
            lines.append(f'default {name} {value}')
        for binding in settings.get("outputs", []):
            lines.append(" ".join(map(str, binding)))
    target.write_text("\n".join(lines) + "\n", encoding="utf-8")
