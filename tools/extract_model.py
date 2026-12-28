import io
import json
import os
import struct
import sys
import zlib

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DISC = os.path.join(ROOT, "assets", "Ultraman Nexus.bin")


def read_disc(path):
    raw = np.memmap(path, np.uint8, "r")
    raw = raw[: len(raw) // 2352 * 2352].reshape(-1, 2352)

    def read(lba, size):
        return raw[lba : lba + (size + 2047) // 2048, 24:2072].tobytes()[:size]

    pvd = read(16, 2048)
    lba, size = struct.unpack_from("<I4xI", pvd, 158)
    root = read(lba, size)
    at = root.index(b"NEXUS.BIN;1") - 33
    lba, size = struct.unpack_from("<I4xI", root, at + 2)
    return read(lba, size)


def pack_entries(pack):
    table, count = struct.unpack_from("<II", pack, 4)
    for i in range(count):
        e = pack[table + 64 * i : table + 64 * i + 64]
        offset, size = struct.unpack_from("<II", e, 56)
        yield e[:55].split(b"\0")[0].decode("latin1"), e[55], offset, size


def pack_read(pack, name):
    for n, packed, offset, size in pack_entries(pack):
        if n == name:
            data = pack[offset : offset + size]
            if not packed:
                return data
            out = zlib.decompressobj(-15).decompress(data[8:])
            if len(out) != struct.unpack_from(">I", data)[0]:
                raise ValueError(f"{name}: unpacked size does not match")
            return out
    raise KeyError(name)


def chunks(d, a, z):
    while a + 12 <= z:
        t, s, _ = struct.unpack_from("<III", d, a)
        yield t, a + 12, s
        a += 12 + s


def children(d, chunk):
    return list(chunks(d, chunk[1], chunk[1] + chunk[2]))


def cstr(d, chunk):
    return d[chunk[1] : chunk[1] + chunk[2]].split(b"\0")[0].decode("latin1")


def swizzle_tables():
    row = np.array([0, 2, 8, 10, 16, 18, 24, 26])
    row = np.concatenate([row, row + 1])
    c16 = np.concatenate([np.stack([row, row + 4]) + 32 * c for c in range(4)])
    a = np.array([0, 8, 32, 40])
    b = a + 64

    def line(x, y, add):
        return np.concatenate([np.concatenate([x, y]) + 2 * k for k in range(4)]) + add

    even = np.stack([line(a, b, 0), line(a, b, 16), line(b, a, 1), line(b, a, 17)])
    odd = np.stack([line(b, a, 0), line(b, a, 16), line(a, b, 1), line(a, b, 17)])
    c4 = np.concatenate([even, odd + 128, even + 256, odd + 384])
    return c16, c4


C16, C4 = swizzle_tables()


def decode_texture(d, native):
    c = children(d, native)
    name = cstr(d, c[1])
    head, body = children(d, c[3])
    w, h, depth, _ = struct.unpack_from("<4I", d, head[1])
    texels, _ = struct.unpack_from("<2I", d, head[1] + 48)
    if depth != 4:
        raise ValueError(f"{name}: depth {depth} not supported")
    up = np.frombuffer(d, "<u2", w * h // 4, body[1] + 80).reshape(h // 2, w // 2)
    index = np.zeros((h, w), np.uint8)
    for y in range(0, h, 16):
        for x in range(0, w, 32):
            block = np.zeros(128, "<u2")
            block[C16] = up[y // 2 : y // 2 + 8, x // 2 : x // 2 + 16]
            raw = block.view(np.uint8)
            nib = np.stack([raw & 15, raw >> 4], 1).ravel()
            index[y : y + 16, x : x + 32] = nib[C4]
    pal = np.frombuffer(d, np.uint8, 64, body[1] + texels + 80).reshape(16, 4).copy()
    pal[:, 3] = np.minimum(pal[:, 3].astype(int) * 255 // 128, 255)
    return name, Image.fromarray(pal[index], "RGBA")


def read_clump(d, clump):
    c = children(d, clump)
    frame_struct = children(d, next(x for x in c if x[0] == 0xE))[0]
    count = struct.unpack_from("<I", d, frame_struct[1])[0]
    world = []
    for i in range(count):
        v = struct.unpack_from("<12fiI", d, frame_struct[1] + 4 + 56 * i)
        m = np.eye(4)
        m[:, :3] = np.array(v[:12]).reshape(4, 3)
        world.append(m @ world[v[12]] if v[12] >= 0 else m)
    geoms = [x for x in children(d, next(x for x in c if x[0] == 0x1A)) if x[0] == 0xF]
    parts = []
    for atomic in (x for x in c if x[0] == 0x14):
        frame, gi = struct.unpack_from("<2I", d, atomic[1] + 12)
        g = children(d, geoms[gi])
        p = g[0][1]
        flags, nt, nv, _ = struct.unpack_from("<4I", d, p)
        p += 16 + (4 * nv if flags & 8 else 0)
        uv = np.frombuffer(d, "<f4", nv * 2, p).reshape(nv, 2)
        p += 8 * nv * ((flags >> 16) & 255)
        t = np.frombuffer(d, "<u2", nt * 4, p).reshape(nt, 4)
        p += 8 * nt + 24
        pos = np.frombuffer(d, "<f4", nv * 3, p).reshape(nv, 3)
        nrm = np.frombuffer(d, "<f4", nv * 3, p + 12 * nv).reshape(nv, 3)
        m = world[frame]
        mats = []
        for mat in (x for x in children(d, g[1]) if x[0] == 7):
            mc = children(d, mat)
            tex = next((x for x in mc if x[0] == 6), None)
            mats.append(cstr(d, children(d, tex)[1]) if tex else None)
        parts.append(
            dict(
                pos=(pos @ m[:3, :3] + m[3, :3]).astype("<f4"),
                nrm=(nrm @ m[:3, :3]).astype("<f4"),
                uv=uv.astype("<f4"),
                tri=t[:, [1, 0, 3]].astype("<u4"),
                mat=t[:, 2],
                names=mats,
            )
        )
    return parts


def write_glb(path, parts, textures):
    blob = bytearray()
    views, acc, prims, mats, images = [], [], [], [], []

    def view(data):
        while len(blob) % 4:
            blob.append(0)
        views.append(dict(buffer=0, byteOffset=len(blob), byteLength=len(data)))
        blob.extend(data)
        return len(views) - 1

    def accessor(a, ctype, kind, **extra):
        acc.append(dict(bufferView=view(a.tobytes()), componentType=ctype, count=len(a), type=kind, **extra))
        return len(acc) - 1

    slot = {}
    for name, img in textures.items():
        buf = io.BytesIO()
        img.save(buf, "PNG")
        slot[name] = len(images)
        images.append(dict(name=name, mimeType="image/png", bufferView=view(buf.getvalue())))
        opaque = np.asarray(img)[..., 3].min() > 250
        mats.append(
            dict(
                name=name,
                doubleSided=True,
                alphaMode="OPAQUE" if opaque else "BLEND",
                pbrMetallicRoughness=dict(
                    baseColorTexture=dict(index=slot[name]), metallicFactor=0, roughnessFactor=0.6
                ),
            )
        )
    for p in parts:
        lo, hi = p["pos"].min(0).tolist(), p["pos"].max(0).tolist()
        attr = dict(
            POSITION=accessor(p["pos"], 5126, "VEC3", min=lo, max=hi),
            NORMAL=accessor(p["nrm"], 5126, "VEC3"),
            TEXCOORD_0=accessor(p["uv"], 5126, "VEC2"),
        )
        for i, name in enumerate(p["names"]):
            tri = p["tri"][p["mat"] == i]
            if len(tri):
                prim = dict(attributes=attr, indices=accessor(tri.ravel(), 5125, "SCALAR"))
                if name in slot:
                    prim["material"] = slot[name]
                prims.append(prim)
    while len(blob) % 4:
        blob.append(0)
    doc = dict(
        asset=dict(version="2.0"),
        scene=0,
        scenes=[dict(nodes=[0])],
        nodes=[dict(mesh=0)],
        meshes=[dict(primitives=prims)],
        materials=mats,
        textures=[dict(source=i) for i in range(len(images))],
        images=images,
        accessors=acc,
        bufferViews=views,
        buffers=[dict(byteLength=len(blob))],
    )
    js = json.dumps(doc).encode()
    js += b" " * (-len(js) % 4)
    with open(path, "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, 28 + len(js) + len(blob)))
        f.write(struct.pack("<I4s", len(js), b"JSON") + js)
        f.write(struct.pack("<I4s", len(blob), b"BIN\0") + blob)


def render(parts, textures, yaw, w=1000, h=1600):
    allp = np.concatenate([p["pos"] for p in parts])
    mid = (allp.min(0) + allp.max(0)) / 2
    r = np.array([[np.cos(yaw), 0, -np.sin(yaw)], [0, 1, 0], [np.sin(yaw), 0, np.cos(yaw)]])
    span = allp.max(0) - allp.min(0)
    scale = min(h * 0.94 / span[1], w * 0.94 / max(span[0], span[2]))
    color = np.full((h, w, 3), 58.0)
    depth = np.full((h, w), -1e9)
    light = np.array([0.35, 0.5, 0.8])
    light /= np.linalg.norm(light)
    for p in parts:
        v = (p["pos"] - mid) @ r.T
        n = p["nrm"] @ r.T
        s = np.stack([w / 2 + v[:, 0] * scale, h / 2 - v[:, 1] * scale], 1)
        for tri, m in zip(p["tri"], p["mat"]):
            a, b, c = s[tri]
            x0, y0 = np.maximum(np.floor(np.minimum(np.minimum(a, b), c)), 0).astype(int)
            x1, y1 = np.ceil(np.maximum(np.maximum(a, b), c)).astype(int) + 1
            area = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])
            if abs(area) < 1e-9:
                continue
            gx, gy = np.meshgrid(np.arange(x0, min(x1, w)) + 0.5, np.arange(y0, min(y1, h)) + 0.5)
            w1 = ((gx - a[0]) * (c[1] - a[1]) - (gy - a[1]) * (c[0] - a[0])) / area
            w2 = ((b[0] - a[0]) * (gy - a[1]) - (b[1] - a[1]) * (gx - a[0])) / area
            k = np.stack([1 - w1 - w2, w1, w2], -1)
            z = k @ v[tri, 2]
            ys, xs = np.nonzero((k.min(-1) >= -1e-6) & (z > depth[y0 : y0 + k.shape[0], x0 : x0 + k.shape[1]]))
            if not len(ys):
                continue
            k = k[ys, xs]
            uv = k @ p["uv"][tri]
            tex = textures.get(p["names"][m])
            if tex is None:
                texel = np.full((len(ys), 4), 255.0)
            else:
                th, tw = tex.shape[:2]
                texel = tex[
                    np.floor(uv[:, 1] * th).astype(int) % th, np.floor(uv[:, 0] * tw).astype(int) % tw
                ].astype(float)
            nn = k @ n[tri]
            nn /= np.linalg.norm(nn, axis=1, keepdims=True) + 1e-9
            shade = 0.45 + 0.65 * np.clip(nn @ light, 0, 1)
            alpha = texel[:, 3:] / 255
            Y, X = ys + y0, xs + x0
            color[Y, X] = color[Y, X] * (1 - alpha) + texel[:, :3] * shade[:, None] * alpha
            solid = alpha[:, 0] > 0.5
            depth[Y[solid], X[solid]] = z[ys, xs][solid]
    return Image.fromarray(np.clip(color, 0, 255).astype(np.uint8)).resize((w // 2, h // 2), Image.LANCZOS)


def main():
    name = sys.argv[1] if len(sys.argv) > 1 else "chara/jns/jns.rws"
    stem = os.path.splitext(os.path.basename(name))[0]
    out = os.path.join(ROOT, "out", "models", stem)
    os.makedirs(out, exist_ok=True)
    d = pack_read(read_disc(DISC), name)
    textures, parts = {}, []
    clumps = 0
    for c in chunks(d, 0, len(d)):
        whole = d[c[1] - 12 : c[1] + c[2]]
        if c[0] == 0x16:
            open(os.path.join(out, stem + ".txd"), "wb").write(whole)
            for t in children(d, c):
                if t[0] == 0x15:
                    n, img = decode_texture(d, t)
                    textures[n] = img
                    img.save(os.path.join(out, n + ".png"))
        elif c[0] == 0x10:
            suffix = f"_{clumps}" if clumps else ""
            open(os.path.join(out, stem + suffix + ".dff"), "wb").write(whole)
            if not clumps:
                parts = read_clump(d, c)
            clumps += 1
    write_glb(os.path.join(out, stem + ".glb"), parts, textures)
    tex = {n: np.asarray(i) for n, i in textures.items()}
    views = [render(parts, tex, a) for a in (0, np.pi / 4, np.pi)]
    sheet = Image.new("RGB", (sum(v.width for v in views), views[0].height))
    x = 0
    for v in views:
        sheet.paste(v, (x, 0))
        x += v.width
    sheet.save(os.path.join(out, stem + "_preview.png"))
    print(out, len(textures), "textures,", clumps, "clump,", sum(len(p["tri"]) for p in parts), "triangles")


if __name__ == "__main__":
    main()
