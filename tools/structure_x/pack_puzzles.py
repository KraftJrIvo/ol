"""Pack the Godot runtime board export into OL's versioned symbol-board resource."""
import argparse
import json
from pathlib import Path


def vector(values):
    # Preserve the same float rounding used by the original native drawings.
    return " ".join(f"{x:.8f}" for x in values)


def write_boards(data, scene):
    if not scene or not data:
        raise ValueError("Missing board scene or boards")
    lines = [f"OLBOARDS 2 {json.dumps(scene)} {len(data)}"]
    for b in data:
        flags = [b[k] for k in ("tics", "center", "show_rules", "dynamic")]
        lines.append(f'board {json.dumps(b["name"])} ' + " ".join(map(str,b["size"])) + " " +
                     f'{b["step"]:.8f} ' + " ".join(str(int(f)) for f in flags) + f' {b["panel_columns"]}')
        lines.append("origin " + vector(b["origin"]))
        lines.append(f'widths {len(b["widths"])}')
        lines.extend(f"{uid} {width:.8f}" for uid,width in b["widths"].items())
        footprints = [(uid, size) for uid, size in b["footprints"].items() if size != [1, 1]]
        lines.append(f"footprints {len(footprints)}")
        lines.extend(f"{uid} {w} {h}" for uid, (w, h) in footprints)
        lines.append(f'buttons {len(b["buttons"])}')
        lines.extend(vector(v) for v in b["buttons"])
        lines.append(f'pieces {len(b["symbols"])}')
        for (pos,uid),coord in zip(b["symbols"],b["coords"],strict=True):
            lines.append(" ".join(map(str,(*pos,uid)))+" "+vector(coord))
        lines.append(f'labels {len(b["desc"])}')
        lines.extend(f'{uid} {json.dumps(name,ensure_ascii=False)}' for uid,name in b["desc"].items())
        lines.append(f'rules {len(b["rules"])}')
        for (check_size, check, result_size, result, anchor, group), (parts, reversible), shown in zip(
                b["rules"], b["panels"], b["shown"], strict=True):
            lines.append("rule "+" ".join(map(str,(*check_size,*result_size,*anchor,group,int(reversible),
                                                   int(shown),len(parts)))))
            lines.append(" ".join(map(str,check)))
            lines.append(" ".join(map(str,result)))
            lines.extend(vector(part) for part in parts)
    return "\n".join(lines)+"\n"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("export", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    source = json.loads(args.export.read_text(encoding="utf8"))
    with args.output.open("w",encoding="utf8",newline="\n") as file:
        file.write(write_boards(source["boards"],source["scene"]))
