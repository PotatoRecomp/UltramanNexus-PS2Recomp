#define CGLTF_IMPLEMENTATION
#include "cgltf.h"

#include <memory>
#include <unordered_map>

#include "mods/model.h"

namespace mods {

namespace {

using Mat = std::array<float, 16>;

Mat Mul(const Mat& a, const Mat& b) {
    Mat r{};
    for (int c = 0; c < 4; ++c) {
        for (int i = 0; i < 4; ++i) {
            for (int k = 0; k < 4; ++k) r[c * 4 + i] += a[k * 4 + i] * b[c * 4 + k];
        }
    }
    return r;
}

Vec3 Apply(const Mat& m, Vec3 p, float w) {
    return {m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12] * w, m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13] * w,
            m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14] * w};
}

int AddMaterial(const cgltf_data& data, const cgltf_material* src, const std::filesystem::path& dir, Model& out) {
    Material m;
    if (src->name) m.name = src->name;
    m.alpha = src->alpha_mode != cgltf_alpha_mode_opaque;
    const cgltf_texture* tex = nullptr;
    if (src->has_pbr_metallic_roughness) {
        const auto& pbr = src->pbr_metallic_roughness;
        std::copy(pbr.base_color_factor, pbr.base_color_factor + 4, m.color.begin());
        tex = pbr.base_color_texture.texture;
    } else if (src->has_pbr_specular_glossiness) {
        const auto& pbr = src->pbr_specular_glossiness;
        std::copy(pbr.diffuse_factor, pbr.diffuse_factor + 4, m.color.begin());
        tex = pbr.diffuse_texture.texture;
    }
    const cgltf_image* img = tex ? tex->image : nullptr;
    if (img && img->buffer_view) {
        const uint8_t* p = cgltf_buffer_view_data(img->buffer_view);
        if (p) m.embedded.assign(p, p + img->buffer_view->size);
    } else if (img && img->uri) {
        const std::string uri = img->uri;
        const size_t comma = uri.find(',');
        if (uri.starts_with("data:") && comma != std::string::npos) {
            const cgltf_size size = (uri.size() - comma - 1) / 4 * 3;
            size_t pad = 0;
            while (pad < 2 && uri[uri.size() - 1 - pad] == '=') ++pad;
            void* bytes = nullptr;
            cgltf_options opts{};
            if (size > pad && cgltf_load_buffer_base64(&opts, size - pad, uri.c_str() + comma + 1, &bytes) ==
                                  cgltf_result_success) {
                m.embedded.assign(static_cast<uint8_t*>(bytes), static_cast<uint8_t*>(bytes) + size - pad);
                free(bytes);
            }
        } else {
            std::string file = uri;
            file.resize(cgltf_decode_uri(file.data()));
            m.texture = Utf8(dir / FromUtf8(file));
        }
    }
    (void)data;
    out.materials.push_back(std::move(m));
    return static_cast<int>(out.materials.size()) - 1;
}

}

