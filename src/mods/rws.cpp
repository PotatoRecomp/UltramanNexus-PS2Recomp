#include "mods/rws.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>

#include "elf/iso9660.h"
#include "gpu/texture_dumper.h"
#include "meshoptimizer.h"
#include "miniz.h"
#include "mods/rig.h"

namespace mods {

namespace {

using Bytes = std::vector<uint8_t>;

constexpr uint32_t kVersion = 0x1C02002Du;
constexpr uint32_t kTexSize = 128;

enum : uint32_t {
    kStruct = 0x01, kString = 0x02, kExtension = 0x03, kTexture = 0x06, kMaterial = 0x07, kMaterialList = 0x08,
    kFrameList = 0x0E, kGeometry = 0x0F, kClump = 0x10, kAtomic = 0x14, kTextureNative = 0x15, kTextureDict = 0x16,
    kGeometryList = 0x1A, kSkin = 0x116, kHAnim = 0x11E, kBinMesh = 0x50E
};

struct Chunk {
    uint32_t type = 0;
    size_t at = 0, size = 0;
};

template <typename T>
T Read(const Bytes& b, size_t at) {
    T v{};
    if (at + sizeof(T) <= b.size()) std::memcpy(&v, &b[at], sizeof(T));
    return v;
}

template <typename T>
void Put(Bytes& b, const T& v) {
    const auto* p = reinterpret_cast<const uint8_t*>(&v);
    b.insert(b.end(), p, p + sizeof(T));
}

std::vector<Chunk> Chunks(const Bytes& b, size_t at, size_t size) {
    std::vector<Chunk> out;
    const size_t end = std::min(at + size, b.size());
    while (at + 12 <= end) {
        const Chunk c{Read<uint32_t>(b, at), at + 12, Read<uint32_t>(b, at + 4)};
        if (c.size > end - c.at) break;
        out.push_back(c);
        at = c.at + c.size;
    }
    return out;
}

std::vector<Chunk> Chunks(const Bytes& b, const Chunk& c) { return Chunks(b, c.at, c.size); }

const Chunk* Find(const std::vector<Chunk>& list, uint32_t type) {
    for (const Chunk& c : list) {
        if (c.type == type) return &c;
    }
    return nullptr;
}

void PutChunk(Bytes& b, uint32_t type, const Bytes& body) {
    Put(b, type);
    Put(b, static_cast<uint32_t>(body.size()));
    Put(b, kVersion);
    b.insert(b.end(), body.begin(), body.end());
}

void PutRaw(Bytes& b, const Bytes& src, const Chunk& c) {
    b.insert(b.end(), src.begin() + static_cast<ptrdiff_t>(c.at - 12), src.begin() + static_cast<ptrdiff_t>(c.at + c.size));
}

Bytes Text(const std::string& s) {
    Bytes b(s.begin(), s.end());
    b.resize((b.size() / 4 + 1) * 4, 0);
    return b;
}

const std::array<uint8_t, 512>& Psmt4Order() {
    static const std::array<uint8_t, 512> order = [] {
        std::array<uint8_t, 512> t{};
        static constexpr int kA[4] = {0, 8, 32, 40};
        for (int y = 0; y < 8; ++y) {
            const bool odd_column = y >= 4;
            const int row = y & 3;
            const bool swap = (row >= 2) != odd_column;
            const int add = (row & 1) * 16 + (row >> 1);
            for (int x = 0; x < 32; ++x) {
                const int k = x & 7;
                const int v = kA[k & 3] + ((k >= 4) != swap ? 64 : 0) + (x >> 3) * 2 + add;
                t[static_cast<size_t>(y * 32 + x)] = static_cast<uint8_t>(v);
            }
        }
        return t;
    }();
    return order;
}

size_t Psmt4Nibble(int x, int y) {
    const size_t half = static_cast<size_t>(y / 8) * 256;
    const size_t column = (y % 8) >= 4 ? 128 : 0;
    return half + column + Psmt4Order()[static_cast<size_t>((y % 8) * 32 + x)];
}

size_t Psmct16Half(int x, int y) {
    static constexpr int kRow[8] = {0, 2, 8, 10, 16, 18, 24, 26};
    return static_cast<size_t>(kRow[x & 7] + (x >> 3) + (y & 1) * 4 + (y >> 1) * 32);
}

void Quantize(const std::vector<uint32_t>& px, std::array<uint32_t, 16>& palette, std::vector<uint8_t>& index) {
    std::vector<std::vector<uint32_t>> boxes{px};
    auto channel = [](uint32_t c, int i) { return static_cast<int>((c >> (8 * i)) & 255); };
    while (boxes.size() < 16) {
        int best = -1, axis = 0, spread = 0;
        for (size_t b = 0; b < boxes.size(); ++b) {
            for (int c = 0; c < 4; ++c) {
                int lo = 255, hi = 0;
                for (const uint32_t p : boxes[b]) lo = std::min(lo, channel(p, c)), hi = std::max(hi, channel(p, c));
                if (hi - lo > spread) spread = hi - lo, best = static_cast<int>(b), axis = c;
            }
        }
        if (best < 0) break;
        std::vector<uint32_t>& box = boxes[static_cast<size_t>(best)];
        const size_t half = box.size() / 2;
        std::sort(box.begin(), box.end(), [&](uint32_t a, uint32_t b) { return channel(a, axis) < channel(b, axis); });
        size_t cut = half;
        while (cut < box.size() && channel(box[cut], axis) == channel(box[0], axis)) ++cut;
        while (cut > 1 && cut < box.size() && channel(box[cut - 1], axis) == channel(box[cut], axis)) --cut;
        std::vector<uint32_t> tail(box.begin() + static_cast<ptrdiff_t>(cut), box.end());
        box.resize(cut);
        boxes.push_back(std::move(tail));
    }
    palette.fill(0x80000000u);
    for (size_t b = 0; b < boxes.size(); ++b) {
        uint64_t sum[4]{};
        for (const uint32_t p : boxes[b]) {
            for (int c = 0; c < 4; ++c) sum[c] += static_cast<uint64_t>(channel(p, c));
        }
        const uint64_t n = std::max<uint64_t>(boxes[b].size(), 1);
        palette[b] = 0;
        for (int c = 0; c < 4; ++c) palette[b] |= static_cast<uint32_t>((sum[c] + n / 2) / n) << (8 * c);
    }
    index.resize(px.size());
    for (size_t i = 0; i < px.size(); ++i) {
        int best = 1 << 30;
        for (size_t p = 0; p < boxes.size(); ++p) {
            int d = 0;
            for (int c = 0; c < 4; ++c) {
                const int e = channel(px[i], c) - channel(palette[p], c);
                d += e * e;
            }
            if (d < best) best = d, index[i] = static_cast<uint8_t>(p);
        }
    }
}

std::vector<uint32_t> Shrink(const Image& img, bool alpha) {
    std::vector<uint32_t> out(kTexSize * kTexSize);
    for (uint32_t y = 0; y < kTexSize; ++y) {
        for (uint32_t x = 0; x < kTexSize; ++x) {
            const uint32_t x0 = x * img.width / kTexSize, x1 = std::max(x0 + 1, (x + 1) * img.width / kTexSize);
            const uint32_t y0 = y * img.height / kTexSize, y1 = std::max(y0 + 1, (y + 1) * img.height / kTexSize);
            uint64_t sum[4]{}, n = 0;
            for (uint32_t sy = y0; sy < y1; ++sy) {
                for (uint32_t sx = x0; sx < x1; ++sx, ++n) {
                    const uint32_t p = img.rgba[size_t{sy} * img.width + sx];
                    for (int c = 0; c < 4; ++c) sum[c] += (p >> (8 * c)) & 255u;
                }
            }
            uint32_t px = 0;
            for (int c = 0; c < 3; ++c) px |= static_cast<uint32_t>(sum[c] / n) << (8 * c);
            const uint32_t a = alpha ? static_cast<uint32_t>((sum[3] / n * 128 + 127) / 255) : 128u;
            out[y * kTexSize + x] = px | (a << 24);
        }
    }
    return out;
}

bool WriteTexture(const Bytes& src, const Chunk& native, const std::string& name, const Image& img, bool alpha,
                  uint32_t serial, Bytes& out, uint64_t& hash) {
    const std::vector<Chunk> c = Chunks(src, native);
    if (c.size() < 5) return false;
    const std::vector<Chunk> raster = Chunks(src, c[3]);
    if (raster.size() < 2 || Read<uint32_t>(src, raster[0].at) != kTexSize ||
        Read<uint32_t>(src, raster[0].at + 4) != kTexSize || Read<uint32_t>(src, raster[0].at + 8) != 4) {
        return false;
    }
    const uint32_t texels = Read<uint32_t>(src, raster[0].at + 48);
    if (texels != 80 + kTexSize * kTexSize / 2 || raster[1].size < texels + 80 + 64) return false;

    std::array<uint32_t, 16> palette;
    std::vector<uint8_t> index;
    Quantize(Shrink(img, alpha), palette, index);
    palette[15] = (palette[15] & ~0x00070707u) | (serial & 7u) | ((serial >> 3 & 7u) << 8) | ((serial >> 6 & 7u) << 16);
    index[0] = 15;

    Bytes data(src.begin() + static_cast<ptrdiff_t>(raster[1].at),
               src.begin() + static_cast<ptrdiff_t>(raster[1].at + raster[1].size));
    std::memcpy(&data[texels + 80], palette.data(), 64);
    for (uint32_t by = 0; by < kTexSize; by += 16) {
        for (uint32_t bx = 0; bx < kTexSize; bx += 32) {
            uint8_t block[256]{};
            for (int y = 0; y < 16; ++y) {
                for (int x = 0; x < 32; ++x) {
                    const uint8_t v = index[(by + static_cast<uint32_t>(y)) * kTexSize + bx + static_cast<uint32_t>(x)];
                    const size_t n = Psmt4Nibble(x, y);
                    block[n / 2] |= static_cast<uint8_t>(v << (n % 2 * 4));
                }
            }
            for (int y = 0; y < 8; ++y) {
                for (int x = 0; x < 16; ++x) {
                    const size_t dst = 80 + ((by / 2 + static_cast<size_t>(y)) * (kTexSize / 2) + bx / 2 + static_cast<size_t>(x)) * 2;
                    std::memcpy(&data[dst], &block[Psmct16Half(x, y) * 2], 2);
                }
            }
        }
    }
    std::vector<uint32_t> decoded(index.size());
    for (size_t i = 0; i < index.size(); ++i) decoded[i] = palette[index[i]];
    hash = ps2::gpu::TextureStore::compute_hash(0, kTexSize, kTexSize, decoded.data());

    Bytes body, inner;
    PutRaw(body, src, c[0]);
    PutChunk(body, kString, Text(name));
    PutRaw(body, src, c[2]);
    PutRaw(inner, src, raster[0]);
    PutChunk(inner, kStruct, data);
    PutChunk(body, kStruct, inner);
    PutRaw(body, src, c[4]);
    PutChunk(out, kTextureNative, body);
    return true;
}

const Chunk* FindTemplate(const Bytes& src, std::vector<Chunk>& store) {
    for (const Chunk& dict : Chunks(src, 0, src.size())) {
        if (dict.type != kTextureDict) continue;
        store = Chunks(src, dict);
        for (const Chunk& c : store) {
            if (c.type != kTextureNative) continue;
            const std::vector<Chunk> parts = Chunks(src, c);
            if (parts.size() < 5) continue;
            const size_t at = parts[3].at + 12;
            if (Read<uint32_t>(src, at) == kTexSize && Read<uint32_t>(src, at + 4) == kTexSize &&
                Read<uint32_t>(src, at + 8) == 4) {
                return &c;
            }
        }
    }
    return nullptr;
}

struct Piece {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    int material = 0;
};

std::vector<Piece> Gather(const Model& model) {
    std::map<int, Piece> by_material;
    for (const Mesh& m : model.meshes) {
        Piece& p = by_material[std::max(m.material, 0)];
        p.material = std::max(m.material, 0);
        const auto base = static_cast<uint32_t>(p.vertices.size());
        p.vertices.insert(p.vertices.end(), m.vertices.begin(), m.vertices.end());
        for (const uint32_t i : m.indices) p.indices.push_back(base + i);
    }
    std::vector<Piece> out;
    for (auto& [_, p] : by_material) {
        std::vector<uint32_t> remap(p.vertices.size());
        const size_t n = meshopt_generateVertexRemap(remap.data(), p.indices.data(), p.indices.size(), p.vertices.data(),
                                                     p.vertices.size(), sizeof(Vertex));
        std::vector<Vertex> v(n);
        meshopt_remapVertexBuffer(v.data(), p.vertices.data(), p.vertices.size(), sizeof(Vertex), remap.data());
        meshopt_remapIndexBuffer(p.indices.data(), p.indices.data(), p.indices.size(), remap.data());
        p.vertices.swap(v);
        out.push_back(std::move(p));
    }
    return out;
}

void RemoveHidden(std::vector<Piece>& pieces, const std::vector<Material>& materials) {
    constexpr int kSize = 512, kViews = 60;
    std::vector<std::vector<uint8_t>> seen(pieces.size());
    Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    for (size_t i = 0; i < pieces.size(); ++i) {
        seen[i].assign(pieces[i].vertices.size(), 0);
        for (const Vertex& v : pieces[i].vertices) {
            lo = {std::min(lo.x, v.pos.x), std::min(lo.y, v.pos.y), std::min(lo.z, v.pos.z)};
            hi = {std::max(hi.x, v.pos.x), std::max(hi.y, v.pos.y), std::max(hi.z, v.pos.z)};
        }
    }
    const Vec3 center = (lo + hi) * 0.5f;
    const float radius = std::max(Length(hi - lo) * 0.5f, 1e-3f);
    const float scale = (kSize / 2 - 2) / radius, slack = radius * 0.004f;
    std::vector<float> depth(size_t{kSize} * kSize);
    std::vector<Vec3> at;
    for (int view = 0; view < kViews; ++view) {
        const float y = 1.0f - 2.0f * (static_cast<float>(view) + 0.5f) / kViews;
        const float turn = static_cast<float>(view) * 2.3999632f, r = std::sqrt(1.0f - y * y);
        const Vec3 forward{r * std::cos(turn), y, r * std::sin(turn)};
        const Vec3 side = Normalize(Cross(std::fabs(y) > 0.9f ? Vec3{1, 0, 0} : Vec3{0, 1, 0}, forward));
        const Vec3 up = Cross(forward, side);
        const auto project = [&](Vec3 p) {
            p = p - center;
            return Vec3{Dot(p, side) * scale + kSize / 2, Dot(p, up) * scale + kSize / 2, Dot(p, forward)};
        };
        std::fill(depth.begin(), depth.end(), -1e9f);
        for (const Piece& p : pieces) {
            if (materials[static_cast<size_t>(p.material)].alpha) continue;
            at.resize(p.vertices.size());
            for (size_t i = 0; i < at.size(); ++i) at[i] = project(p.vertices[i].pos);
            for (size_t i = 0; i + 2 < p.indices.size(); i += 3) {
                const Vec3 a = at[p.indices[i]], b = at[p.indices[i + 1]], c = at[p.indices[i + 2]];
                const float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
                if (std::fabs(area) < 1e-6f) continue;
                const int x0 = static_cast<int>(std::min({a.x, b.x, c.x})), x1 = static_cast<int>(std::max({a.x, b.x, c.x}));
                const int y0 = static_cast<int>(std::min({a.y, b.y, c.y})), y1 = static_cast<int>(std::max({a.y, b.y, c.y}));
                for (int py = y0; py <= y1; ++py) {
                    for (int px = x0; px <= x1; ++px) {
                        const float fx = static_cast<float>(px) + 0.5f, fy = static_cast<float>(py) + 0.5f;
                        const float u = ((b.x - fx) * (c.y - fy) - (b.y - fy) * (c.x - fx)) / area;
                        const float v = ((c.x - fx) * (a.y - fy) - (c.y - fy) * (a.x - fx)) / area;
                        const float w = 1.0f - u - v;
                        if (u < 0.0f || v < 0.0f || w < 0.0f) continue;
                        float& d = depth[static_cast<size_t>(py) * kSize + static_cast<size_t>(px)];
                        d = std::max(d, u * a.z + v * b.z + w * c.z);
                    }
                }
            }
        }
        for (size_t k = 0; k < pieces.size(); ++k) {
            for (size_t i = 0; i < seen[k].size(); ++i) {
                if (seen[k][i]) continue;
                const Vec3 p = project(pieces[k].vertices[i].pos);
                const float d = depth[static_cast<size_t>(p.y) * kSize + static_cast<size_t>(p.x)];
                if (p.z >= d - slack) seen[k][i] = 1;
            }
        }
    }
    for (size_t k = 0; k < pieces.size(); ++k) {
        std::vector<uint32_t>& ix = pieces[k].indices;
        std::vector<uint32_t> kept;
        for (size_t i = 0; i + 2 < ix.size(); i += 3) {
            if (seen[k][ix[i]] || seen[k][ix[i + 1]] || seen[k][ix[i + 2]]) kept.insert(kept.end(), &ix[i], &ix[i] + 3);
        }
        ix.swap(kept);
    }
}

std::vector<uint32_t> SimplifyTo(const Piece& p, float error) {
    static constexpr float kWeights[5] = {0.4f, 0.4f, 0.4f, 4.0f, 4.0f};
    std::vector<uint32_t> out(p.indices.size());
    out.resize(meshopt_simplifyWithAttributes(
        out.data(), p.indices.data(), p.indices.size(), &p.vertices[0].pos.x, p.vertices.size(), sizeof(Vertex),
        &p.vertices[0].normal.x, sizeof(Vertex), kWeights, 5, nullptr, 0, error,
        meshopt_SimplifyErrorAbsolute | meshopt_SimplifyPermissive, nullptr));
    return out;
}

void Reduce(std::vector<Piece>& pieces, size_t max_indices) {
    size_t total = 0;
    for (const Piece& p : pieces) total += p.indices.size();
    if (total <= max_indices) return;
    float lo = 0.0f, hi = 16.0f;
    std::vector<std::vector<uint32_t>> best;
    for (int step = 0; step < 14; ++step) {
        const float error = step == 0 ? hi : (lo + hi) * 0.5f;
        std::vector<std::vector<uint32_t>> now;
        size_t count = 0;
        for (const Piece& p : pieces) {
            now.push_back(SimplifyTo(p, error));
            count += now.back().size();
        }
        if (count <= max_indices || step == 0) hi = error, best.swap(now);
        else lo = error;
        if (count <= max_indices && count > max_indices * 95 / 100) break;
    }
    for (size_t i = 0; i < pieces.size(); ++i) pieces[i].indices.swap(best[i]);
}

void Optimize(Piece& p) {
    if (p.indices.empty()) return;
    meshopt_optimizeVertexCache(p.indices.data(), p.indices.data(), p.indices.size(), p.vertices.size());
    std::vector<Vertex> v(p.vertices.size());
    v.resize(meshopt_optimizeVertexFetch(v.data(), p.indices.data(), p.indices.size(), p.vertices.data(), p.vertices.size(),
                                         sizeof(Vertex)));
    p.vertices.swap(v);
}

bool ReadSkeleton(const Bytes& src, const Chunk& clump, Skeleton& out, Chunk& skin) {
    const std::vector<Chunk> parts = Chunks(src, clump);
    const Chunk* frames = Find(parts, kFrameList);
    const Chunk* geometries = Find(parts, kGeometryList);
    if (!frames || !geometries) return false;
    out.node.fill(-1);
    std::vector<int> ids;
    for (const Chunk& ext : Chunks(src, *frames)) {
        if (ext.type != kExtension) continue;
        for (const Chunk& c : Chunks(src, ext)) {
            if (c.type != kHAnim) continue;
            const uint32_t count = Read<uint32_t>(src, c.at + 8);
            for (uint32_t i = 0; i < count && ids.size() < 256; ++i) ids.push_back(Read<int32_t>(src, c.at + 20 + i * 12));
        }
    }
    const std::vector<Chunk> geoms = Chunks(src, *geometries);
    const Chunk* geom = Find(geoms, kGeometry);
    if (!geom) return false;
    const std::vector<Chunk> body = Chunks(src, *geom);
    const Chunk* ext = Find(body, kExtension);
    if (!ext) return false;
    const std::vector<Chunk> plugins = Chunks(src, *ext);
    const Chunk* found = Find(plugins, kSkin);
    if (!found) return false;
    skin = *found;
    const size_t bones = src[skin.at], used = src[skin.at + 1];
    const size_t verts = Read<uint32_t>(src, body[0].at + 8);
    const size_t matrices = skin.at + 4 + used + verts * 20;
    if (bones != ids.size() || matrices + bones * 64 > skin.at + skin.size) return false;
    int found_slots = 0;
    for (size_t i = 0; i < bones; ++i) {
        const int slot = SlotForHanimId(ids[i]);
        if (slot < 0) continue;
        float m[16];
        std::memcpy(m, &src[matrices + i * 64], 64);
        const Vec3 t{m[12], m[13], m[14]};
        out.node[static_cast<size_t>(slot)] = static_cast<int>(i);
        out.pos[static_cast<size_t>(slot)] = Vec3{Dot({m[0], m[1], m[2]}, t), Dot({m[4], m[5], m[6]}, t),
                                                  Dot({m[8], m[9], m[10]}, t)} * -1.0f;
        ++found_slots;
    }
    return found_slots == kSlotCount;
}

Bytes HideGeometry(const Bytes& src, const Chunk& geom) {
    Bytes out;
    PutRaw(out, src, geom);
    const std::vector<Chunk> body = Chunks(src, geom);
    const size_t at = body[0].at;
    const uint32_t flags = Read<uint32_t>(src, at), tris = Read<uint32_t>(src, at + 4), verts = Read<uint32_t>(src, at + 8);
    const size_t pos = at + 16 + (flags & 8u ? verts * 4u : 0u) + size_t{verts} * 8 * ((flags >> 16) & 255u) + size_t{tris} * 8 + 24;
    const size_t local = pos - (geom.at - 12);
    if (local + size_t{verts} * 12 <= out.size()) std::memset(&out[local], 0, size_t{verts} * 12);
    return out;
}

}

bool LoadTexture(const ModTexture& tex, Image& out) {
    Bytes bytes;
    const Bytes* data = &tex.embedded;
    if (data->empty() && !tex.file.empty() && ReadFile(FromUtf8(tex.file), bytes)) data = &bytes;
    if (data->empty() || !DecodeImage(*data, out)) {
        out.width = out.height = 8;
        out.rgba.assign(64, 0xFFFFFFFFu);
    }
    const bool tint = tex.color != std::array<float, 4>{1.0f, 1.0f, 1.0f, 1.0f};
    for (uint32_t& px : out.rgba) {
        if (tint) {
            uint32_t v = 0;
            for (int c = 0; c < 4; ++c) {
                float k = std::clamp(tex.color[static_cast<size_t>(c)], 0.0f, 1.0f);
                if (c < 3) k = std::pow(k, 1.0f / 2.2f);
                v |= static_cast<uint32_t>(static_cast<float>((px >> (8 * c)) & 255u) * k + 0.5f) << (8 * c);
            }
            px = v;
        }
        if (!tex.alpha) px |= 0xFF000000u;
    }
    return true;
}

bool ReadGameFile(ps2::host::Iso9660Reader& iso, const std::string& name, Bytes& out) {
    const auto pack = iso.find_file("NEXUS.BIN");
    uint8_t head[12];
    if (!pack || iso.read_file_bytes(*pack, 0, head, 12) != 12 || std::memcmp(head, "PACK", 4) != 0) return false;
    uint32_t table = 0, count = 0;
    std::memcpy(&table, head + 4, 4);
    std::memcpy(&count, head + 8, 4);
    if (count > 65536) return false;
    Bytes entries(size_t{count} * 64);
    if (iso.read_file_bytes(*pack, table, entries.data(), entries.size()) != entries.size()) return false;
    for (size_t i = 0; i < count; ++i) {
        const uint8_t* e = &entries[i * 64];
        if (std::strncmp(reinterpret_cast<const char*>(e), name.c_str(), 55) != 0) continue;
        uint32_t offset = 0, size = 0;
        std::memcpy(&offset, e + 56, 4);
        std::memcpy(&size, e + 60, 4);
        Bytes raw(size);
        if (iso.read_file_bytes(*pack, offset, raw.data(), size) != size) return false;
        if (!e[55]) {
            out.swap(raw);
            return true;
        }
        if (size < 9) return false;
        const uint32_t full = (uint32_t{raw[0]} << 24) | (uint32_t{raw[1]} << 16) | (uint32_t{raw[2]} << 8) | raw[3];
        if (full > (32u << 20)) return false;
        out.resize(full);
        return tinfl_decompress_mem_to_mem(out.data(), full, &raw[8], size - 8, 0) == full;
    }
    return false;
}

bool ConvertModel(Model& model, const Bytes& original, const Bytes& texture_template, const ConvertOptions& options,
                  Converted& out, std::string& err) {
    err = "This character's original model could not be read";
    const std::vector<Chunk> top = Chunks(original, 0, original.size());
    const Chunk* clump = Find(top, kClump);
    Skeleton skeleton;
    Chunk skin;
    if (!clump || !ReadSkeleton(original, *clump, skeleton, skin)) return false;
    std::vector<Chunk> store;
    const Chunk* native = FindTemplate(texture_template, store);
    if (!native) return false;
    if (!FitModel(model, skeleton, out.note, err)) return false;

    std::vector<Piece> pieces = Gather(model);
    if (model.materials.empty()) model.materials.push_back({});
    std::stable_sort(pieces.begin(), pieces.end(), [&](const Piece& a, const Piece& b) {
        return model.materials[static_cast<size_t>(a.material)].alpha < model.materials[static_cast<size_t>(b.material)].alpha;
    });
    size_t total = 0;
    for (const Piece& p : pieces) total += p.indices.size();
    out.source_triangles = static_cast<uint32_t>(total / 3);
    if (total > size_t{options.max_triangles} * 3) RemoveHidden(pieces, model.materials);
    std::erase_if(pieces, [](const Piece& p) { return p.indices.size() < 3; });
    size_t verts = 0, tris = 0, budget = options.max_triangles;
    for (int attempt = 0; attempt < 8; ++attempt) {
        Reduce(pieces, budget * 3);
        for (Piece& p : pieces) Optimize(p);
        std::erase_if(pieces, [](const Piece& p) { return p.indices.size() < 3; });
        verts = tris = 0;
        for (const Piece& p : pieces) verts += p.vertices.size(), tris += p.indices.size() / 3;
        if (verts <= 65535) break;
        budget = tris * 60000 / verts;
    }
    if (!tris || verts > 65535) {
        err = tris ? "The model has too many vertices" : "The model has no geometry left after conversion";
        return false;
    }
    out.triangles = static_cast<uint32_t>(tris);
    out.vertices = static_cast<uint32_t>(verts);

    Bytes dict, materials, strips;
    std::map<int, uint32_t> texture_of;
    Bytes natives;
    for (const Piece& p : pieces) {
        const Material& m = model.materials[static_cast<size_t>(p.material)];
        const auto index = static_cast<uint32_t>(texture_of.size());
        texture_of[p.material] = index;
        ModTexture tex{0, m.texture, m.embedded, m.color, m.alpha};
        Image img;
        LoadTexture(tex, img);
        if (!WriteTexture(texture_template, *native, "mod_" + std::to_string(index), img, m.alpha, index + 1, natives, tex.hash)) {
            err = "The game's texture layout was not recognized";
            return false;
        }
        out.textures.push_back(std::move(tex));
    }
    Bytes count;
    Put(count, static_cast<uint16_t>(texture_of.size()));
    Put(count, uint16_t{6});
    {
        const std::vector<Chunk> parts = Chunks(texture_template, 0, texture_template.size());
        const Chunk* d = Find(parts, kTextureDict);
        const std::vector<Chunk> inside = Chunks(texture_template, *d);
        std::memcpy(&count[2], &texture_template[inside[0].at + 2], 2);
    }
    PutChunk(dict, kStruct, count);
    dict.insert(dict.end(), natives.begin(), natives.end());
    PutChunk(dict, kExtension, {});

    Bytes list;
    Put(list, static_cast<uint32_t>(pieces.size()));
    for (size_t i = 0; i < pieces.size(); ++i) Put(list, int32_t{-1});
    PutChunk(materials, kStruct, list);
    for (size_t i = 0; i < pieces.size(); ++i) {
        Bytes body, info, tex, filter;
        Put(info, uint32_t{0});
        Put(info, uint32_t{0xFFFFFFFFu});
        Put(info, uint32_t{0});
        Put(info, uint32_t{1});
        Put(info, 1.0f);
        Put(info, 0.0f);
        Put(info, 1.0f);
        PutChunk(body, kStruct, info);
        Put(filter, uint32_t{0x00011102u});
        PutChunk(tex, kStruct, filter);
        PutChunk(tex, kString, Text("mod_" + std::to_string(i)));
        PutChunk(tex, kString, Text(""));
        PutChunk(tex, kExtension, {});
        PutChunk(body, kTexture, tex);
        PutChunk(body, kExtension, {});
        PutChunk(materials, kMaterial, body);
    }

    Bytes uv, tri, pos, nrm, bone_ids, bone_weights;
    std::array<bool, 256> bone_used{};
    Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    uint32_t base = 0, strip_total = 0;
    for (size_t i = 0; i < pieces.size(); ++i) {
        const Piece& p = pieces[i];
        for (const Vertex& v : p.vertices) {
            Put(uv, v.u);
            Put(uv, v.v);
            Put(pos, v.pos);
            Put(nrm, v.normal);
            lo = {std::min(lo.x, v.pos.x), std::min(lo.y, v.pos.y), std::min(lo.z, v.pos.z)};
            hi = {std::max(hi.x, v.pos.x), std::max(hi.y, v.pos.y), std::max(hi.z, v.pos.z)};
            std::array<std::pair<float, int>, 4> w;
            for (size_t k = 0; k < 4; ++k) w[k] = {v.weight[k], v.weight[k] > 0.0f ? v.bone[k] : 0};
            std::sort(w.rbegin(), w.rend());
            w[3] = {0.0f, 0};
            const float sum = std::max(w[0].first + w[1].first + w[2].first, 1e-6f);
            for (const auto& [weight, bone] : w) {
                Put(bone_ids, static_cast<uint8_t>(bone));
                Put(bone_weights, weight / sum);
                if (weight > 0.0f) bone_used[static_cast<size_t>(bone)] = true;
            }
        }
        for (size_t k = 0; k + 2 < p.indices.size(); k += 3) {
            Put(tri, static_cast<uint16_t>(base + p.indices[k + 1]));
            Put(tri, static_cast<uint16_t>(base + p.indices[k]));
            Put(tri, static_cast<uint16_t>(i));
            Put(tri, static_cast<uint16_t>(base + p.indices[k + 2]));
        }
        std::vector<uint32_t> order(p.indices.size()), strip(meshopt_stripifyBound(p.indices.size()));
        meshopt_optimizeVertexCacheStrip(order.data(), p.indices.data(), p.indices.size(), p.vertices.size());
        strip.resize(meshopt_stripify(strip.data(), order.data(), order.size(), p.vertices.size(), 0));
        Put(strips, static_cast<uint32_t>(strip.size()));
        Put(strips, static_cast<uint32_t>(i));
        for (const uint32_t s : strip) Put(strips, base + s);
        strip_total += static_cast<uint32_t>(strip.size());
        base += static_cast<uint32_t>(p.vertices.size());
    }

    Bytes geometry, body;
    Put(body, uint32_t{0x00010035u});
    Put(body, static_cast<uint32_t>(tris));
    Put(body, static_cast<uint32_t>(verts));
    Put(body, uint32_t{1});
    body.insert(body.end(), uv.begin(), uv.end());
    body.insert(body.end(), tri.begin(), tri.end());
    Put(body, (lo + hi) * 0.5f);
    Put(body, Length(hi - lo) * 0.5f);
    Put(body, uint32_t{1});
    Put(body, uint32_t{1});
    body.insert(body.end(), pos.begin(), pos.end());
    body.insert(body.end(), nrm.begin(), nrm.end());
    PutChunk(geometry, kStruct, body);
    PutChunk(geometry, kMaterialList, materials);

    Bytes extension, bin, rig;
    Put(bin, uint32_t{1});
    Put(bin, static_cast<uint32_t>(pieces.size()));
    Put(bin, strip_total);
    bin.insert(bin.end(), strips.begin(), strips.end());
    PutChunk(extension, kBinMesh, bin);
    const size_t bones = original[skin.at];
    const auto used = static_cast<size_t>(std::count(bone_used.begin(), bone_used.end(), true));
    Put(rig, static_cast<uint8_t>(bones));
    Put(rig, static_cast<uint8_t>(used));
    Put(rig, uint8_t{3});
    Put(rig, uint8_t{0});
    for (size_t i = 0; i < 256; ++i) {
        if (bone_used[i]) Put(rig, static_cast<uint8_t>(i));
    }
    rig.insert(rig.end(), bone_ids.begin(), bone_ids.end());
    rig.insert(rig.end(), bone_weights.begin(), bone_weights.end());
    const size_t tail = bones * 64 + 12;
    rig.insert(rig.end(), original.begin() + static_cast<ptrdiff_t>(skin.at + skin.size - tail),
               original.begin() + static_cast<ptrdiff_t>(skin.at + skin.size));
    PutChunk(extension, kSkin, rig);
    PutChunk(geometry, kExtension, extension);

    Bytes geometries, clump_out, other_parts;
    bool first = true;
    for (const Chunk& c : Chunks(original, *clump)) {
        if (c.type != kGeometryList) {
            PutRaw(clump_out, original, c);
            continue;
        }
        for (const Chunk& g : Chunks(original, c)) {
            if (g.type != kGeometry) {
                PutRaw(geometries, original, g);
            } else if (first) {
                PutChunk(geometries, kGeometry, geometry);
                first = false;
            } else {
                PutRaw(other_parts, original, g);
                if (options.keep_parts) {
                    PutRaw(geometries, original, g);
                } else {
                    const Bytes hidden = HideGeometry(original, g);
                    geometries.insert(geometries.end(), hidden.begin(), hidden.end());
                }
            }
        }
        PutChunk(clump_out, kGeometryList, geometries);
    }

    for (const Chunk& c : top) {
        if (c.type != kTextureDict) continue;
        dict.resize(dict.size() - 12);
        auto n = static_cast<uint16_t>(texture_of.size());
        for (const Chunk& t : Chunks(original, c)) {
            if (t.type != kTextureNative) continue;
            const std::vector<Chunk> parts = Chunks(original, t);
            const Bytes name(original.begin() + static_cast<ptrdiff_t>(parts[1].at),
                             original.begin() + static_cast<ptrdiff_t>(parts[1].at + parts[1].size));
            if (std::search(other_parts.begin(), other_parts.end(), name.begin(), name.end()) == other_parts.end()) continue;
            PutRaw(dict, original, t);
            ++n;
        }
        std::memcpy(&dict[12], &n, 2);
        PutChunk(dict, kExtension, {});
    }
    out.rws.clear();
    PutChunk(out.rws, kTextureDict, dict);
    PutChunk(out.rws, kClump, clump_out);
    err.clear();
    return true;
}

Bytes WithFramesOf(const Bytes& rws, const Bytes& original) {
    const std::vector<Chunk> source = Chunks(original, 0, original.size());
    const Chunk* from = Find(source, kClump);
    if (!from) return rws;
    const std::vector<Chunk> parts = Chunks(original, *from);
    const Chunk* frames = Find(parts, kFrameList);
    if (!frames) return rws;
    Bytes out;
    for (const Chunk& c : Chunks(rws, 0, rws.size())) {
        if (c.type != kClump) {
            PutRaw(out, rws, c);
            continue;
        }
        Bytes clump;
        for (const Chunk& p : Chunks(rws, c)) {
            if (p.type == kFrameList) PutRaw(clump, original, *frames);
            else PutRaw(clump, rws, p);
        }
        PutChunk(out, kClump, clump);
    }
    return out;
}

Bytes HideModel(const Bytes& rws) {
    Bytes out = rws;
    for (const Chunk& clump : Chunks(rws, 0, rws.size())) {
        if (clump.type != kClump) continue;
        for (const Chunk& list : Chunks(rws, clump)) {
            if (list.type != kGeometryList) continue;
            for (const Chunk& g : Chunks(rws, list)) {
                if (g.type != kGeometry) continue;
                const Bytes hidden = HideGeometry(rws, g);
                std::copy(hidden.begin(), hidden.end(), out.begin() + static_cast<ptrdiff_t>(g.at - 12));
            }
        }
    }
    return out;
}

}
