import glob
import os
import re
import sys


def main() -> int:
    repo = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    src_dir = os.path.join(repo, "assets", "translations")
    out_path = os.path.join(repo, "src", "game", "translated_textures.h")

    entries = []
    for path in sorted(glob.glob(os.path.join(src_dir, "*.png"))):
        stem = os.path.splitext(os.path.basename(path))[0]
        m = re.match(r"^([0-9a-fA-F]{16})(?:_.*)?$", stem)
        if not m:
            continue
        h = m.group(1).lower()
        data = open(path, "rb").read()
        entries.append((h, os.path.basename(path), data))

    lines = [
        "#pragma once",
        "",
        "#include <cstddef>",
        "#include <cstdint>",
        "",
        "namespace nexus::translations {",
        "",
        "struct EmbeddedTexture {",
        "    uint64_t hash;",
        "    const uint8_t* png;",
        "    size_t size;",
        "};",
        "",
    ]

    for idx, (h, name, data) in enumerate(entries):
        lines.append(f"// {name} ({len(data)} bytes)")
        lines.append(f"alignas(4) inline constexpr uint8_t kTex_{idx}[] = {{")
        for off in range(0, len(data), 16):
            chunk = data[off : off + 16]
            lines.append("    " + ", ".join(f"0x{b:02x}" for b in chunk) + ",")
        lines.append("};")
        lines.append("")

    lines.append("inline constexpr EmbeddedTexture kEmbeddedTextures[] = {")
    for idx, (h, _name, data) in enumerate(entries):
        lines.append(f"    {{0x{h}ull, kTex_{idx}, sizeof(kTex_{idx})}},")
    lines.append("};")
    lines.append("")
    lines.append("}  // namespace nexus::translations")
    lines.append("")

    with open(out_path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines))
    print(f"Wrote {out_path} with {len(entries)} texture(s).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
