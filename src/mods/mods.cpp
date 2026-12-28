#include "mods/mods.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>

#include "app/app.h"
#include "core/log.h"
#include "elf/iso9660.h"
#include "kernel/runtime.h"
#include "miniz.h"
#include "mods/package.h"
#include "mods/rws.h"

namespace fs = std::filesystem;

namespace mods {

namespace {

struct Entry : Package {
    std::shared_ptr<const std::vector<uint8_t>> rws;
    std::map<std::string, GameFile> files;
    int built_detail = 0;
};

std::mutex g_mu;
std::mutex g_convert_mu;
std::vector<Entry> g_mods;
std::unordered_map<uint64_t, ModTexture> g_textures;
std::string g_message;
std::atomic<int> g_jobs{0};
std::atomic<uint32_t> g_serial{0};

template <typename F>
void Background(F job) {
    g_jobs.fetch_add(1);
    std::thread([job = std::move(job)] {
        job();
        g_jobs.fetch_sub(1);
    }).detach();
}

Entry* FindLocked(const std::string& id) {
    for (Entry& e : g_mods) {
        if (e.info.id == id) return &e;
    }
    return nullptr;
}

int DetailLocked(const Entry& e) {
    const auto active = std::count_if(g_mods.begin(), g_mods.end(), [](const Entry& m) { return m.info.enabled; });
    const int detail = std::clamp(e.info.detail, 0, 3);
    return active > 1 ? std::min(detail, kSharedDetail) : detail;
}

std::vector<std::string> ResetOutdatedLocked() {
    std::vector<std::string> ids;
    for (Entry& e : g_mods) {
        if (!e.info.enabled || !e.rws || e.built_detail == DetailLocked(e)) continue;
        e.rws.reset();
        e.files.clear();
        e.info.status.clear();
        ids.push_back(e.info.id);
    }
    return ids;
}

void CreateFolder() {
    std::error_code ec;
    fs::create_directories(Folder(), ec);
#if defined(__ANDROID__)
    std::ofstream(Folder() / ".nomedia", std::ios::app);
#endif
}

void SaveLocked(const Entry& e) {
    std::ofstream f(Folder() / FromUtf8(e.info.id) / "mod.toml", std::ios::trunc);
    f << ManifestText(e);
}

struct Target {
    std::string character;
    bool armor = false;
};

std::optional<Target> TargetOf(const std::string& path) {
    const bool cutscene = path.starts_with("demo/");
    if ((!cutscene && !path.starts_with("chara/")) || !path.ends_with(".rws")) return std::nullopt;
    const size_t slash = path.rfind('/') + 1;
    std::string id = path.substr(slash, path.size() - slash - 4);
    Target t;
    t.armor = id.starts_with("ebL") || id.starts_with("ebR");
    if (t.armor) {
        id = id.substr(id.rfind('_') + 1);
    } else if (!cutscene) {
        const bool shared = path == "chara/jns/aps.rws" || path == "chara/blu/aps.rws";
        if (!shared && path != "chara/" + id + "/" + id + ".rws") return std::nullopt;
    }
    for (const Character& c : Characters()) {
        if (id == c.id) {
            t.character = id;
            return t;
        }
    }
    return std::nullopt;
}

std::string SafeName(const std::string& text) {
    std::string out;
    for (const char c : text) {
        const auto u = static_cast<unsigned char>(c);
        out += u < 32 || std::strchr("\\/:*?\"<>|", c) ? '_' : c;
    }
    while (!out.empty() && (out.back() == '.' || out.back() == ' ')) out.pop_back();
    return out.empty() ? "mod" : out;
}

void FixTexturePaths(Model& model, const fs::path& root) {
    std::map<std::string, fs::path> by_name, by_stem;
    bool scanned = false;
    std::error_code ec;
    for (Material& m : model.materials) {
        if (m.texture.empty() || !m.embedded.empty()) continue;
        std::string text = m.texture;
        std::replace(text.begin(), text.end(), '\\', '/');
        const fs::path path = FromUtf8(text);
        if (fs::is_regular_file(path, ec)) {
            m.texture = text;
            continue;
        }
        if (!scanned) {
            scanned = true;
            int left = 5000;
            for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
                 !ec && it != end && left-- > 0; it.increment(ec)) {
                if (it.depth() > 4) it.disable_recursion_pending();
                std::error_code file_ec;
                if (!it->is_regular_file(file_ec)) continue;
                by_name.try_emplace(Lower(Utf8(it->path().filename())), it->path());
                const std::string ext = Lower(Utf8(it->path().extension()));
                if (ext == ".png" || ext == ".tga" || ext == ".jpg" || ext == ".jpeg" || ext == ".dds" || ext == ".bmp") {
                    by_stem.try_emplace(Lower(Utf8(it->path().stem())), it->path());
                }
            }
        }
        const auto name = by_name.find(Lower(Utf8(path.filename())));
        const auto stem = by_stem.find(Lower(Utf8(path.stem())));
        if (name != by_name.end()) m.texture = Utf8(name->second);
        else if (stem != by_stem.end()) m.texture = Utf8(stem->second);
        else m.texture.clear();
    }
}

std::shared_ptr<const std::vector<uint8_t>> Prepare(const std::string& id) {
    std::lock_guard convert(g_convert_mu);
    ModInfo info;
    fs::path model_path;
    int detail = 0;
    {
        std::lock_guard lk(g_mu);
        const Entry* e = FindLocked(id);
        if (!e || !e->info.enabled) return nullptr;
        if (e->rws || e->info.failed) return e->rws;
        info = e->info;
        detail = DetailLocked(*e);
        model_path = Folder() / FromUtf8(id) / FromUtf8(e->model);
    }
    ps2::Runtime* rt = app::ActiveRuntime();
    if (!rt || !rt->iso) return nullptr;

    std::string err;
    Converted result;
    std::shared_ptr<const std::vector<uint8_t>> rws;
    try {
        std::vector<uint8_t> original, textures;
        Model model;
        const std::string path = info.character == "aps" ? "chara/jns/aps.rws" : "chara/" + info.character + "/" + info.character + ".rws";
        if (!ReadGameFile(*rt->iso, path, original) || !ReadGameFile(*rt->iso, "chara/jns/jns.rws", textures)) {
            err = "Cannot read the character from the game disc";
        } else if (LoadModel(model_path, model, err)) {
            FixTexturePaths(model, Folder() / FromUtf8(id));
            const ConvertOptions options{kDetailTriangles[detail], info.keep_parts};
            if (ConvertModel(model, original, textures, options, result, err)) {
                rws = std::make_shared<const std::vector<uint8_t>>(std::move(result.rws));
            }
        }
    } catch (const std::exception& e) {
        err = e.what();
    }

    std::lock_guard lk(g_mu);
    Entry* e = FindLocked(id);
    if (!e) return nullptr;
    const bool current = e->info.enabled && e->info.character == info.character && DetailLocked(*e) == detail &&
                         e->info.keep_parts == info.keep_parts;
    if (!current) return nullptr;
    if (!rws) {
        e->info.failed = true;
        e->info.status = err.empty() ? "Conversion failed" : err;
        LOGW("mods: %s: %s", id.c_str(), e->info.status.c_str());
        return nullptr;
    }
    for (ModTexture& t : result.textures) g_textures[t.hash] = std::move(t);
    e->rws = rws;
    e->built_detail = detail;
    e->info.status = std::to_string(result.triangles) + " triangles";
    if (result.triangles < result.source_triangles) e->info.status += " (from " + std::to_string(result.source_triangles) + ")";
    if (detail < e->info.detail) e->info.status += ". Limited to " + std::string(kDetailNames[detail]) + " while several mods are on";
    if (!result.note.empty()) e->info.status += ". " + result.note;
    LOGR("mods: %s -> %s, %u triangles, %u vertices, %zu bytes", id.c_str(), info.character.c_str(), result.triangles,
         result.vertices, rws->size());
    return rws;
}

void Verify(const std::string& id) {
    std::map<std::string, std::string> hashes;
    {
        std::lock_guard lk(g_mu);
        const Entry* e = FindLocked(id);
        if (!e || e->hashes.empty()) return;
        hashes = e->hashes;
    }
    const std::string problem = VerifyFolder(Folder() / FromUtf8(id), hashes);
    if (!problem.empty()) LOGW("mods: %s: %s", id.c_str(), problem.c_str());
    std::lock_guard lk(g_mu);
    if (Entry* e = FindLocked(id); e && e->hashes == hashes) {
        e->info.check = problem.empty() ? Check::Ok : Check::Changed;
        e->info.check_problem = problem;
    }
}

bool LiftSingleFolder(const fs::path& dir) {
    std::error_code ec;
    if (fs::exists(dir / "mod.toml", ec)) return true;
    fs::path inner;
    for (const auto& e : fs::directory_iterator(dir, ec)) {
        if (!e.is_directory() || !inner.empty()) return true;
        inner = e.path();
    }
    if (inner.empty() || !fs::exists(inner / "mod.toml", ec)) return true;
    const fs::path temp = dir / ".unpack";
    fs::rename(inner, temp, ec);
    std::vector<fs::path> children;
    for (const auto& e : fs::directory_iterator(temp, ec)) children.push_back(e.path());
    for (const fs::path& child : children) {
        if (!ec) fs::rename(child, dir / child.filename(), ec);
    }
    if (!ec) fs::remove(temp, ec);
    return !ec;
}

std::optional<GameFile> Mount(std::vector<uint8_t> bytes) {
    ps2::host::Iso9660Reader& iso = *app::ActiveRuntime()->iso;
    const std::string name = "MODELMOD/" + std::to_string(g_serial.fetch_add(1)) + ".RWS";
    const auto size = static_cast<uint32_t>(bytes.size());
    auto data = std::make_shared<const std::vector<uint8_t>>(std::move(bytes));
    if (!iso.mount_patched_file(name, size, {{0, size, 0, data}})) return std::nullopt;
    const auto entry = iso.find_file(name);
    return entry ? std::optional(GameFile{entry->lsn, entry->size}) : std::nullopt;
}

bool Unzip(const fs::path& zip, const fs::path& dir, std::string& err) {
    std::vector<uint8_t> bytes;
    mz_zip_archive za{};
    if (!ReadFile(zip, bytes) || !mz_zip_reader_init_mem(&za, bytes.data(), bytes.size(), 0)) {
        err = "Damaged ZIP file";
        return false;
    }
    const std::unique_ptr<mz_zip_archive, decltype(&mz_zip_reader_end)> close(&za, mz_zip_reader_end);
    uint64_t total = 0;
    for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&za); ++i) {
        mz_zip_archive_file_stat st;
        if (!mz_zip_reader_file_stat(&za, i, &st) || st.m_is_directory) continue;
        std::string name = st.m_filename;
        std::replace(name.begin(), name.end(), '\\', '/');
        total += st.m_uncomp_size;
        if (!SafeRelative(name) || total > (1ull << 30)) {
            err = "The ZIP file has unsafe or too many files";
            return false;
        }
        std::vector<uint8_t> data(static_cast<size_t>(st.m_uncomp_size));
        if (!data.empty() && !mz_zip_reader_extract_to_mem(&za, i, data.data(), data.size(), 0)) {
            err = "Cannot unpack " + name;
            return false;
        }
        const fs::path out = dir / FromUtf8(name);
        std::error_code ec;
        fs::create_directories(out.parent_path(), ec);
        std::ofstream f(out, std::ios::binary);
        f.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        if (!f) {
            err = "Cannot write " + name;
            return false;
        }
    }
    return true;
}

