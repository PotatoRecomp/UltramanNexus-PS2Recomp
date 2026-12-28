"""Check a 3D character model and pack it as an Ultraman Nexus mod ZIP. Needs only Python 3.8+."""
import argparse
import hashlib
import json
import os
import re
import struct
import sys
import tempfile
import urllib.parse
import zipfile
from pathlib import Path, PurePosixPath

CHARACTERS = {
    "aps": "Nexus Anphans", "jns": "Nexus Junis", "blu": "Nexus Junis Blue", "nxj": "The Next", "noa": "Noa",
    "zag": "Dark Zagi", "fst": "Dark Faust", "mst": "Dark Mephisto", "twi": "Dark Mephisto Zwei",
}
DETAIL = {"Low": 10000, "Medium": 16000, "High": 25000, "Full": 60000}
MODELS = (".glb", ".gltf", ".vrm", ".fbx", ".obj", ".pmx", ".mesh", ".xps", ".mesh.ascii")
IMAGES = (".png", ".jpg", ".jpeg", ".tga", ".bmp", ".dds")
BAD_IMAGES = (".webp", ".ktx", ".ktx2", ".basis", ".tif", ".tiff", ".exr", ".avif")
NOTES = re.compile(r"(read.?me|licen[cs]e|credit|terms|rules)", re.I)
MAX_FILE = 512 << 20
MAX_TOTAL = 1 << 30
BODY = ["upper arm L", "forearm L", "hand L", "upper arm R", "forearm R", "hand R",
        "thigh L", "knee L", "foot L", "thigh R", "knee R", "foot R"]


class ModError(Exception):
    pass


def has(text, *words):
    return any(w in text for w in words)


JAPANESE = {"腕": "upper arm", "ひじ": "forearm", "手首": "hand", "足": "thigh", "ひざ": "knee", "足首": "foot",
            "足D": "thigh", "ひざD": "knee", "足首D": "foot"}


def bone_part(name):
    """Same naming rules as src/mods/rig.cpp, limited to the bones the game must find."""
    if name in ("首", "頭"):
        return "head"
    if name[:1] in ("左", "右"):
        part = JAPANESE.get(name[1:])
        return f"{part} {'L' if name[0] == '左' else 'R'}" if part else None
    s = " " + re.sub(r"[_.\-:|]", " ", re.sub(r"([a-z])([A-Z])", r"\1 \2", name)).lower() + " "
    if has(s, " ik", "twist", "roll", " adj", "unused", "helper", "pole", "target", " end ", "nub", "ctrl", "control",
           "skirt", "hair", "breast", "bust", "boob", "eye", "jaw", "tongue", "teeth", "lip", " ear", "socket", "attach",
           "weapon", "mch ", "org ", "metacarpal", "carpal", " palm", "holster", "butt", "tail", "wing", "cape"):
        return None
    left, right = has(s, " left", " l ", "left "), has(s, " right", " r ", "right ")
    if left == right:
        if has(s, "pelvis", "hips", " hip "):
            return None
        return "head" if has(s, "neck", "head") else None
    side = " R" if right else " L"
    if has(s, "thumb", "index", "middle", "mid ", "ring", "pinky", "little", "pinkie", "finger", "clavicle", "collar"):
        return None
    if has(s, "shoulder 2"):
        return "upper arm" + side
    if has(s, "shoulder"):
        return None
    if has(s, "forearm", "fore arm", "lowerarm", "lower arm", "elbow"):
        return "forearm" + side
    if has(s, "upperarm", "upper arm"):
        return "upper arm" + side
    if has(s, "hand", "wrist"):
        return "hand" + side
    if has(s, "toe", " ball"):
        return None
    if has(s, "foot", "ankle"):
        return "foot" + side
    if has(s, "thigh", "upleg", "up leg", "upperleg", "upper leg"):
        return "thigh" + side
    if has(s, "knee", "calf", "shin", "lowerleg", "lower leg"):
        return "knee" + side
    if has(s, " arm"):
        return "upper arm" + side
    if has(s, " leg"):
        return "knee" + side
    return None


class Info:
    def __init__(self):
        self.triangles = None
        self.bones = []
        self.textures = []
        self.extra = []
        self.embedded = 0
        self.size = None
        self.problems = []
        self.warnings = []


