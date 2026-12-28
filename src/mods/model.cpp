#include "mods/model.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

#include "gpu/texture_dumper.h"

namespace mods {

float Length(Vec3 a) { return std::sqrt(Dot(a, a)); }

Vec3 Normalize(Vec3 a) {
    const float len = Length(a);
    return len > 1e-12f ? a * (1.0f / len) : Vec3{0.0f, 1.0f, 0.0f};
}

std::string Utf8(const std::filesystem::path& path) {
    const std::u8string s = path.u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}

std::filesystem::path FromUtf8(const std::string& text) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size()));
}

std::string Lower(std::string text) {
    for (char& c : text) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    }
    return text;
}

bool ReadFile(const std::filesystem::path& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return false;
    const std::streamoff size = f.tellg();
    if (size < 0 || size > (512ll << 20)) return false;
    out.resize(static_cast<size_t>(size));
    f.seekg(0);
    f.read(reinterpret_cast<char*>(out.data()), size);
    return f.gcount() == size;
}

void AddInfluence(Vertex& v, int bone, float weight) {
    if (bone < 0 || !(weight > 0.0f)) return;
    int slot = -1;
    for (int i = 0; i < 4; ++i) {
        if (v.weight[i] > 0.0f && v.bone[i] == bone) {
            v.weight[i] += weight;
            return;
        }
        if (slot < 0 || v.weight[i] < v.weight[slot]) slot = i;
    }
    if (weight > v.weight[slot]) {
        v.bone[slot] = bone;
        v.weight[slot] = weight;
    }
}

bool IsModelFile(const std::filesystem::path& path) {
    const std::string name = Lower(Utf8(path.filename()));
    static constexpr const char* kExtensions[] = {".glb", ".gltf", ".vrm", ".fbx", ".obj", ".pmx",
                                                  ".mesh", ".xps", ".mesh.ascii"};
    return std::any_of(std::begin(kExtensions), std::end(kExtensions),
                       [&](const char* e) { return name.ends_with(e); });
}

bool LoadModel(const std::filesystem::path& path, Model& out, std::string& err) {
    const std::string name = Lower(Utf8(path.filename()));
    bool ok = false;
    if (name.ends_with(".glb") || name.ends_with(".gltf") || name.ends_with(".vrm")) ok = LoadGltf(path, out, err);
    else if (name.ends_with(".fbx") || name.ends_with(".obj")) ok = LoadUfbx(path, out, err);
    else if (name.ends_with(".pmx")) ok = LoadPmx(path, out, err);
    else if (IsModelFile(path)) ok = LoadXps(path, out, err);
    else err = "Unsupported model format";
    if (!ok) return false;

    std::erase_if(out.meshes, [](const Mesh& m) { return m.vertices.empty() || m.indices.size() < 3; });
    if (out.meshes.empty()) {
        err = "The model has no geometry";
        return false;
    }
    for (size_t i = 0; i < out.bones.size(); ++i) {
        if (out.bones[i].parent >= static_cast<int>(out.bones.size()) || out.bones[i].parent == static_cast<int>(i)) {
            out.bones[i].parent = -1;
        }
    }
    for (Mesh& m : out.meshes) {
        if (m.material >= static_cast<int>(out.materials.size())) m.material = -1;
        const auto count = static_cast<uint32_t>(m.vertices.size());
        std::vector<uint32_t> good;
        good.reserve(m.indices.size());
        for (size_t i = 0; i + 2 < m.indices.size(); i += 3) {
            if (m.indices[i] < count && m.indices[i + 1] < count && m.indices[i + 2] < count) {
                good.insert(good.end(), &m.indices[i], &m.indices[i] + 3);
            }
        }
        m.indices.swap(good);
        for (Vertex& v : m.vertices) {
            float sum = 0.0f;
            for (int i = 0; i < 4; ++i) {
                if (v.bone[i] < 0 || v.bone[i] >= static_cast<int>(out.bones.size())) v.weight[i] = 0.0f;
                sum += v.weight[i];
            }
            for (float& w : v.weight) w = sum > 0.0f ? w / sum : 0.0f;
            if (!std::isfinite(v.pos.x + v.pos.y + v.pos.z)) v.pos = {};
            v.normal = std::isfinite(v.normal.x + v.normal.y + v.normal.z) ? Normalize(v.normal) : Vec3{0, 1, 0};
            if (!std::isfinite(v.u + v.v)) v.u = v.v = 0.0f;
        }
    }
    return true;
}

