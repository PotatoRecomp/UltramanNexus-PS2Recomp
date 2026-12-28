#include "ufbx.h"

#include <memory>
#include <unordered_map>

#include "mods/model.h"

namespace mods {

namespace {

Vec3 To(ufbx_vec3 v) { return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)}; }
std::string To(ufbx_string s) { return {s.data, s.length}; }

int AddMaterial(const ufbx_material* src, const std::filesystem::path& dir, Model& out) {
    Material m;
    m.name = To(src->name);
    const ufbx_material_map& pbr = src->pbr.base_color;
    const ufbx_material_map& fbx = src->fbx.diffuse_color;
    const ufbx_material_map& map = pbr.texture ? pbr : fbx;
    const ufbx_texture* tex = map.texture;
    if (tex && tex->type != UFBX_TEXTURE_FILE && tex->file_textures.count) tex = tex->file_textures.data[0];
    if (tex) {
        if (tex->content.size) {
            const auto* p = static_cast<const uint8_t*>(tex->content.data);
            m.embedded.assign(p, p + tex->content.size);
        }
        const std::string rel = To(tex->relative_filename);
        m.texture = rel.empty() ? To(tex->filename) : Utf8(dir / FromUtf8(rel));
    } else {
        const ufbx_material_map& c = pbr.has_value ? pbr : fbx;
        if (c.has_value) {
            m.color = {static_cast<float>(c.value_vec4.x), static_cast<float>(c.value_vec4.y),
                       static_cast<float>(c.value_vec4.z), 1.0f};
        }
    }
    m.alpha = src->pbr.opacity.texture || src->fbx.transparency_color.texture || src->fbx.transparency_factor.texture;
    out.materials.push_back(std::move(m));
    return static_cast<int>(out.materials.size()) - 1;
}

}

bool LoadUfbx(const std::filesystem::path& path, Model& out, std::string& err) {
    ufbx_load_opts opts{};
    opts.target_axes = ufbx_axes_right_handed_y_up;
    opts.target_unit_meters = 1.0f;
    opts.generate_missing_normals = true;
    opts.load_external_files = true;
    opts.ignore_missing_external_files = true;
    opts.obj_search_mtl_by_filename = true;
    opts.ignore_animation = true;
    ufbx_error error;
    const std::string file = Utf8(path);
    const std::unique_ptr<ufbx_scene, decltype(&ufbx_free_scene)> scene(
        ufbx_load_file_len(file.data(), file.size(), &opts, &error), ufbx_free_scene);
    if (!scene) {
        err = "Cannot read the model: " + To(error.description);
        return false;
    }
    const std::filesystem::path dir = path.parent_path();
    for (const ufbx_node* n : scene->nodes) {
        out.bones.push_back({To(n->name), n->parent ? static_cast<int>(n->parent->typed_id) : -1,
                             To(ufbx_transform_position(&n->node_to_world, {}))});
    }
    std::unordered_map<const ufbx_material*, int> materials;

    for (const ufbx_node* n : scene->nodes) {
        const ufbx_mesh* src = n->mesh;
        if (!src || !n->visible) continue;
        const ufbx_skin_deformer* skin = src->skin_deformers.count ? src->skin_deformers.data[0] : nullptr;
        std::vector<uint32_t> tri(src->max_face_triangles * 3);
        const size_t groups = std::max<size_t>(src->materials.count, 1);
        for (size_t mi = 0; mi < groups; ++mi) {
            Mesh mesh;
            const ufbx_material* mat = mi < n->materials.count ? n->materials.data[mi]
                                       : mi < src->materials.count ? src->materials.data[mi] : nullptr;
            if (mat) {
                auto [it, fresh] = materials.try_emplace(mat, -1);
                if (fresh) it->second = AddMaterial(mat, dir, out);
                mesh.material = it->second;
            }
            for (size_t fi = 0; fi < src->num_faces; ++fi) {
                if (src->materials.count > 1 && src->face_material.count && src->face_material.data[fi] != mi) continue;
                const uint32_t tris = ufbx_triangulate_face(tri.data(), tri.size(), src, src->faces.data[fi]);
                for (uint32_t k = 0; k < tris * 3; ++k) {
                    const uint32_t ix = tri[k];
                    const uint32_t vert = src->vertex_indices.data[ix];
                    Vertex v;
                    ufbx_matrix to_world = n->geometry_to_world;
                    if (skin && vert < skin->vertices.count) {
                        to_world = ufbx_get_skin_vertex_matrix(skin, vert, &n->geometry_to_world);
                        const ufbx_skin_vertex sv = skin->vertices.data[vert];
                        for (uint32_t w = 0; w < sv.num_weights; ++w) {
                            const ufbx_skin_weight sw = skin->weights.data[sv.weight_begin + w];
                            const ufbx_node* bone = skin->clusters.data[sw.cluster_index]->bone_node;
                            if (bone) AddInfluence(v, static_cast<int>(bone->typed_id), static_cast<float>(sw.weight));
                        }
                    }
                    if (v.weight == std::array<float, 4>{}) AddInfluence(v, static_cast<int>(n->typed_id), 1.0f);
                    v.pos = To(ufbx_transform_position(&to_world, ufbx_get_vertex_vec3(&src->vertex_position, ix)));
                    if (src->vertex_normal.exists) {
                        const ufbx_matrix nm = ufbx_matrix_for_normals(&to_world);
                        v.normal = To(ufbx_transform_direction(&nm, ufbx_get_vertex_vec3(&src->vertex_normal, ix)));
                    }
                    if (src->vertex_uv.exists) {
                        const ufbx_vec2 uv = ufbx_get_vertex_vec2(&src->vertex_uv, ix);
                        v.u = static_cast<float>(uv.x);
                        v.v = 1.0f - static_cast<float>(uv.y);
                    }
                    mesh.indices.push_back(static_cast<uint32_t>(mesh.vertices.size()));
                    mesh.vertices.push_back(v);
                }
            }
            out.meshes.push_back(std::move(mesh));
        }
    }
    return true;
}

}
