#pragma once

#include <memory>
#include <string>
#include <vector>

#include "mods/model.h"

namespace ps2::host {
class Iso9660Reader;
}

namespace mods {

struct ModTexture {
    uint64_t hash = 0;
    std::string file;
    std::vector<uint8_t> embedded;
    std::array<float, 4> color{1.0f, 1.0f, 1.0f, 1.0f};
    bool alpha = false;
};

struct Converted {
    std::vector<uint8_t> rws;
    std::vector<ModTexture> textures;
    uint32_t source_triangles = 0;
    uint32_t triangles = 0;
    uint32_t vertices = 0;
    std::string note;
};

struct ConvertOptions {
    uint32_t max_triangles = 8000;
    bool keep_parts = false;
};

bool ReadGameFile(ps2::host::Iso9660Reader& iso, const std::string& name, std::vector<uint8_t>& out);
bool LoadTexture(const ModTexture& tex, Image& out);
bool ConvertModel(Model& model, const std::vector<uint8_t>& original, const std::vector<uint8_t>& texture_template,
                  const ConvertOptions& options, Converted& out, std::string& err);
std::vector<uint8_t> WithFramesOf(const std::vector<uint8_t>& rws, const std::vector<uint8_t>& original);
std::vector<uint8_t> HideModel(const std::vector<uint8_t>& rws);

}
