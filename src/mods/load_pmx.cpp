#include <cstring>

#include "mods/model.h"

namespace mods {

namespace {

struct Reader {
    const std::vector<uint8_t>& b;
    size_t at = 0;
    bool ok = true;
    bool utf8 = false;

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
    int Index(int size, bool vertex = false) {
        if (size == 1) return vertex ? int{Get<uint8_t>()} : int{Get<int8_t>()};
        if (size == 2) return vertex ? int{Get<uint16_t>()} : int{Get<int16_t>()};
        return Get<int32_t>();
    }
    Vec3 Vec() {
        const float x = Get<float>(), y = Get<float>(), z = Get<float>();
        return {x, y, -z};
    }
    std::string Text() {
        const uint32_t n = Get<uint32_t>();
        const size_t start = at;
        Skip(n);
        if (!ok) return {};
        const char* p = reinterpret_cast<const char*>(b.data()) + start;
        if (utf8) return {p, n};
        std::u16string s(n / 2, u'\0');
        std::memcpy(s.data(), p, s.size() * 2);
        const std::u8string u = std::filesystem::path(s).u8string();
        return {reinterpret_cast<const char*>(u.data()), u.size()};
    }
};

}

bool LoadPmx(const std::filesystem::path& path, Model& out, std::string& err) {
    std::vector<uint8_t> bytes;
    if (!ReadFile(path, bytes) || bytes.size() < 20 || std::memcmp(bytes.data(), "PMX ", 4) != 0) {
        err = "Cannot read the PMX file";
        return false;
    }
    err = "Damaged PMX model";
    Reader r{bytes, 8};
    uint8_t info[8]{};
    const uint8_t count = r.Get<uint8_t>();
    for (int i = 0; i < count; ++i) {
        const uint8_t v = r.Get<uint8_t>();
        if (i < 8) info[i] = v;
    }
    r.utf8 = info[0] == 1;
    for (int i = 0; i < 4; ++i) r.Text();

    const uint32_t verts = r.Get<uint32_t>();
    if (!r.ok || verts > bytes.size() / 32) return false;
    std::vector<Vertex> all(verts);
    for (Vertex& v : all) {
        v.pos = r.Vec();
        v.normal = r.Vec();
        v.u = r.Get<float>();
        v.v = r.Get<float>();
        r.Skip(size_t{info[1]} * 16);
        const uint8_t type = r.Get<uint8_t>();
        const int bone_size = info[5];
        if (type == 0) {
            AddInfluence(v, r.Index(bone_size), 1.0f);
        } else if (type == 1 || type == 3) {
            const int a = r.Index(bone_size), b = r.Index(bone_size);
            const float w = r.Get<float>();
            AddInfluence(v, a, w);
            AddInfluence(v, b, 1.0f - w);
            if (type == 3) r.Skip(36);
        } else {
            int id[4];
            for (int& i : id) i = r.Index(bone_size);
            for (const int i : id) AddInfluence(v, i, r.Get<float>());
        }
        r.Skip(4);
        if (!r.ok) return false;
    }
    const uint32_t indices = r.Get<uint32_t>();
    if (!r.ok || indices > bytes.size()) return false;
    std::vector<uint32_t> index(indices);
    for (uint32_t& i : index) i = static_cast<uint32_t>(r.Index(info[2], true));

    const uint32_t textures = r.Get<uint32_t>();
    if (!r.ok || textures > 4096) return false;
    std::vector<std::string> names(textures);
    for (std::string& n : names) {
        n = r.Text();
        for (char& c : n) {
            if (c == '\\') c = '/';
        }
    }
    const uint32_t materials = r.Get<uint32_t>();
    if (!r.ok || materials > 4096) return false;
    size_t start = 0;
    for (uint32_t i = 0; i < materials; ++i) {
        Material m;
        m.name = r.Text();
        r.Text();
        for (float& c : m.color) c = r.Get<float>();
        r.Skip(16 + 12 + 1 + 16 + 4);
        const int tex = r.Index(info[3]);
        r.Index(info[3]);
        r.Skip(1);
        if (r.Get<uint8_t>() == 0) r.Index(info[3]);
        else r.Skip(1);
        r.Text();
        const uint32_t used = r.Get<uint32_t>();
        if (!r.ok || used > index.size() - start) return false;
        if (tex >= 0 && tex < static_cast<int>(names.size())) {
            m.texture = Utf8(path.parent_path() / FromUtf8(names[static_cast<size_t>(tex)]));
        }
        m.alpha = true;
        if (m.color[3] > 0.01f) {
            Mesh mesh;
            mesh.material = static_cast<int>(out.materials.size());
            mesh.vertices = all;
            mesh.indices.assign(index.begin() + static_cast<ptrdiff_t>(start),
                                index.begin() + static_cast<ptrdiff_t>(start + used));
            out.meshes.push_back(std::move(mesh));
        }
        if (!m.texture.empty()) m.color = {1.0f, 1.0f, 1.0f, m.color[3]};
        out.materials.push_back(std::move(m));
        start += used;
    }
    const uint32_t bones = r.Get<uint32_t>();
    if (!r.ok || bones > 65536) return false;
    for (uint32_t i = 0; i < bones; ++i) {
        Bone b;
        b.name = r.Text();
        r.Text();
        b.pos = r.Vec();
        b.parent = r.Index(info[5]);
        r.Skip(4);
        const uint16_t flags = r.Get<uint16_t>();
        if (flags & 0x0001) r.Index(info[5]);
        else r.Skip(12);
        if (flags & 0x0300) {
            r.Index(info[5]);
            r.Skip(4);
        }
        if (flags & 0x0400) r.Skip(12);
        if (flags & 0x0800) r.Skip(24);
        if (flags & 0x2000) r.Skip(4);
        if (flags & 0x0020) {
            r.Index(info[5]);
            r.Skip(8);
            const uint32_t links = r.Get<uint32_t>();
            for (uint32_t k = 0; k < links && r.ok; ++k) {
                r.Index(info[5]);
                if (r.Get<uint8_t>()) r.Skip(24);
            }
        }
        if (!r.ok) return false;
        out.bones.push_back(std::move(b));
    }
    err.clear();
    return true;
}

}