void CopyInto(const fs::path& file, const fs::path& from, const fs::path& to) {
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) return;
    fs::path rel = file.lexically_relative(from);
    if (rel.empty() || *rel.begin() == "..") rel = file.filename();
    fs::create_directories((to / rel).parent_path(), ec);
    fs::copy_file(file, to / rel, fs::copy_options::skip_existing, ec);
}

bool CopyModel(const fs::path& source, const fs::path& dir, std::string& err) {
    std::error_code ec;
    if (!fs::copy_file(source, dir / source.filename(), ec)) {
        err = "Cannot copy the model file";
        return false;
    }
    const std::string ext = Lower(Utf8(source.extension()));
    if (ext == ".glb" || ext == ".vrm") return true;
    const fs::path from = source.parent_path();
    if (ext == ".gltf" || ext == ".obj") {
        for (const auto& e : fs::directory_iterator(from, ec)) {
            const std::string other = Lower(Utf8(e.path().extension()));
            if ((ext == ".obj" && other == ".mtl") || (ext == ".gltf" && other == ".bin")) CopyInto(e.path(), from, dir);
        }
    }
    Model model;
    if (!LoadModel(source, model, err)) return false;
    FixTexturePaths(model, from);
    for (const Material& m : model.materials) {
        if (!m.texture.empty()) CopyInto(FromUtf8(m.texture), from, dir);
    }
    return true;
}

}