class Reader:
    def __init__(self, data, at=0):
        self.data, self.at = data, at

    def get(self, fmt):
        v = struct.unpack_from("<" + fmt, self.data, self.at)
        self.at += struct.calcsize("<" + fmt)
        return v if len(v) > 1 else v[0]

    def skip(self, n):
        self.at += n
        if self.at > len(self.data):
            raise ValueError("file ends too early")

    def bytes(self, n):
        self.skip(n)
        return self.data[self.at - n:self.at]


def base_name(path):
    return re.split(r"[\\/]", path)[-1]


def read_gltf(path, data):
    info = Info()
    if data[:4] == b"glTF":
        length = struct.unpack_from("<I", data, 12)[0]
        doc = json.loads(data[20:20 + length])
    else:
        doc = json.loads(data)
    needed = set(doc.get("extensionsRequired", []))
    for ext in ("KHR_draco_mesh_compression", "EXT_meshopt_compression", "KHR_texture_basisu"):
        if ext in needed:
            info.problems.append(f"Uses {ext}. Export it again without compression.")
    for buf in doc.get("buffers", []):
        uri = buf.get("uri")
        if uri and not uri.startswith("data:"):
            info.extra.append(urllib.parse.unquote(uri))
    nodes, accessors = doc.get("nodes", []), doc.get("accessors", [])
    joints = {j for s in doc.get("skins", []) for j in s.get("joints", [])}
    info.bones = [nodes[j].get("name", "") for j in sorted(joints)]
    images, textures = doc.get("images", []), doc.get("textures", [])
    used = set()
    for mat in doc.get("materials", []):
        pbr = mat.get("pbrMetallicRoughness", {})
        tex = pbr.get("baseColorTexture") or mat.get("extensions", {}).get(
            "KHR_materials_pbrSpecularGlossiness", {}).get("diffuseTexture")
        if tex:
            source = textures[tex["index"]].get("source")
            if source is None:
                info.problems.append("A texture is WebP or KTX. Export it again with PNG or JPEG textures.")
            else:
                used.add(source)
    for i in used:
        img = images[i]
        if img.get("mimeType") in ("image/webp", "image/ktx2"):
            info.problems.append("A texture is WebP or KTX. Export it again with PNG or JPEG textures.")
        if "bufferView" in img or img.get("uri", "").startswith("data:"):
            info.embedded += 1
        elif img.get("uri"):
            info.textures.append(urllib.parse.unquote(img["uri"]))

    def local(n):
        if "matrix" in n:
            m = n["matrix"]
            return [[m[c * 4 + r] for c in range(4)] for r in range(4)]
        x, y, z, w = n.get("rotation", (0, 0, 0, 1))
        s, t = n.get("scale", (1, 1, 1)), n.get("translation", (0, 0, 0))
        rot = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
               [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
               [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
        return [[rot[r][c] * s[c] for c in range(3)] + [t[r]] for r in range(3)] + [[0, 0, 0, 1]]

    parent = {c: i for i, n in enumerate(nodes) for c in n.get("children", [])}
    tris, points = 0, []
    for i, node in enumerate(nodes):
        if "mesh" not in node:
            continue
        world, at, guard = local(node), i, 0
        while at in parent and guard < 1024:
            at, guard = parent[at], guard + 1
            up = local(nodes[at])
            world = [[sum(up[r][k] * world[k][c] for k in range(4)) for c in range(4)] for r in range(4)]
        for prim in doc["meshes"][node["mesh"]].get("primitives", []):
            mode = prim.get("mode", 4)
            if mode not in (4, 5) or "POSITION" not in prim.get("attributes", {}):
                continue
            pos = accessors[prim["attributes"]["POSITION"]]
            count = accessors[prim["indices"]]["count"] if "indices" in prim else pos["count"]
            tris += count // 3 if mode == 4 else max(count - 2, 0)
            if "min" in pos and "max" in pos:
                lo, hi = pos["min"], pos["max"]
                for k in range(8):
                    p = [hi[a] if k >> a & 1 else lo[a] for a in range(3)] + [1]
                    points.append([sum(world[r][c] * p[c] for c in range(4)) for r in range(3)])
    info.triangles = tris
    if points:
        info.size = [max(p[a] for p in points) - min(p[a] for p in points) for a in range(3)]
    return info


def read_obj(path, data):
    info = Info()
    tris, lo, hi = 0, [float("inf")] * 3, [float("-inf")] * 3
    for line in data.decode("utf-8", "replace").splitlines():
        if line.startswith("v "):
            p = [float(x) for x in line.split()[1:4]]
            lo, hi = [min(a, b) for a, b in zip(lo, p)], [max(a, b) for a, b in zip(hi, p)]
        elif line.startswith("f "):
            tris += max(len(line.split()) - 3, 0)
        elif line.startswith("mtllib "):
            info.extra.append(line[7:].strip())
    info.triangles = tris
    if tris:
        info.size = [b - a for a, b in zip(lo, hi)]
    for name in info.extra:
        mtl = path.parent / base_name(name)
        if mtl.is_file():
            for line in mtl.read_text("utf-8", "replace").splitlines():
                if line.strip().lower().startswith("map_kd "):
                    info.textures.append(line.strip()[7:].strip())
    return info


def read_pmx(path, data):
    info = Info()
    if data[:4] != b"PMX ":
        raise ValueError("not a PMX file (old PMD files must be converted to PMX)")
    r = Reader(data, 8)
    head = list(r.bytes(r.get("B")))
    code = "utf-8" if head[0] == 1 else "utf-16-le"

    def text():
        return r.bytes(r.get("I")).decode(code, "replace")

    def index(size):
        return r.get({1: "b", 2: "h", 4: "i"}[size])

    for _ in range(4):
        text()
    for _ in range(r.get("I")):
        r.skip(32 + head[1] * 16)
        kind = r.get("B")
        r.skip({0: head[5], 1: head[5] * 2 + 4, 3: head[5] * 2 + 40}.get(kind, head[5] * 4 + 16) + 4)
    indices = r.get("I")
    r.skip(indices * head[2])
    names = [text() for _ in range(r.get("I"))]
    used = set()
    for _ in range(r.get("I")):
        text(), text()
        r.skip(65)
        used.add(index(head[3]))
        r.skip(head[3] + 1)
        r.skip(head[3] if r.get("B") == 0 else 1)
        text()
        r.skip(4)
    info.textures = [names[i] for i in sorted(used) if 0 <= i < len(names)]
    info.triangles = indices // 3
    for _ in range(r.get("I")):
        info.bones.append(text())
        text()
        r.skip(12 + head[5] + 4)
        flags = r.get("H")
        r.skip(head[5] if flags & 1 else 12)
        r.skip((head[5] + 4 if flags & 0x300 else 0) + (12 if flags & 0x400 else 0) + (24 if flags & 0x800 else 0) +
               (4 if flags & 0x2000 else 0))
        if flags & 0x20:
            r.skip(head[5] + 8)
            for _ in range(r.get("I")):
                r.skip(head[5])
                r.skip(24 if r.get("B") else 0)
    return info


def read_xps(path, data):
    info = Info()
    tris = 0
    if path.name.lower().endswith(".ascii"):
        lines = iter([x for x in (l.split("#")[0].strip() for l in data.decode("utf-8", "replace").splitlines()) if x])
        bones = int(next(lines).split()[0])
        for _ in range(bones):
            info.bones.append(next(lines))
            next(lines), next(lines)
        for _ in range(int(next(lines).split()[0])):
            next(lines)
            uvs, textures = int(next(lines).split()[0]), int(next(lines).split()[0])
            for t in range(textures):
                name = next(lines)
                next(lines)
                if t == 0:
                    info.textures.append(name)
            for _ in range(int(next(lines).split()[0]) * (3 + uvs + (2 if bones else 0))):
                next(lines)
            count = int(next(lines).split()[0])
            for _ in range(count):
                next(lines)
            tris += count
    else:
        r = Reader(data)

        def text():
            n = r.get("B")
            if n >= 128:
                n = n % 128 + r.get("B") * 128
            return r.bytes(n).decode("utf-8", "replace")

        major, minor, bones = 1, 0, r.get("I")
        if bones == 323232:
            major, minor = r.get("HH")
            text()
            settings = r.get("I")
            text(), text(), text()
            r.skip(settings * 4)
            bones = r.get("I")
        tangents = major < 2 or (major == 2 and minor <= 12)
        for _ in range(bones):
            info.bones.append(text())
            r.skip(14)
        for _ in range(r.get("I")):
            text()
            uvs, textures = r.get("II")
            for t in range(textures):
                name = text()
                r.skip(4)
                if t == 0:
                    info.textures.append(name)
            size = 28 + uvs * (24 if tangents else 8)
            verts = r.get("I")
            if bones and major >= 3:
                for _ in range(verts):
                    r.skip(size)
                    r.skip(r.get("H") * 6)
            else:
                r.skip(verts * (size + (24 if bones else 0)))
            count = r.get("I")
            r.skip(count * 12)
            tris += count
    info.triangles = tris
    return info


def read_fbx(path, data):
    info = Info()
    if data.startswith(b"Kaydara FBX Binary"):
        names = re.findall(rb"([^\x00-\x1f]{1,120})\x00\x01Model", data)
        files = re.findall(rb"RelativeFilenameS(....)", data, re.S)
        spots = [m.end() for m in re.finditer(rb"RelativeFilenameS....", data, re.S)]
        textures = [data[at:at + struct.unpack("<I", n)[0]] for at, n in zip(spots, files)]
        info.embedded = len(re.findall(rb"\x89PNG\r\n|\xff\xd8\xff[\xe0\xe1\xdb]", data))
    else:
        names = re.findall(rb'"Model::([^"]+)"', data)
        textures = re.findall(rb'RelativeFilename: "([^"]*)"', data)
    info.bones = [n.decode("utf-8", "replace") for n in names]
    if not info.embedded:
        info.textures = [t.decode("utf-8", "replace") for t in textures if t]
    info.warnings.append("FBX is checked only roughly here. If it fails in the game, convert it to GLB with Blender.")
    return info


def read_model(path):
    if path.stat().st_size > MAX_FILE:
        raise ModError(f"{path.name} is larger than 512 MB, too big for the game")
    data, name = path.read_bytes(), path.name.lower()
    reader = (read_gltf if name.endswith((".glb", ".gltf", ".vrm")) else read_obj if name.endswith(".obj") else
              read_pmx if name.endswith(".pmx") else read_fbx if name.endswith(".fbx") else read_xps)
    try:
        info = reader(path, data)
    except (ValueError, KeyError, IndexError, TypeError, struct.error, StopIteration) as e:
        raise ModError(f"Cannot read {path.name}: {e or 'damaged file'}")
    if info.triangles == 0:
        info.problems.append("The model has no triangles.")
    return info


def is_model(path):
    return path.name.lower().endswith(MODELS)


def find_file(root, model, wanted):
    """The game first looks where the model says, then for the same file name anywhere in the mod."""
    wanted = wanted.replace("\\", "/")
    direct = model.parent / wanted
    try:
        if direct.is_file() and root in direct.resolve().parents:
            return direct.resolve()
    except OSError:
        pass
    name = PurePosixPath(wanted)
    everything = [p for p in sorted(root.rglob("*")) if p.is_file()]
    same = [p for p in everything if p.name.lower() == name.name.lower()] or [
        p for p in everything if p.stem.lower() == name.stem.lower() and p.suffix.lower() in IMAGES]
    return same[0].resolve() if same else None


def check_image(path):
    if path.suffix.lower() in BAD_IMAGES:
        return "is not a supported image type, convert it to PNG"
    with path.open("rb") as f:
        head = f.read(148)
    if head[:4] == b"RIFF" and head[8:12] == b"WEBP":
        return "is really a WebP image, convert it to PNG"
    if head[:4] == b"DDS " and len(head) == 148 and struct.unpack_from("<I", head, 80)[0] & 4:
        code = head[84:88]
        if code == b"DX10":
            if not 70 <= struct.unpack_from("<I", head, 128)[0] <= 78:
                return "uses a DDS type the game cannot read, convert it to PNG"
        elif code not in (b"DXT1", b"DXT2", b"DXT3", b"DXT4", b"DXT5"):
            return "uses a DDS type the game cannot read, convert it to PNG"
    return None


def inspect(root, model):
    info = read_model(model)
    files = {model.resolve()}
    for name in info.extra:
        found = find_file(root, model, name)
        if found:
            files.add(found)
        elif name.lower().endswith(".mtl"):
            info.warnings.append(f"{base_name(name)} is missing, so the model has no colors or textures.")
        else:
            info.problems.append(f"{base_name(name)} is missing. It holds the model's shape.")
    missing = []
    for name in dict.fromkeys(info.textures):
        found = find_file(root, model, name)
        if not found:
            missing.append(base_name(name))
            continue
        files.add(found)
        bad = check_image(found)
        if bad:
            info.problems.append(f"{found.name} {bad}.")
    if missing:
        info.warnings.append("Missing textures: " + ", ".join(missing[:12]) + (" ..." if len(missing) > 12 else ""))
    if not info.textures and not info.embedded:
        images = [p.name for p in sorted(root.rglob("*")) if p.suffix.lower() in IMAGES + BAD_IMAGES]
        info.warnings.append("The model uses no textures, it will show plain colors." +
                             (" Images in the folder are not linked to it: " + ", ".join(images[:8]) if images else ""))
    parts = {bone_part(b) for b in info.bones}
    absent = [b for b in BODY if b not in parts]
    info.rig = "none" if len(info.bones) <= 4 else "ok" if not absent and "head" in parts else "unknown"
    if info.rig == "unknown":
        info.warnings.append("Bone names not recognized (" + ", ".join(absent or ["head"]) +
                             "). The game will guess the joints from the body shape.")
    if info.rig != "ok" and info.size:
        x, y, z = info.size
        if y < 0.7 * max(x, z):
            info.problems.append("The model does not stand upright (Y must be up). Rotate it in Blender and export again.")
        elif x < 0.35 * y:
            info.warnings.append("The arms are close to the body or the model is turned sideways. "
                                 "Without usable bones it needs a T or A pose, facing forward.")
    return info, files


def toml_text(s):
    return json.dumps(re.sub(r"[\x00-\x1f\x7f]", " ", s).strip(), ensure_ascii=False)


def report(root, model, info):
    print(f"Model: {model.relative_to(root).as_posix()}")
    print("Triangles: " + (f"{info.triangles:,}" if info.triangles is not None else "unknown"))
    print("Skeleton: " + {"ok": f"recognized ({len(info.bones)} bones)", "unknown": f"{len(info.bones)} bones, not recognized",
                          "none": "none, joints will be guessed from the body shape"}[info.rig])
    print(f"Textures: {len(set(info.textures))} files, {info.embedded} inside the model")
    for p in info.problems:
        print("PROBLEM: " + p)
    for w in info.warnings:
        print("WARNING: " + w)


def pack(root, model, info, files, args):
    if info.problems:
        raise ModError("Fix the problems above first. No mod was made.")
    name = args.name or model.name.split(".")[0]
    if not args.name and name.lower() in ("generic_item", "xps", "model", "scene", "untitled"):
        name = model.parent.name if model.parent != root else Path(args.source).resolve().stem
    safe = re.sub(r'[<>:"/\\|?*\x00-\x1f]', "_", name).strip(" .") or "Mod"
    out = Path(args.output) if args.output else Path(args.source).resolve().parent / f"{safe}.zip"
    if out.suffix.lower() != ".zip":
        raise ModError("The output name must end in .zip")
    if out.exists():
        try:
            with zipfile.ZipFile(out) as z:
                ours = "mod.toml" in z.namelist()
        except zipfile.BadZipFile:
            ours = False
        if not ours or out.resolve() == Path(args.source).resolve():
            raise ModError(f"{out} already exists and is not a mod made by this script. Choose another --output.")
    files = set(files) | {p.resolve() for p in root.rglob("*") if p.is_file() and NOTES.search(p.name) and
                          p.suffix.lower() in (".txt", ".md", ".html", ".pdf")}
    base = model.parent if all(model.parent.resolve() in p.parents for p in files) else root
    base = base.resolve()
    entries = sorted((p.relative_to(base).as_posix(), p) for p in files if p.name.lower() != "mod.toml")
    if sum(p.stat().st_size for _, p in entries) > MAX_TOTAL:
        raise ModError("The mod is larger than 1 GB, too big for the game")
    lines = ["format = 1", 'game = "SLPS-20420"', f"name = {toml_text(name)}", f"author = {toml_text(args.author)}",
             f"version = {toml_text(args.version)}", f"description = {toml_text(args.description)}",
             f'character = "{args.character}"', f"model = {toml_text(model.resolve().relative_to(base).as_posix())}",
             f'detail = "{args.detail}"', f"keep_parts = {'true' if args.keep_parts else 'false'}", "", "[files]"]
    temp = out.with_name(out.name + ".part")
    with zipfile.ZipFile(temp, "w", zipfile.ZIP_DEFLATED) as z:
        for rel, p in entries:
            data = p.read_bytes()
            z.writestr(rel, data)
            lines.append(f"{toml_text(rel)} = \"{hashlib.sha256(data).hexdigest()}\"")
        z.writestr("mod.toml", "\n".join(lines) + "\n")
    os.replace(temp, out)
    print(f"Replaces: {CHARACTERS[args.character]}")
    print(f"MOD READY: {out} ({out.stat().st_size / 1048576:.1f} MB)")


def unpack(source, target):
    total = 0
    with zipfile.ZipFile(source) as z:
        for item in z.infolist():
            name = item.filename.replace("\\", "/")
            total += item.file_size
            if name.startswith("/") or ":" in name or ".." in PurePosixPath(name).parts or total > MAX_TOTAL:
                raise ModError("This ZIP has unsafe paths or is too large")
            if item.is_dir():
                continue
            out = target / name
            out.parent.mkdir(parents=True, exist_ok=True)
            out.write_bytes(z.read(item))


def run(args, temp):
    source = Path(args.source)
    if not source.exists():
        raise ModError(f"{source} not found")
    if source.is_dir():
        root, model = source.resolve(), None
    elif is_model(source):
        root, model = source.resolve().parent, source.resolve()
    elif source.suffix.lower() == ".zip":
        unpack(source, temp)
        root, model = temp.resolve(), None
    else:
        raise ModError("Give a model file, a folder or a ZIP. Unpack 7Z and RAR files first.")
    if args.model:
        model = (root / args.model).resolve()
        if not model.is_file() or root not in model.parents or not is_model(model):
            raise ModError(f"{args.model} is not a model in this folder")
    if not model:
        found = [p.resolve() for p in sorted(root.rglob("*")) if p.is_file() and is_model(p)]
        if not found:
            raise ModError("No GLB, glTF, VRM, FBX, OBJ, PMX or XPS model here. Export .blend and .max files to GLB first.")
        if len(found) > 1:
            listing = "\n".join(f"  {p.relative_to(root).as_posix()} ({p.stat().st_size / 1048576:.1f} MB)" for p in found)
            raise ModError("Several models found. Choose one with --model:\n" + listing)
        model = found[0]
    info, files = inspect(root, model)
    report(root, model, info)
    if args.character:
        pack(root, model, info, files, args)
    elif not info.problems:
        print("OK to pack. Run again with --character.")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("source", help="model file, folder or ZIP")
    ap.add_argument("--character", choices=CHARACTERS, help="who the mod replaces; leave out to only check the model")
    ap.add_argument("--model", help="model file inside the folder or ZIP, when there are several")
    ap.add_argument("--name")
    ap.add_argument("--author", default="")
    ap.add_argument("--version", default="1.0")
    ap.add_argument("--description", default="")
    ap.add_argument("--detail", choices=DETAIL, default="Full", help="most triangles kept: " +
                    ", ".join(f"{k} {v}" for k, v in DETAIL.items()))
    ap.add_argument("--keep-parts", action="store_true", help="keep Ultraman's own eyes, chest core and arm armor")
    ap.add_argument("--output")
    args = ap.parse_args()
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding="utf-8", errors="replace")
    try:
        with tempfile.TemporaryDirectory() as temp:
            run(args, Path(temp))
    except (ModError, OSError, zipfile.BadZipFile) as e:
        sys.exit(f"ERROR: {e}")


if __name__ == "__main__":
    main()