namespace {

uint32_t Le32(const uint8_t* p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}

void Bc1Colors(const uint8_t* p, bool allow_alpha, uint32_t (&out)[16]) {
    const uint32_t c0 = p[0] | (p[1] << 8), c1 = p[2] | (p[3] << 8);
    int rgb[4][3];
    auto expand = [](uint32_t c, int* o) {
        o[0] = static_cast<int>(((c >> 11) & 31) * 255 / 31);
        o[1] = static_cast<int>(((c >> 5) & 63) * 255 / 63);
        o[2] = static_cast<int>((c & 31) * 255 / 31);
    };
    expand(c0, rgb[0]);
    expand(c1, rgb[1]);
    const bool four = c0 > c1 || !allow_alpha;
    for (int i = 0; i < 3; ++i) {
        rgb[2][i] = four ? (2 * rgb[0][i] + rgb[1][i]) / 3 : (rgb[0][i] + rgb[1][i]) / 2;
        rgb[3][i] = four ? (rgb[0][i] + 2 * rgb[1][i]) / 3 : 0;
    }
    const uint32_t bits = Le32(p + 4);
    for (int i = 0; i < 16; ++i) {
        const uint32_t k = (bits >> (2 * i)) & 3;
        out[i] = static_cast<uint32_t>(rgb[k][0] | (rgb[k][1] << 8) | (rgb[k][2] << 16)) |
                 (k == 3 && !four ? 0u : 0xFF000000u);
    }
}

bool DecodeDds(const std::vector<uint8_t>& b, Image& out) {
    if (b.size() < 128) return false;
    const uint32_t h = Le32(&b[12]), w = Le32(&b[16]), pf_flags = Le32(&b[80]), bits = Le32(&b[88]);
    if (!w || !h || w > 8192 || h > 8192) return false;
    size_t at = 128;
    int kind = 0;
    if (pf_flags & 4u) {
        const std::string cc(reinterpret_cast<const char*>(&b[84]), 4);
        if (cc == "DXT1") kind = 1;
        else if (cc == "DXT2" || cc == "DXT3") kind = 2;
        else if (cc == "DXT4" || cc == "DXT5") kind = 3;
        else if (cc == "DX10" && b.size() >= 148) {
            const uint32_t fmt = Le32(&b[128]);
            at = 148;
            if (fmt >= 70 && fmt <= 72) kind = 1;
            else if (fmt >= 73 && fmt <= 75) kind = 2;
            else if (fmt >= 76 && fmt <= 78) kind = 3;
        }
        if (!kind) return false;
    }
    out.width = w;
    out.height = h;
    out.rgba.assign(size_t{w} * h, 0xFF000000u);
    if (!kind) {
        const size_t bytes = bits / 8;
        if ((bytes != 3 && bytes != 4) || b.size() < at + size_t{w} * h * bytes) return false;
        const uint32_t mask[4] = {Le32(&b[92]), Le32(&b[96]), Le32(&b[100]), Le32(&b[104])};
        for (size_t i = 0; i < out.rgba.size(); ++i) {
            uint32_t v = 0;
            std::memcpy(&v, &b[at + i * bytes], bytes);
            uint32_t px = mask[3] ? 0u : 0xFF000000u;
            for (int c = 0; c < 4; ++c) {
                if (mask[c]) px |= ((v & mask[c]) >> __builtin_ctz(mask[c]) & 255u) << (8 * c);
            }
            out.rgba[i] = px;
        }
        return true;
    }
    const size_t block = kind == 1 ? 8 : 16;
    if (b.size() < at + size_t{(w + 3) / 4} * ((h + 3) / 4) * block) return false;
    for (uint32_t by = 0; by < h; by += 4) {
        for (uint32_t bx = 0; bx < w; bx += 4, at += block) {
            uint32_t px[16];
            Bc1Colors(&b[at + (kind == 1 ? 0 : 8)], kind == 1, px);
            if (kind != 1) {
                uint64_t abits = 0;
                std::memcpy(&abits, &b[at], 8);
                int ramp[8] = {b[at], b[at + 1]};
                for (int i = 2; i < 8; ++i) {
                    if (ramp[0] > ramp[1]) ramp[i] = ((8 - i) * ramp[0] + (i - 1) * ramp[1]) / 7;
                    else ramp[i] = i < 6 ? ((6 - i) * ramp[0] + (i - 1) * ramp[1]) / 5 : (i == 6 ? 0 : 255);
                }
                for (int i = 0; i < 16; ++i) {
                    const uint32_t a = kind == 2 ? static_cast<uint32_t>((abits >> (4 * i)) & 15) * 17
                                                 : static_cast<uint32_t>(ramp[(abits >> (16 + 3 * i)) & 7]);
                    px[i] = (px[i] & 0xFFFFFFu) | (a << 24);
                }
            }
            for (uint32_t i = 0; i < 16; ++i) {
                const uint32_t x = bx + i % 4, y = by + i / 4;
                if (x < w && y < h) out.rgba[size_t{y} * w + x] = px[i];
            }
        }
    }
    return true;
}

}

bool DecodeImage(const std::vector<uint8_t>& bytes, Image& out) {
    if (bytes.size() > 4 && std::memcmp(bytes.data(), "DDS ", 4) == 0) return DecodeDds(bytes, out);
    if (!ps2::gpu::TextureStore::decode_image_memory(bytes.data(), bytes.size(), out.width, out.height, out.rgba)) {
        return false;
    }
    for (uint32_t& px : out.rgba) px = (px & 0xFFFFFFu) | (std::min((px >> 24) * 255u / 128u, 255u) << 24);
    return true;
}

}