const std::vector<Character>& Characters() {
    static const std::vector<Character> list = {
        {"aps", "Nexus Anphans"}, {"jns", "Nexus Junis"}, {"blu", "Nexus Junis Blue"}, {"nxj", "The Next"}, {"noa", "Noa"},
        {"zag", "Dark Zagi"}, {"fst", "Dark Faust"}, {"mst", "Dark Mephisto"}, {"twi", "Dark Mephisto Zwei"}};
    return list;
}

fs::path Folder() {
#if defined(_WIN32)
    return app::StorageDir().parent_path() / "model_mods";
#else
    return app::StorageDir() / "model_mods";
#endif
}

bool Active() {
    std::lock_guard lk(g_mu);
    return std::any_of(g_mods.begin(), g_mods.end(), [](const Entry& e) { return e.info.enabled; });
}

bool Busy() { return g_jobs.load() > 0; }

std::string Message() {
    std::lock_guard lk(g_mu);
    return g_message;
}

std::vector<ModInfo> List() {
    std::lock_guard lk(g_mu);
    std::vector<ModInfo> out;
    for (const Entry& e : g_mods) {
        out.push_back(e.info);
        std::string ext = Lower(Utf8(FromUtf8(e.model).extension()));
        if (ext == ".mesh" || ext == ".ascii") ext = ".xps";
        for (const char c : ext.substr(ext.empty() ? 0 : 1)) out.back().format += static_cast<char>(c >= 'a' && c <= 'z' ? c - 32 : c);
    }
    std::sort(out.begin(), out.end(), [](const ModInfo& a, const ModInfo& b) { return a.id < b.id; });
    return out;
}

