#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace mods {

struct Character {
    const char* id;
    const char* name;
};

const std::vector<Character>& Characters();

enum class Check { None, Ok, Changed };

struct ModInfo {
    std::string id;
    std::string name;
    std::string author;
    std::string version;
    std::string description;
    std::string format;
    Check check = Check::None;
    std::string check_problem;
    std::string character = "jns";
    bool enabled = false;
    bool keep_parts = false;
    int detail = 3;
    std::string status;
    bool failed = false;
};

inline constexpr const char* kDetailNames[] = {"Low", "Medium", "High", "Full"};
inline constexpr uint32_t kDetailTriangles[] = {10000, 16000, 25000, 60000};
inline constexpr int kSharedDetail = 1;

void Init();
std::vector<ModInfo> List();
void Change(const ModInfo& mod);
void Remove(const std::string& id);
void InstallAsync(const std::filesystem::path& source);
bool Install(const std::filesystem::path& source, std::string& message);
bool Busy();
bool Active();
std::string Message();
std::filesystem::path Folder();

struct GameFile {
    uint32_t lsn = 0;
    uint32_t size = 0;
};
std::optional<GameFile> Redirect(const std::string& game_path);
bool FindTexture(uint64_t hash, uint32_t& width, uint32_t& height, std::vector<uint32_t>& rgba);

}