bool LoadGltf(const std::filesystem::path& path, Model& out, std::string& err) {
    std::vector<uint8_t> bytes;
    if (!ReadFile(path, bytes)) {
        err = "Cannot read the model file";
        return false;
    }
    cgltf_options opts{};
    cgltf_data* raw = nullptr;
    if (cgltf_parse(&opts, bytes.data(), bytes.size(), &raw) != cgltf_result_success) {
        err = "Damaged glTF file";
        return false;
    }
    const std::unique_ptr<cgltf_data, decltype(&cgltf_free)> data(raw, cgltf_free);
    for (cgltf_size i = 0; i < raw->extensions_required_count; ++i) {
        const std::string ext = raw->extensions_required[i];
        if (ext == "KHR_draco_mesh_compression" || ext == "EXT_meshopt_compression" || ext == "KHR_texture_basisu") {
            err = "This glTF uses " + ext + ", export it again without compression";
            return false;
        }
    }
    const std::filesystem::path dir = path.parent_path();
    for (cgltf_size i = 0; i < raw->buffers_count; ++i) {
        cgltf_buffer& b = raw->buffers[i];
        if (b.data || !b.uri || std::string(b.uri).starts_with("data:")) continue;
        std::string file = b.uri;
        file.resize(cgltf_decode_uri(file.data()));
        std::vector<uint8_t> ext;
        if (!ReadFile(dir / FromUtf8(file), ext) || ext.size() < b.size) {
            err = "Missing " + file + " next to the .gltf file";
            return false;
        }
        b.data = malloc(ext.size());
        std::copy(ext.begin(), ext.end(), static_cast<uint8_t*>(b.data));
        b.data_free_method = cgltf_data_free_method_memory_free;
    }
    if (cgltf_load_buffers(&opts, raw, nullptr) != cgltf_result_success || cgltf_validate(raw) != cgltf_result_success) {
        err = "Damaged glTF file";
        return false;
    }

    std::vector<Mat> world(raw->nodes_count);
    for (cgltf_size i = 0; i < raw->nodes_count; ++i) {
        const cgltf_node& n = raw->nodes[i];
        cgltf_node_transform_world(&n, world[i].data());
        Bone b;
        b.name = n.name ? n.name : "";
        b.parent = n.parent ? static_cast<int>(n.parent - raw->nodes) : -1;
        b.pos = {world[i][12], world[i][13], world[i][14]};
        out.bones.push_back(std::move(b));
    }
    std::unordered_map<const cgltf_material*, int> materials;

    for (cgltf_size ni = 0; ni < raw->nodes_count; ++ni) {
        const cgltf_node& node = raw->nodes[ni];
        if (!node.mesh) continue;
        std::vector<Mat> joints;
        std::vector<int> joint_nodes;
        if (node.skin) {
            for (cgltf_size j = 0; j < node.skin->joints_count; ++j) {
                Mat ibm{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
                if (node.skin->inverse_bind_matrices) {
                    cgltf_accessor_read_float(node.skin->inverse_bind_matrices, j, ibm.data(), 16);
                }
                const auto index = static_cast<size_t>(node.skin->joints[j] - raw->nodes);
                joints.push_back(Mul(world[index], ibm));
                joint_nodes.push_back(static_cast<int>(index));
            }
        }
        for (cgltf_size pi = 0; pi < node.mesh->primitives_count; ++pi) {
            const cgltf_primitive& prim = node.mesh->primitives[pi];
            if (prim.type != cgltf_primitive_type_triangles && prim.type != cgltf_primitive_type_triangle_strip) continue;
            const cgltf_accessor *pos = nullptr, *nrm = nullptr, *uv = nullptr, *jnt[2]{}, *wgt[2]{};
            cgltf_int uv_set = 0;
            if (prim.material && prim.material->has_pbr_metallic_roughness) {
                uv_set = prim.material->pbr_metallic_roughness.base_color_texture.texcoord;
            }
            for (cgltf_size a = 0; a < prim.attributes_count; ++a) {
                const cgltf_attribute& at = prim.attributes[a];
                if (at.type == cgltf_attribute_type_position) pos = at.data;
                else if (at.type == cgltf_attribute_type_normal) nrm = at.data;
                else if (at.type == cgltf_attribute_type_texcoord && at.index == uv_set) uv = at.data;
                else if (at.type == cgltf_attribute_type_joints && at.index < 2) jnt[at.index] = at.data;
                else if (at.type == cgltf_attribute_type_weights && at.index < 2) wgt[at.index] = at.data;
            }
            if (!pos) continue;
            Mesh mesh;
            if (prim.material) {
                auto [it, fresh] = materials.try_emplace(prim.material, -1);
                if (fresh) it->second = AddMaterial(*raw, prim.material, dir, out);
                mesh.material = it->second;
            }
            mesh.vertices.resize(pos->count);
            for (cgltf_size i = 0; i < pos->count; ++i) {
                Vertex& v = mesh.vertices[i];
                float f[4]{};
                cgltf_accessor_read_float(pos, i, f, 3);
                const Vec3 p{f[0], f[1], f[2]};
                Vec3 n{0, 0, 0};
                if (nrm && cgltf_accessor_read_float(nrm, i, f, 3)) n = {f[0], f[1], f[2]};
                if (uv && cgltf_accessor_read_float(uv, i, f, 2)) v.u = f[0], v.v = f[1];
                float total = 0.0f;
                for (int s = 0; s < 2 && !joints.empty(); ++s) {
                    if (!jnt[s] || !wgt[s]) continue;
                    cgltf_uint j[4]{};
                    float w[4]{};
                    cgltf_accessor_read_uint(jnt[s], i, j, 4);
                    cgltf_accessor_read_float(wgt[s], i, w, 4);
                    for (int k = 0; k < 4; ++k) {
                        if (w[k] <= 0.0f || j[k] >= joints.size()) continue;
                        v.pos = v.pos + Apply(joints[j[k]], p, 1.0f) * w[k];
                        v.normal = v.normal + Apply(joints[j[k]], n, 0.0f) * w[k];
                        total += w[k];
                        AddInfluence(v, joint_nodes[j[k]], w[k]);
                    }
                }
                if (total > 0.0f) {
                    v.pos = v.pos * (1.0f / total);
                } else {
                    v.pos = Apply(world[ni], p, 1.0f);
                    v.normal = Apply(world[ni], n, 0.0f);
                    AddInfluence(v, static_cast<int>(ni), 1.0f);
                }
            }
            const cgltf_size count = prim.indices ? prim.indices->count : pos->count;
            auto index = [&](cgltf_size i) {
                return static_cast<uint32_t>(prim.indices ? cgltf_accessor_read_index(prim.indices, i) : i);
            };
            if (prim.type == cgltf_primitive_type_triangles) {
                for (cgltf_size i = 0; i + 2 < count; i += 3) {
                    mesh.indices.insert(mesh.indices.end(), {index(i), index(i + 1), index(i + 2)});
                }
            } else {
                for (cgltf_size i = 0; i + 2 < count; ++i) {
                    mesh.indices.insert(mesh.indices.end(), {index(i), index(i + 1 + (i & 1)), index(i + 2 - (i & 1))});
                }
            }
            out.meshes.push_back(std::move(mesh));
        }
    }
    return true;
}

}