void Init() {
    CreateFolder();
    std::vector<std::string> active, listed;
    {
        std::lock_guard lk(g_mu);
        g_mods.clear();
        std::error_code ec;
        for (const auto& dir : fs::directory_iterator(Folder(), ec)) {
            const fs::path manifest = dir.path() / "mod.toml";
            if (!fs::exists(manifest, ec)) continue;
            Entry e;
            std::string err;
            e.info.id = e.info.name = Utf8(dir.path().filename());
            if (!ReadManifest(manifest, e, err)) {
                LOGW("mods: %s: %s", e.info.id.c_str(), err.c_str());
                continue;
            }
            if (!e.hashes.empty()) listed.push_back(e.info.id);
            if (e.info.enabled) active.push_back(e.info.id);
            g_mods.push_back(std::move(e));
        }
    }
    if (active.empty() && listed.empty()) return;
    Background([active, listed] {
        for (const std::string& id : active) Prepare(id);
        for (const std::string& id : listed) Verify(id);
    });
}

void Change(const ModInfo& mod) {
    std::vector<std::string> ids;
    {
        std::lock_guard lk(g_mu);
        Entry* e = FindLocked(mod.id);
        if (!e) return;
        const bool rebuild = e->info.character != mod.character || e->info.detail != mod.detail ||
                             e->info.keep_parts != mod.keep_parts || (mod.enabled && !e->info.enabled);
        e->info.character = mod.character;
        e->info.detail = mod.detail;
        e->info.keep_parts = mod.keep_parts;
        e->info.enabled = mod.enabled;
        if (rebuild) {
            e->rws.reset();
            e->files.clear();
            e->info.failed = false;
            e->info.status.clear();
        }
        if (mod.enabled) {
            for (Entry& other : g_mods) {
                if (&other != e && other.info.enabled && other.info.character == mod.character) {
                    other.info.enabled = false;
                    SaveLocked(other);
                }
            }
        }
        SaveLocked(*e);
        ids = ResetOutdatedLocked();
        if (mod.enabled && rebuild) ids.push_back(mod.id);
    }
    if (ids.empty()) return;
    Background([ids] {
        for (const std::string& id : ids) Prepare(id);
    });
}

void Remove(const std::string& id) {
    std::vector<std::string> ids;
    {
        std::lock_guard convert(g_convert_mu);
        std::lock_guard lk(g_mu);
        const Entry* e = FindLocked(id);
        if (!e) return;
        std::error_code ec;
        fs::remove_all(Folder() / FromUtf8(id), ec);
        std::erase_if(g_mods, [&](const Entry& m) { return m.info.id == id; });
        ids = ResetOutdatedLocked();
    }
    if (ids.empty()) return;
    Background([ids] {
        for (const std::string& other : ids) Prepare(other);
    });
}

