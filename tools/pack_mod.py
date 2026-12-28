import argparse
import hashlib
import sys
import tomllib
import zipfile
from pathlib import Path

CHARACTERS = {"aps", "jns", "blu", "nxj", "noa", "zag", "fst", "mst", "twi"}


def main():
    ap = argparse.ArgumentParser(description="Pack a mod folder with a mod.toml into a ZIP with SHA-256 checksums.")
    ap.add_argument("folder", type=Path)
    ap.add_argument("-o", "--output", type=Path)
    args = ap.parse_args()

    folder = args.folder.resolve()
    manifest = folder / "mod.toml"
    if not manifest.is_file():
        sys.exit(f"{manifest} not found")
    output = (args.output or folder.with_name(folder.name + ".zip")).resolve()
    if output.is_relative_to(folder):
        sys.exit("Save the ZIP outside the mod folder")

    text = manifest.read_text(encoding="utf-8-sig")
    try:
        meta = tomllib.loads(text)
    except tomllib.TOMLDecodeError as e:
        sys.exit(f"mod.toml: {e}")
    if "files" in meta:
        sys.exit("Remove [files] from mod.toml, this script writes it")
    if meta.get("character") not in CHARACTERS:
        sys.exit("mod.toml: character must be one of " + ", ".join(sorted(CHARACTERS)))
    if not meta.get("model") or not (folder / meta["model"]).is_file():
        sys.exit("mod.toml: model must name a file in the folder")

    files = {p.relative_to(folder).as_posix(): p for p in sorted(folder.rglob("*")) if p.is_file() and p != manifest}
    lines = [text.rstrip(), "", "[files]"]
    with zipfile.ZipFile(output, "w", zipfile.ZIP_DEFLATED) as z:
        for name, path in files.items():
            data = path.read_bytes()
            z.writestr(name, data)
            lines.append(f"'{name}' = '{hashlib.sha256(data).hexdigest()}'" if "'" not in name else
                         f'"{name}" = "{hashlib.sha256(data).hexdigest()}"')
        z.writestr("mod.toml", "\n".join(lines) + "\n")
    print(f"{output} ({len(files)} files)")


if __name__ == "__main__":
    main()
