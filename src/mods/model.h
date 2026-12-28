#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace mods {

struct Vec3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;
};

inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 Cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float Length(Vec3 a);
Vec3 Normalize(Vec3 a);

struct Vertex {
    Vec3 pos;
    Vec3 normal;
    float u = 0.0f, v = 0.0f;
    std::array<int, 4> bone{-1, -1, -1, -1};
    std::array<float, 4> weight{};
};

struct Bone {
    std::string name;
    int parent = -1;
    Vec3 pos;
};

struct Material {
    std::string name;
    std::string texture;
    std::vector<uint8_t> embedded;
    std::array<float, 4> color{1.0f, 1.0f, 1.0f, 1.0f};
    bool alpha = false;
};

struct Mesh {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    int material = -1;
};

struct Model {
    std::vector<Bone> bones;
    std::vector<Material> materials;
    std::vector<Mesh> meshes;
};

struct Image {
    uint32_t width = 0, height = 0;
    std::vector<uint32_t> rgba;
};

void AddInfluence(Vertex& v, int bone, float weight);

bool LoadModel(const std::filesystem::path& path, Model& out, std::string& err);
bool LoadGltf(const std::filesystem::path& path, Model& out, std::string& err);
bool LoadUfbx(const std::filesystem::path& path, Model& out, std::string& err);
bool LoadXps(const std::filesystem::path& path, Model& out, std::string& err);
bool LoadPmx(const std::filesystem::path& path, Model& out, std::string& err);

bool IsModelFile(const std::filesystem::path& path);
bool ReadFile(const std::filesystem::path& path, std::vector<uint8_t>& out);
bool DecodeImage(const std::vector<uint8_t>& bytes, Image& out);

std::string Utf8(const std::filesystem::path& path);
std::filesystem::path FromUtf8(const std::string& text);
std::string Lower(std::string text);

}
