#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "mods/model.h"

namespace mods {

namespace {

struct Reader {
    const std::vector<uint8_t>& b;
    size_t at = 0;
    bool ok = true;

    template <typename T>
    T Get() {
        T v{};
        if (at + sizeof(T) > b.size()) {
            ok = false;
            return v;
        }
        std::memcpy(&v, &b[at], sizeof(T));
        at += sizeof(T);
        return v;
    }
    void Skip(size_t n) {
        if (n > b.size() - at) ok = false;
        else at += n;
    }
    std::string Text() {
        size_t n = Get<uint8_t>();
        if (n >= 128) n = n % 128 + size_t{Get<uint8_t>()} * 128;
        const size_t start = at;
        Skip(n);
        return ok ? std::string(reinterpret_cast<const char*>(&b[0]) + start, n) : std::string();
    }
    Vec3 Vec() {
        const float x = Get<float>(), y = Get<float>(), z = Get<float>();
        return {x, y, z};
    }
};

std::string FileName(const std::string& path) {
    const size_t cut = path.find_last_of("/\\");
    return cut == std::string::npos ? path : path.substr(cut + 1);
}

int AddMaterial(const std::string& mesh_name, const std::string& texture, const std::filesystem::path& dir, Model& out) {
    static constexpr int kAlphaGroups[] = {6, 7, 8, 9, 12, 15, 18, 20, 21, 23, 25, 27, 29, 31, 33, 37, 39, 41, 43};
    Material m;
    m.name = mesh_name;
    if (!texture.empty()) m.texture = Utf8(dir / FromUtf8(FileName(texture)));
    const int group = std::atoi(mesh_name.c_str());
    m.alpha = std::find(std::begin(kAlphaGroups), std::end(kAlphaGroups), group) != std::end(kAlphaGroups);
    for (size_t i = 0; i < out.materials.size(); ++i) {
        if (out.materials[i].texture == m.texture && out.materials[i].alpha == m.alpha) return static_cast<int>(i);
    }
    out.materials.push_back(std::move(m));
    return static_cast<int>(out.materials.size()) - 1;
}

bool LoadBinary(const std::vector<uint8_t>& bytes, const std::filesystem::path& dir, Model& out) {
    Reader r{bytes};
    uint16_t major = 1, minor = 0;
    uint32_t bones = r.Get<uint32_t>();
    if (bones == 323232u) {
        major = r.Get<uint16_t>();
        minor = r.Get<uint16_t>();
        r.Text();
        const uint32_t settings = r.Get<uint32_t>();
        r.Text();
        r.Text();
        r.Text();
        r.Skip(size_t{settings} * 4);
        bones = r.Get<uint32_t>();
    }
    const bool tangents = major < 2 || (major == 2 && minor <= 12);
    const bool free_weights = major >= 3;
    if (bones > 4096) return false;
    for (uint32_t i = 0; i < bones && r.ok; ++i) {
        Bone b;
        b.name = r.Text();
        b.parent = r.Get<int16_t>();
        b.pos = r.Vec();
        out.bones.push_back(std::move(b));
    }
    const uint32_t meshes = r.Get<uint32_t>();
    if (meshes > 4096) return false;
    for (uint32_t i = 0; i < meshes && r.ok; ++i) {
        Mesh mesh;
        const std::string name = r.Text();
        const uint32_t uvs = r.Get<uint32_t>(), textures = r.Get<uint32_t>();
        if (uvs > 16 || textures > 64) return false;
        std::string diffuse;
        for (uint32_t t = 0; t < textures; ++t) {
            const std::string file = r.Text();
            r.Get<uint32_t>();
            if (t == 0) diffuse = file;
        }
        mesh.material = AddMaterial(name, diffuse, dir, out);
        const uint32_t verts = r.Get<uint32_t>();
        if (verts > bytes.size() / 36) return false;
        mesh.vertices.resize(verts);
        for (Vertex& v : mesh.vertices) {
            v.pos = r.Vec();
            v.normal = r.Vec();
            r.Skip(4);
            for (uint32_t u = 0; u < uvs; ++u) {
                const float a = r.Get<float>(), b = r.Get<float>();
                if (u == 0) v.u = a, v.v = b;
            }
            if (tangents) r.Skip(size_t{uvs} * 16);
            if (!bones) continue;
            const uint32_t count = free_weights ? r.Get<uint16_t>() : 4u;
            std::vector<uint16_t> ids(count);
            for (uint16_t& id : ids) id = r.Get<uint16_t>();
            for (const uint16_t id : ids) AddInfluence(v, id, r.Get<float>());
            if (!r.ok) return false;
        }
        const uint32_t tris = r.Get<uint32_t>();
        if (tris > bytes.size() / 12) return false;
        mesh.indices.resize(size_t{tris} * 3);
        for (uint32_t& ix : mesh.indices) ix = r.Get<uint32_t>();
        out.meshes.push_back(std::move(mesh));
    }
    return r.ok;
}

struct Lines {
    std::string text;
    size_t at = 0;
    bool ok = true;

