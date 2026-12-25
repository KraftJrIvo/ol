"""Package an OL Linux x86_64 release and, optionally, its Steam build."""
import argparse
import gzip
import hashlib
from pathlib import Path
import re
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[1]
CHECKSUMS = "SHA256SUMS-linux-x86_64.txt"


def check_elf(path):
    with path.open("rb") as stream:
        header = stream.read(20)
    # ELF64, little endian, EM_X86_64. PIE executables and shared libraries are both ET_DYN.
    if header[:6] != b"\x7fELF\x02\x01" or header[18:20] != b"\x3e\x00":
        raise ValueError(f"Expected an x86_64 ELF binary at {path}")


def package(output, name, files):
    archive = output / f"{name}.tar.gz"
    # Ignore the build machine's ownership, timestamps, umask and gzip filename.
    with archive.open("wb") as raw, gzip.GzipFile(filename="", fileobj=raw, mode="wb", mtime=0, compresslevel=9) as gz:
        with tarfile.open(fileobj=gz, mode="w|", format=tarfile.USTAR_FORMAT) as tar:
            for directory in (name, f"{name}/docs", f"{name}/docs/licenses"):
                entry = tarfile.TarInfo(directory)
                entry.type, entry.mode = tarfile.DIRTYPE, 0o755
                tar.addfile(entry)
            for dest, (source, mode) in sorted(files.items()):
                entry = tarfile.TarInfo(f"{name}/{dest}")
                entry.size = source.stat().st_size
                entry.mode = mode
                with source.open("rb") as stream:
                    tar.addfile(entry, stream)
    return archive


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--version", required=True)
    parser.add_argument("--standalone", type=Path, required=True, metavar="OL")
    parser.add_argument("--steam", type=Path, metavar="OL", help="Steam executable beside libsteam_api.so and steam_appid.txt")
    parser.add_argument("--raylib-license", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if not re.fullmatch(r"[a-zA-Z0-9][a-zA-Z0-9._+-]*", args.version):
        parser.error("version must be a filename component")
    check_elf(args.standalone)
    name = f"ol-{args.version}-linux-x86_64"
    shared = {f"docs/licenses/{p.name}": (p, 0o644) for p in (ROOT / "docs/licenses").iterdir() if p.is_file()}
    shared["docs/licenses/raylib.txt"] = (args.raylib_license, 0o644)
    shared["docs/studio.md"] = (ROOT / "docs/studio.md", 0o644)
    shared["docs/interactive-worlds.md"] = (ROOT / "docs/interactive-worlds.md", 0o644)
    shared["README.md"] = (ROOT / "README.md", 0o644)
    variants = {name: {**shared, "ol": (args.standalone, 0o755)}}
    if args.steam:
        lib = args.steam.parent / "libsteam_api.so"
        appid = args.steam.parent / "steam_appid.txt"
        check_elf(args.steam)
        check_elf(lib)
        if appid.read_text(encoding="ascii").strip() != "480":
            parser.error(f"expected development app ID 480 in {appid}")
        variants[name + "-steam"] = {**shared, "ol": (args.steam, 0o755),
                                     "libsteam_api.so": (lib, 0o644), "steam_appid.txt": (appid, 0o644)}
    args.output.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory(dir=args.output) as temp:
        work = Path(temp)
        artifacts = [package(work, name, files) for name, files in variants.items()]
        with (work / CHECKSUMS).open("w", encoding="ascii", newline="\n") as manifest:
            for artifact in artifacts:
                digest = hashlib.sha256()
                with artifact.open("rb") as stream:
                    for chunk in iter(lambda: stream.read(1024 * 1024), b""):
                        digest.update(chunk)
                manifest.write(f"{digest.hexdigest()}  {artifact.name}\n")
        for path in [*artifacts, work / CHECKSUMS]:
            path.replace(args.output / path.name)
            print(path.name)


if __name__ == "__main__":
    main()
