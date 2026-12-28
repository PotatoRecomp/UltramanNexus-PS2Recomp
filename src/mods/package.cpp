#include "mods/package.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include <toml++/toml.hpp>

#include "mods/model.h"

namespace fs = std::filesystem;

namespace mods {

namespace {

constexpr int64_t kFormat = 1;
constexpr const char* kGame = "SLPS-20420";
constexpr const char* kManifest = "mod.toml";

constexpr std::array<uint32_t, 64> kRound = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

void HashBlock(std::array<uint32_t, 8>& h, const uint8_t* p) {
    std::array<uint32_t, 64> w{};
    for (size_t i = 0; i < 16; ++i) {
        w[i] = uint32_t{p[i * 4]} << 24 | uint32_t{p[i * 4 + 1]} << 16 | uint32_t{p[i * 4 + 2]} << 8 | p[i * 4 + 3];
    }
    for (size_t i = 16; i < 64; ++i) {
        const uint32_t a = w[i - 15], b = w[i - 2];
        w[i] = w[i - 16] + (std::rotr(a, 7) ^ std::rotr(a, 18) ^ (a >> 3)) + w[i - 7] +
               (std::rotr(b, 17) ^ std::rotr(b, 19) ^ (b >> 10));
    }
    std::array<uint32_t, 8> s = h;
    for (size_t i = 0; i < 64; ++i) {
        const uint32_t t1 = s[7] + (std::rotr(s[4], 6) ^ std::rotr(s[4], 11) ^ std::rotr(s[4], 25)) +
                            ((s[4] & s[5]) ^ (~s[4] & s[6])) + kRound[i] + w[i];
        const uint32_t t2 = (std::rotr(s[0], 2) ^ std::rotr(s[0], 13) ^ std::rotr(s[0], 22)) +
                            ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
        s = {t1 + t2, s[0], s[1], s[2], s[3] + t1, s[4], s[5], s[6]};
    }
    for (size_t i = 0; i < 8; ++i) h[i] += s[i];
}

std::string Sha256(const std::vector<uint8_t>& data) {
    std::array<uint32_t, 8> h = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    const size_t whole = data.size() / 64 * 64;
    for (size_t i = 0; i < whole; i += 64) HashBlock(h, data.data() + i);
    std::vector<uint8_t> tail(data.begin() + static_cast<std::ptrdiff_t>(whole), data.end());
    tail.push_back(0x80);
    while (tail.size() % 64 != 56) tail.push_back(0);
    const uint64_t bits = uint64_t{data.size()} * 8;
    for (int shift = 56; shift >= 0; shift -= 8) tail.push_back(static_cast<uint8_t>(bits >> shift));
    for (size_t i = 0; i < tail.size(); i += 64) HashBlock(h, tail.data() + i);
    std::string out;
    for (const uint32_t v : h) {
        for (int shift = 28; shift >= 0; shift -= 4) out += "0123456789abcdef"[v >> shift & 15];
    }
    return out;
}

std::string Clean(std::string text, size_t limit) {
    std::erase_if(text, [](char c) { return static_cast<unsigned char>(c) < 32 && c != '\n'; });
    if (text.size() > limit) {
        text.resize(limit);
        while (!text.empty() && (static_cast<unsigned char>(text.back()) & 0xC0) == 0x80) text.pop_back();
        if (!text.empty() && static_cast<unsigned char>(text.back()) >= 0xC0) text.pop_back();
    }
    return text;
}

std::string RelativeName(const fs::path& file, const fs::path& dir) {
    std::string name = Utf8(file.lexically_relative(dir));
    std::replace(name.begin(), name.end(), '\\', '/');
    return name;
}

bool HashFolder(const fs::path& dir, std::map<std::string, std::string>& out, std::string& err) {
    std::error_code ec;
    fs::recursive_directory_iterator it(dir, ec);
    for (const fs::recursive_directory_iterator end; !ec && it != end; it.increment(ec)) {
        const std::string name = RelativeName(it->path(), dir);
        if (it->is_symlink()) {
            err = name + " is a link, not a file";
            return false;
        }
        if (it->is_directory() || name == kManifest) continue;
        std::vector<uint8_t> data;
        if (!ReadFile(it->path(), data) || data.size() != it->file_size()) {
            err = "Cannot read " + name;
            return false;
        }
        out[name] = Sha256(data);
    }
    if (ec) err = "Cannot read the mod folder";
    return !ec;
}

}

bool SafeRelative(const std::string& name) {
    if (name.empty() || name[0] == '/' || name.find(':') != std::string::npos) return false;
    for (const fs::path& part : FromUtf8(name)) {
        if (part == "..") return false;
    }
    return true;
}

bool ReadManifest(const fs::path& file, Package& out, std::string& err) {
    std::ifstream f(file);
    toml::table t;
    try {
        t = toml::parse(f);
    } catch (const toml::parse_error& e) {
        err = "mod.toml, line " + std::to_string(e.source().begin.line) + ": " + std::string(e.description());
        return false;
    }
    if (t["format"].value_or(kFormat) > kFormat) {
        err = "This mod needs a newer version of the game port";
        return false;
    }
    if (t["game"].value_or(std::string(kGame)) != kGame) {
        err = "This mod is for another game";
        return false;
    }
    ModInfo& info = out.info;
    info.name = Clean(t["name"].value_or(info.name), 100);
    info.author = Clean(t["author"].value_or(std::string()), 100);
    info.version = Clean(t["version"].value_or(std::string()), 30);
    info.description = Clean(t["description"].value_or(std::string()), 1000);
    info.character = t["character"].value_or(std::string());
    if (info.character.empty()) {
        err = "mod.toml does not say which character it replaces";
        return false;
    }
    info.enabled = t["enabled"].value_or(false);
    info.keep_parts = t["keep_parts"].value_or(false);
    info.detail = static_cast<int>(std::clamp<int64_t>(t["quality"].value_or(int64_t{3}), 0, 3));
    if (const auto detail = t["detail"].value<std::string>()) {
        for (int i = 0; i < 4; ++i) {
            if (Lower(*detail) == Lower(kDetailNames[i])) info.detail = i;
        }
    }
    if (std::none_of(Characters().begin(), Characters().end(), [&](const Character& c) { return info.character == c.id; })) {
        err = "Unknown character in mod.toml: " + Clean(info.character, 40);
        return false;
    }
    out.model = t["model"].value_or(std::string());
    if (!SafeRelative(out.model) || !IsModelFile(FromUtf8(out.model))) {
        err = "mod.toml does not name a supported model file";
        return false;
    }
    if (const toml::table* files = t["files"].as_table()) {
        for (const auto& [name, hash] : *files) {
            out.hashes[std::string(name.str())] = Lower(hash.value_or(std::string()));
        }
        if (files->empty()) {
            err = "The file list in mod.toml is empty";
            return false;
        }
    }
    return true;
}

std::string ManifestText(const Package& package) {
    const ModInfo& info = package.info;
    std::ostringstream out;
    const auto line = [&](const char* key, const auto& value) { out << key << " = " << toml::value(value) << '\n'; };
    line("format", kFormat);
    line("game", std::string(kGame));
    line("name", info.name);
    line("author", info.author);
    line("version", info.version);
    line("description", info.description);
    line("character", info.character);
    line("model", package.model);
    line("detail", std::string(kDetailNames[std::clamp(info.detail, 0, 3)]));
    line("keep_parts", info.keep_parts);
    line("enabled", info.enabled);
    if (!package.hashes.empty()) {
        toml::table files;
        for (const auto& [name, hash] : package.hashes) files.insert(name, hash);
        out << '\n' << toml::table{{"files", files}} << '\n';
    }
    return out.str();
}

std::string VerifyFolder(const fs::path& dir, const std::map<std::string, std::string>& expected) {
    std::map<std::string, std::string> found;
    std::string err;
    if (!HashFolder(dir, found, err)) return err;
    for (const auto& [name, hash] : expected) {
        const auto it = found.find(name);
        if (it == found.end()) return name + " is missing";
        if (it->second != hash) return name + " is damaged or was changed";
    }
    for (const auto& [name, hash] : found) {
        if (!expected.contains(name)) return name + " is not in the mod's file list";
    }
    return {};
}

}