    std::string Next() {
        while (at < text.size()) {
            const size_t end = std::min(text.find('\n', at), text.size());
            std::string line = text.substr(at, end - at);
            at = end + 1;
            if (const size_t c = line.find('#'); c != std::string::npos) line.resize(c);
            while (!line.empty() && static_cast<unsigned char>(line.back()) <= ' ') line.pop_back();
            const size_t first = line.find_first_not_of(" \t");
            if (first != std::string::npos) return line.substr(first);
        }
        ok = false;
        return {};
    }
    std::vector<float> Numbers() {
        const std::string line = Next();
        std::vector<float> v;
        const char* p = line.c_str();
        for (;;) {
            char* end = nullptr;
            const float f = std::strtof(p, &end);
            if (end == p) break;
            v.push_back(f);
            p = end;
        }
        return v;
    }
    int Int() {
        const std::vector<float> v = Numbers();
        return v.empty() ? 0 : static_cast<int>(v[0]);
    }
};

bool LoadAscii(const std::vector<uint8_t>& bytes, const std::filesystem::path& dir, Model& out) {
    Lines r{std::string(bytes.begin(), bytes.end())};
    const int bones = r.Int();
    for (int i = 0; i < bones && r.ok; ++i) {
        Bone b;
        b.name = r.Next();
        b.parent = r.Int();
        const std::vector<float> p = r.Numbers();
        if (p.size() < 3) return false;
        b.pos = {p[0], p[1], p[2]};
        out.bones.push_back(std::move(b));
    }
    const int meshes = r.Int();
    for (int i = 0; i < meshes && r.ok; ++i) {
        Mesh mesh;
        const std::string name = r.Next();
        const int uvs = r.Int(), textures = r.Int();
        std::string diffuse;
        for (int t = 0; t < textures && r.ok; ++t) {
            const std::string file = r.Next();
            r.Int();
            if (t == 0) diffuse = file;
        }
        mesh.material = AddMaterial(name, diffuse, dir, out);
        const int verts = r.Int();
        for (int k = 0; k < verts && r.ok; ++k) {
            Vertex v;
            const std::vector<float> p = r.Numbers(), n = r.Numbers();
            if (p.size() < 3 || n.size() < 3) return false;
            v.pos = {p[0], p[1], p[2]};
            v.normal = {n[0], n[1], n[2]};
            r.Next();
            for (int u = 0; u < uvs; ++u) {
                const std::vector<float> t = r.Numbers();
                if (u == 0 && t.size() >= 2) v.u = t[0], v.v = t[1];
            }
            if (bones > 0) {
                const std::vector<float> ids = r.Numbers(), w = r.Numbers();
                for (size_t j = 0; j < std::min(ids.size(), w.size()); ++j) AddInfluence(v, static_cast<int>(ids[j]), w[j]);
            }
            mesh.vertices.push_back(v);
        }
        const int tris = r.Int();
        for (int k = 0; k < tris && r.ok; ++k) {
            const std::vector<float> t = r.Numbers();
            if (t.size() < 3) return false;
            for (int j = 0; j < 3; ++j) mesh.indices.push_back(static_cast<uint32_t>(t[static_cast<size_t>(j)]));
        }
        out.meshes.push_back(std::move(mesh));
    }
    return r.ok;
}

}

bool LoadXps(const std::filesystem::path& path, Model& out, std::string& err) {
    std::vector<uint8_t> bytes;
    if (!ReadFile(path, bytes) || bytes.size() < 16) {
        err = "Cannot read the model file";
        return false;
    }
    const bool ascii = Lower(Utf8(path.filename())).ends_with(".ascii");
    if (ascii ? LoadAscii(bytes, path.parent_path(), out) : LoadBinary(bytes, path.parent_path(), out)) return true;
    err = "Damaged XPS model";
    return false;
}

}