bool Install(const fs::path& source, std::string& message) {
    std::error_code ec;
    const bool model_file = IsModelFile(source);
    if (!model_file && Lower(Utf8(source.extension())) != ".zip") {
        message = "Choose a mod ZIP or a model file";
        return false;
    }
    std::string name = Utf8(source.stem());
    if (Lower(name).ends_with(".mesh")) name.resize(name.size() - 5);
    if (Lower(name) == "generic_item" || Lower(name) == "xps") name = Utf8(source.parent_path().filename());
    const std::string base = SafeName(name);
    std::string id = base;
    CreateFolder();
    for (int n = 2; fs::exists(Folder() / FromUtf8(id), ec); ++n) id = base + " " + std::to_string(n);
    const fs::path dir = Folder() / FromUtf8(id);
    if (!fs::create_directory(dir, ec)) {
        message = "Cannot create the mod folder";
        return false;
    }

    std::string err;
    Entry e;
    e.info.name = id;
    bool ok = false;
    try {
        ok = model_file ? CopyModel(source, dir, err) : Unzip(source, dir, err);
        if (ok && !model_file) {
            const fs::path manifest = dir / "mod.toml";
            if (!LiftSingleFolder(dir)) {
                ok = false;
                err = "Cannot unpack the mod";
            } else if (!fs::exists(manifest, ec)) {
                ok = false;
                err = "This ZIP has no mod.toml, so there is no character to replace";
            } else {
                ok = ReadManifest(manifest, e, err);
            }
            if (ok && !e.hashes.empty()) {
                err = VerifyFolder(dir, e.hashes);
                ok = err.empty();
                e.info.check = Check::Ok;
            }
        }
        if (ok) {
            if (model_file) e.model = Utf8(source.filename());
            Model model;
            ok = LoadModel(dir / FromUtf8(e.model), model, err);
        }
    } catch (const std::exception& ex) {
        ok = false;
        err = ex.what();
    }
    if (!ok) {
        fs::remove_all(dir, ec);
        message = err;
        return false;
    }

    e.info.id = id;
    e.info.enabled = false;
    if (e.info.name.empty()) e.info.name = id;
    ModInfo info = e.info;
    {
        std::lock_guard lk(g_mu);
        g_mods.push_back(std::move(e));
        SaveLocked(g_mods.back());
    }
    if (model_file) {
        message = "Added " + info.name + ". Choose who it replaces, then turn it on";
        return true;
    }
    info.enabled = true;
    Change(info);
    message = "Installed " + info.name + (info.check == Check::Ok ? ", all files verified" : "");
    return true;
}

void InstallAsync(const fs::path& source) {
    {
        std::lock_guard lk(g_mu);
        g_message = "Installing " + Utf8(source.filename()) + "...";
    }
    Background([source] {
        std::string message;
        if (!Install(source, message)) message = "Install failed: " + message;
        LOGR("mods: %s", message.c_str());
        std::lock_guard lk(g_mu);
        g_message = message;
    });
}

std::optional<GameFile> Redirect(const std::string& game_path) {
    const std::optional<Target> target = TargetOf(game_path);
    if (!target) return std::nullopt;
    std::string id;
    {
        std::lock_guard lk(g_mu);
        for (const Entry& e : g_mods) {
            if (!e.info.enabled || (target->armor && e.info.keep_parts)) continue;
            const bool shared_armor = target->armor && e.info.character == "aps" && game_path.starts_with("chara/") &&
                                      (target->character == "jns" || target->character == "blu");
            if (e.info.character == target->character || shared_armor) id = e.info.id;
        }
    }
    if (id.empty()) return std::nullopt;
    const auto rws = Prepare(id);
    if (!rws) return std::nullopt;
    {
        std::lock_guard lk(g_mu);
        const Entry* e = FindLocked(id);
        if (!e) return std::nullopt;
        if (const auto it = e->files.find(game_path); it != e->files.end()) return it->second;
    }
    std::vector<uint8_t> original;
    if (!ReadGameFile(*app::ActiveRuntime()->iso, game_path, original)) return std::nullopt;
    const auto file = Mount(target->armor ? HideModel(original) : WithFramesOf(*rws, original));
    std::lock_guard lk(g_mu);
    if (Entry* e = FindLocked(id); e && file && e->rws == rws) e->files[game_path] = *file;
    return file;
}

bool FindTexture(uint64_t hash, uint32_t& width, uint32_t& height, std::vector<uint32_t>& rgba) {
    ModTexture tex;
    {
        std::lock_guard lk(g_mu);
        const auto it = g_textures.find(hash);
        if (it == g_textures.end()) return false;
        tex = it->second;
    }
    Image img;
    if (!LoadTexture(tex, img)) return false;
    for (uint32_t& px : img.rgba) px = (px & 0xFFFFFFu) | (((px >> 24) * 128u + 127u) / 255u << 24);
    width = img.width;
    height = img.height;
    rgba.swap(img.rgba);
    return true;
}

}
