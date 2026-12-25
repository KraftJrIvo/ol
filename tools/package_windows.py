"""Package both Release builds with their app-local Windows runtimes."""
import argparse
import hashlib
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED

ROOT = Path(__file__).resolve().parents[1]
CRT = ("msvcp140.dll", "vcruntime140.dll", "vcruntime140_1.dll")


def package(args, executable, steam):
    files = {"ol.exe": executable, "README.md": ROOT / "README.md",
             "docs/licenses/raylib.txt": args.raylib_license}
    files["docs/studio.md"] = ROOT / "docs/studio.md"
    files["docs/interactive-worlds.md"] = ROOT / "docs/interactive-worlds.md"
    files.update({f"docs/licenses/{p.name}": p for p in (ROOT / "docs/licenses").iterdir() if p.is_file()})
    files.update({name: args.crt / name for name in CRT})
    if steam:
        for name in ("steam_api64.dll", "steam_appid.txt"):
            files[name] = executable.parent / name
    for path in files.values():
        if not path.is_file():
            raise FileNotFoundError(path)
    suffix = "-steam" if steam else ""
    output = args.output / f"ol-{args.version}-windows-x64{suffix}.zip"
    with ZipFile(output, "w", compression=ZIP_DEFLATED, compresslevel=9) as archive:
        for name, path in sorted(files.items()):
            archive.write(path, name)
    with ZipFile(output) as archive:
        error = archive.testzip()
        if error or set(archive.namelist()) != set(files):
            raise ValueError(f"Archive verification failed for {error or output}")
    return output


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("standalone", "steam", "crt", "raylib-license", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--version", required=True)
    args = parser.parse_args()
    args.output.mkdir(exist_ok=True, parents=True)
    artifacts = [package(args, args.standalone, False), package(args, args.steam, True)]
    hashes = []
    for path in artifacts:
        digest = hashlib.sha256(path.read_bytes()).hexdigest()
        hashes.append(f"{digest}  {path.name}")
        print(f"{path.name}  {path.stat().st_size:,} bytes")
    (args.output / "SHA256SUMS.txt").write_text("\n".join(hashes) + "\n", encoding="ascii")


if __name__ == "__main__":
    main()
