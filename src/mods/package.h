#pragma once

#include <filesystem>
#include <map>
#include <string>

#include "mods/mods.h"

namespace mods {

struct Package {
    ModInfo info;
    std::string model;
    std::map<std::string, std::string> hashes;
};

bool SafeRelative(const std::string& name);
bool ReadManifest(const std::filesystem::path& file, Package& out, std::string& err);
std::string ManifestText(const Package& package);
std::string VerifyFolder(const std::filesystem::path& dir, const std::map<std::string, std::string>& expected);

}
