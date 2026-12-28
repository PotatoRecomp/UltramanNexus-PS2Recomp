#include "app/app.h"
#include "cpu/ee_abi.h"
#include "cpu/ee_ops.h"
#include "gpu/texture_dumper.h"
#include "hw/gif_gs.h"
#include "hw/gs_ext.h"
#include "hw/gs_hw_stream.h"
#include "kernel/runtime.h"
#include "mods/mods.h"
#include "translated_textures.h"
#include "video/mpeg_decoder.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#if defined(__ANDROID__)
#include <jni.h>
#endif

namespace nexus {

bool g_cheat_unlimited_hp = false;
bool g_cheat_unlock_all = false;

bool IsPicture43();

namespace {

using Vertex = ps2::hw::GsHwVertex;

constexpr uint32_t kRwParallel = 2u;
constexpr uint32_t kRwFrameUpdateObjects = 0x00287F70u;
constexpr uint32_t kMainCamPtr = 0x0043B4E0u;
constexpr uint32_t kSpriteListHead = 0x0043C798u;
constexpr uint32_t kLogoStatePtr = 0x00442680u;
constexpr uint32_t kGFlagMgrPtr = 0x00443348u;
constexpr uint32_t kAnalyzeStatePtr = 0x00446D70u;
constexpr uint32_t kVoBufCountPtr = 0x00367324u;
constexpr uint32_t kBackBufferTexPtr = 0x0043B500u;
constexpr uint32_t kScreenCaptureTexPtr = 0x0043EFF8u;
constexpr uint32_t kOffscreenTexPtr = 0x004425DCu;

void ApplyUnlockAll(ps2::Runtime* rt) {
    if (!rt || rt->rdram_storage.size() < kGFlagMgrPtr + 32u) return;
    auto read_u32 = [&](uint32_t addr) -> uint32_t {
        uint32_t v = 0u;
        if (addr + 4u <= rt->rdram_storage.size()) {
            std::memcpy(&v, rt->rdram_storage.data() + addr, sizeof(v));
        }
        return v;
    };

    const uint32_t flags_ptr = read_u32(kGFlagMgrPtr + 0u) & 0x01FFFFFFu;
    const int32_t flags_num = static_cast<int32_t>(read_u32(kGFlagMgrPtr + 8u));
    if (flags_ptr != 0u && flags_num >= 48 &&
        static_cast<size_t>(flags_ptr) + static_cast<size_t>(flags_num) <= rt->rdram_storage.size()) {
        uint8_t* flags = rt->rdram_storage.data() + flags_ptr;
        // Hidden characters + secret_open
        for (int i = 0; i <= 9; ++i) flags[i] = 1u;
        // Night Raider missions, Secret File, Staff Roll, Nexus clear
        flags[14] = 1u;
        flags[16] = 1u;
        flags[17] = 1u;
        flags[18] = 1u;
        flags[19] = 1u;
        flags[21] = 1u;
        flags[22] = 1u;
        // Battle Mode clear flags (bt_jns..bt_aps)
        for (int i = 23; i <= 37; ++i) flags[i] = 1u;
        // Deunamist Select + route clear flags
        for (int i = 44; i <= 47; ++i) flags[i] = 1u;
    }

    const uint32_t counts_ptr = read_u32(kGFlagMgrPtr + 16u) & 0x01FFFFFFu;
    const int32_t counts_num = static_cast<int32_t>(read_u32(kGFlagMgrPtr + 24u));
    if (counts_ptr != 0u && counts_num >= 61 &&
        static_cast<size_t>(counts_ptr) + static_cast<size_t>(counts_num) * 2u <= rt->rdram_storage.size()) {
        auto write_u16 = [&](int idx, uint16_t val) {
            std::memcpy(rt->rdram_storage.data() + counts_ptr + static_cast<size_t>(idx) * 2u, &val, sizeof(val));
        };
        // Unlock all 45 Secret File cards (card_1..3 and card_view1..3)
        write_u16(52, 0xFFFFu);
        write_u16(53, 0xFFFFu);
        write_u16(54, 0x1FFFu);
        write_u16(58, 0xFFFFu);
        write_u16(59, 0xFFFFu);
        write_u16(60, 0x1FFFu);
    }
}

std::atomic<int64_t> g_last_movie_43_ns{0};

bool IsSqueezedUiBarTex(std::string_view name) {
    return name == "ana_07" || name == "cic00" || name == "cic05" || name == "cic17" ||
           name == "t_result00" || name == "t_result01" || name == "t_result05" ||
           name == "t_result06" || name == "t_result08" || name == "option00" ||
           name == "option01" || name == "card_01" || name == "card_07" ||
           name == "card_08" || name == "pa_nex00" || name == "p01" ||
           name == "vs_sel00";
}

bool StartsWith(std::string_view s, std::string_view prefix) {
    return s.size() >= prefix.size() && s.substr(0, prefix.size()) == prefix;
}

float MainFbHeight(ps2::CpuContext& ctx) {
    const uint32_t cam = ps2::mem::read32(ctx, kMainCamPtr);
    if (cam != 0u) {
        const uint32_t raster = ps2::mem::read32(ctx, cam + 96u);
        if (raster != 0u) {
            const int32_t h = static_cast<int32_t>(ps2::mem::read32(ctx, raster + 16u));
            if (h > 0) return static_cast<float>(h);
        }
    }
    return 224.0f;
}

std::string ReadGuestString(ps2::CpuContext& ctx, uint32_t addr, size_t max_len) {
    std::string out;
    out.reserve(max_len);
    for (size_t i = 0; i < max_len; ++i) {
        const char ch = static_cast<char>(ps2::mem::read8(ctx, addr + static_cast<uint32_t>(i)));
        if (ch == '\0') break;
        out.push_back(ch);
    }
    return out;
}

float ReadGuestF32(ps2::CpuContext& ctx, uint32_t addr) {
    const uint32_t bits = ps2::mem::read32(ctx, addr);
    float val = 0.0f;
    std::memcpy(&val, &bits, sizeof(float));
    return val;
}

void WriteGuestF32(ps2::CpuContext& ctx, uint32_t addr, float val) {
    uint32_t bits = 0u;
    std::memcpy(&bits, &val, sizeof(float));
    ps2::mem::write32(ctx, addr, bits);
}

class ScopedSqueeze2dCmd {
public:
    ScopedSqueeze2dCmd(ps2::CpuContext& ctx, uint32_t cmd, bool is_quad) : ctx_(ctx), cmd_(cmd) {
        if (cmd == 0u) return;
        ps2::Runtime* rt = app::ActiveRuntime();
        const float k = (rt && rt->gif_gs) ? rt->gif_gs->widescreen_2d() : 1.0f;
        if (k >= 0.999f) return;
        // Only squeeze commands that keep ZTEST enabled; ZTEST=0 draws are already squeezed by GifGs.
        if (ps2::mem::read32(ctx, cmd + 128u) == 0u) return;
        const uint32_t cmd_tex = ps2::mem::read32(ctx, cmd + 4u);
        if (cmd_tex != 0u &&
            (cmd_tex == ps2::mem::read32(ctx, kBackBufferTexPtr) ||
             cmd_tex == ps2::mem::read32(ctx, kScreenCaptureTexPtr) ||
             cmd_tex == ps2::mem::read32(ctx, kOffscreenTexPtr))) {
            return;
        }

        constexpr float kDispW = 512.0f;
        constexpr float kCx = 256.0f;
        const float disp_h = MainFbHeight(ctx);
        auto is_full_width = [](float minx, float maxx) {
            return (maxx - minx) >= kDispW * 0.9f;
        };

        if (ps2::mem::read32(ctx, cmd + 16u) != 0u) {
            const uint32_t offsets_quad[4] = {32u, 40u, 48u, 56u};
            const uint32_t offsets_spr[2] = {32u, 48u};
            const uint32_t* offs = is_quad ? offsets_quad : offsets_spr;
            const int count = is_quad ? 4 : 2;
            float minx = 1e9f, maxx = -1e9f;
            for (int i = 0; i < count; ++i) {
                const float x = ReadGuestF32(ctx, cmd + offs[i]);
                minx = std::min(minx, x);
                maxx = std::max(maxx, x);
            }
            if (is_full_width(minx, maxx)) return;
            for (int i = 0; i < count; ++i) {
                const uint32_t addr = cmd + offs[i];
                const uint32_t bits = ps2::mem::read32(ctx, addr);
                float x = 0.0f;
                std::memcpy(&x, &bits, sizeof(float));
                saved_[saved_count_++] = {addr, bits};
                WriteGuestF32(ctx, addr, kCx + (x - kCx) * k);
            }
            return;
        }

        float raw_w = ReadGuestF32(ctx, cmd + 64u);
        float raw_h = ReadGuestF32(ctx, cmd + 68u);
        if (raw_w == 0.0f && raw_h == 0.0f) {
            if (cmd_tex != 0u) {
                const uint32_t raster = ps2::mem::read32(ctx, cmd_tex);
                if (raster != 0u) {
                    raw_w = static_cast<float>(static_cast<int32_t>(ps2::mem::read32(ctx, raster + 12u)));
                    raw_h = static_cast<float>(static_cast<int32_t>(ps2::mem::read32(ctx, raster + 16u)));
                }
            }
        }
        const float scale_x = ReadGuestF32(ctx, cmd + 80u);
        const float scale_y = ReadGuestF32(ctx, cmd + 84u);
        const float signed_w = raw_w * scale_x;
        const float eff_h = std::fabs(raw_h * scale_y);
        const float x = ReadGuestF32(ctx, cmd + 32u);
        const float pivot_x = ReadGuestF32(ctx, cmd + 88u);
        const float x0 = x - signed_w * pivot_x;
        const float x1 = x0 + signed_w;
        if (is_full_width(std::min(x0, x1), std::max(x0, x1))) {
            const bool squeeze_bar = eff_h < disp_h * 0.85f && cmd_tex != 0u &&
                                     IsSqueezedUiBarTex(ReadGuestString(ctx, cmd_tex + 16u, 32u));
            if (!squeeze_bar) return;
        }

        saved_[saved_count_++] = {cmd + 32u, ps2::mem::read32(ctx, cmd + 32u)};
        saved_[saved_count_++] = {cmd + 80u, ps2::mem::read32(ctx, cmd + 80u)};
        WriteGuestF32(ctx, cmd + 32u, kCx + (x - kCx) * k);
        WriteGuestF32(ctx, cmd + 80u, scale_x * k);
    }

    ~ScopedSqueeze2dCmd() {
        for (int i = 0; i < saved_count_; ++i) {
            ps2::mem::write32(ctx_, saved_[i].first, saved_[i].second);
        }
    }

private:
    ps2::CpuContext& ctx_;
    uint32_t cmd_ = 0u;
    std::pair<uint32_t, uint32_t> saved_[4]{};
    int saved_count_ = 0;
};

struct CameraViewState {
    float base_vx = 0.0f;
    float synced_widen = 1.0f;
    bool in_begin_update = false;
};

std::unordered_map<uint32_t, CameraViewState> g_cam_views;

float WindowWiden(ps2::CpuContext& ctx, uint32_t cam) {
    constexpr float kBaseAspect = 4.0f / 3.0f;
    if (nexus::IsPicture43()) return 1.0f;
    const uint32_t fb_raster = ps2::mem::read32(ctx, cam + 96u);
    if (fb_raster == 0u || ps2::mem::read32(ctx, cam + 20u) == kRwParallel) return 1.0f;
    const int32_t fb_w = static_cast<int32_t>(ps2::mem::read32(ctx, fb_raster + 12u));
    const int32_t fb_h = static_cast<int32_t>(ps2::mem::read32(ctx, fb_raster + 16u));
    if (fb_w < 256 || fb_h < 200) return 1.0f;
    const float aspect = app::OutputAspect();
    return aspect > kBaseAspect + 0.01f ? aspect / kBaseAspect : 1.0f;
}

void UpdateParentFrame(ps2::CpuContext& ctx, uint32_t cam, uint32_t ret_pc) {
    const uint32_t parent_frame = ps2::mem::read32(ctx, cam + 4u);
    if (parent_frame == 0u) return;
    const uint64_t saved_a0 = ctx.gpr[4].u64[0];
    const uint64_t saved_ra = ctx.gpr[31].u64[0];
    ctx.gpr[4].s64[0] = ps2::ops::sext32(parent_frame);
    ctx.gpr[31].s64[0] = ps2::ops::sext32(ret_pc);
    if (ctx.rt) {
        if (ps2::RecompFn fn = ctx.rt->lookup_fn(kRwFrameUpdateObjects)) {
            fn(ctx);
        } else {
            ps2::call_indirect(ctx, ret_pc - 8u, kRwFrameUpdateObjects);
        }
    }
    ctx.gpr[4].u64[0] = saved_a0;
    ctx.gpr[31].u64[0] = saved_ra;
}

void WriteCameraViewX(ps2::CpuContext& ctx, uint32_t cam, float vx) {
    const float inv_vx = (vx != 0.0f) ? (1.0f / vx) : 0.0f;
    uint32_t vx_bits = 0u, ivx_bits = 0u;
    std::memcpy(&vx_bits, &vx, sizeof(float));
    std::memcpy(&ivx_bits, &inv_vx, sizeof(float));
    ps2::mem::write32(ctx, cam + 104u, vx_bits);
    ps2::mem::write32(ctx, cam + 112u, ivx_bits);
}

void InsetAxis(Vertex* t, float Vertex::*pos, float Vertex::*tex, uint32_t tex_dim, bool atlas_only) {
    const float lo = std::min({t[0].*pos, t[1].*pos, t[2].*pos}), hi = std::max({t[0].*pos, t[1].*pos, t[2].*pos});
    if (hi - lo < 2.0f) return;
    float at_lo = 0.0f, at_hi = 0.0f;
    bool has_lo = false, has_hi = false;
    for (int i = 0; i < 3; ++i) {
        const bool low = t[i].*pos == lo;
        if (!low && t[i].*pos != hi) return;
        float& value = low ? at_lo : at_hi;
        bool& known = low ? has_lo : has_hi;
        if (known && std::fabs(value - t[i].*tex) > 1e-6f) return;
        value = t[i].*tex;
        known = true;
    }
    const float q_scale = (std::fabs(t[0].q) > 1e-7f) ? std::fabs(t[0].q) : 1.0f;
    const float span = std::fabs(at_hi - at_lo);
    if (span <= 1e-9f) return;
    if (atlas_only && (span / q_scale) >= 0.95f) return;
    const float half_px = span / (hi - lo) * 0.5f;
    const float half_texel = (tex_dim > 0u) ? (0.5f / static_cast<float>(tex_dim)) * q_scale : 0.0f;
    const float mag = std::min(std::max(half_px, half_texel), span * 0.25f);
    const float shift = (at_hi >= at_lo) ? mag : -mag;
    for (int i = 0; i < 3; ++i) t[i].*tex += t[i].*pos == lo ? shift : -shift;
}

// Inset sprite/glyph UVs by at least half a texel so bilinear sampling doesn't bleed neighbouring atlas glyphs.
class SpriteEdges final : public ps2::gs::Extension {
public:
    bool WantsStreamHooks() const override { return false; }
    bool DepthTestedIs3D() const override { return true; }
    void FrameEnd(ps2::hw::GsHwFrame& frame) override {
        if (!video::MovieOpen() && frame.vertices.size() >= 150u) {
            g_last_movie_43_ns.store(0, std::memory_order_relaxed);
        }
        if (video::MovieOpen()) {
            for (ps2::hw::GsHwBatch& b : frame.batches) {
                if (!b.tme || b.tex_is_rt || !b.fst || b.tex_w == 0u || b.tex_h == 0u) continue;
                const size_t end = std::min<size_t>(size_t{b.first_vertex} + b.vertex_count, frame.vertices.size());
                if (b.first_vertex >= end) continue;
                float min_u = 1e9f, max_u = -1e9f, min_v = 1e9f, max_v = -1e9f;
                for (size_t i = b.first_vertex; i < end; ++i) {
                    const Vertex& v = frame.vertices[i];
                    min_u = std::min(min_u, v.u);
                    max_u = std::max(max_u, v.u);
                    min_v = std::min(min_v, v.v);
                    max_v = std::max(max_v, v.v);
                }
                const float u0 = min_u * static_cast<float>(b.tex_w);
                const float u1 = max_u * static_cast<float>(b.tex_w);
                const float v0 = min_v * static_cast<float>(b.tex_h);
                const float v1 = max_v * static_cast<float>(b.tex_h);
                if (b.wms <= 1u && u0 >= 0.0f && u1 > u0 && u1 < static_cast<float>(b.tex_w)) {
                    const int ilo = std::max(0, static_cast<int>(std::floor(u0)));
                    const int ihi = std::min(static_cast<int>(b.tex_w) - 1, std::max(ilo, static_cast<int>(std::ceil(u1)) - 1));
                    b.wms = 2u;
                    b.minu = static_cast<uint16_t>(ilo);
                    b.maxu = static_cast<uint16_t>(ihi);
                }
                if (b.wmt <= 1u && v0 >= 0.0f && v1 > v0 && v1 < static_cast<float>(b.tex_h)) {
                    const int ilo = std::max(0, static_cast<int>(std::floor(v0)));
                    const int ihi = std::min(static_cast<int>(b.tex_h) - 1, std::max(ilo, static_cast<int>(std::ceil(v1)) - 1));
                    b.wmt = 2u;
                    b.minv = static_cast<uint16_t>(ilo);
                    b.maxv = static_cast<uint16_t>(ihi);
                }
            }
        }
        if (app::RenderScale(frame.disp_h) <= 1.0f && app::Get().filter_mode == 0u) return;
        for (const ps2::hw::GsHwBatch& b : frame.batches) {
            if (!b.tme || b.tex_is_rt) continue;
            const bool depth_tested = b.zte && b.ztst >= 2u;
            const size_t end = std::min<size_t>(size_t{b.first_vertex} + b.vertex_count, frame.vertices.size());
            for (size_t i = b.first_vertex; i + 3u <= end; i += 3u) {
                Vertex* t = frame.vertices.data() + i;
                if (t[1].z != t[0].z || t[2].z != t[0].z || t[1].q != t[0].q || t[2].q != t[0].q) continue;
                InsetAxis(t, &Vertex::x, &Vertex::u, b.tex_w, depth_tested);
                InsetAxis(t, &Vertex::y, &Vertex::v, b.tex_h, depth_tested);
            }
        }
    }
};

}

bool IsPicture43() {
    ps2::Runtime* rt = app::ActiveRuntime();
    if (!rt || rt->rdram_storage.size() < kAnalyzeStatePtr + 4u) return false;
    uint32_t logo_state = 0u;
    std::memcpy(&logo_state, rt->rdram_storage.data() + kLogoStatePtr, sizeof(logo_state));
    uint32_t analyze_state = 0u;
    std::memcpy(&analyze_state, rt->rdram_storage.data() + kAnalyzeStatePtr, sizeof(analyze_state));
    if (logo_state != 0u || analyze_state != 0u) {
        return true;
    }
    uint32_t vobuf_count = 0u;
    std::memcpy(&vobuf_count, rt->rdram_storage.data() + kVoBufCountPtr, sizeof(vobuf_count));

    const int64_t now_ns = std::chrono::steady_clock::now().time_since_epoch().count();
    if (video::MovieOpen() || vobuf_count != 0u) {
        g_last_movie_43_ns.store(now_ns, std::memory_order_relaxed);
        return true;
    }
    const int64_t last_ns = g_last_movie_43_ns.load(std::memory_order_relaxed);
    return last_ns != 0 && (now_ns - last_ns) < 500'000'000LL;
}

void OnGameLoaded() {
    g_cam_views.clear();
    g_last_movie_43_ns.store(0, std::memory_order_relaxed);
    app::ActiveRuntime()->enable_iop([](const std::string& module) { return module.empty() || module == "MULTI_STREAMER"; });
    ps2::gs::SetExtension(std::make_unique<SpriteEdges>());
    ps2::gpu::TextureStore::instance().set_extra_lookup(
        [](uint64_t hash, uint32_t& w, uint32_t& h, std::vector<uint32_t>& rgba) -> bool {
            for (const auto& entry : translations::kEmbeddedTextures) {
                if (entry.hash == hash) {
                    return ps2::gpu::TextureStore::decode_image_memory(entry.png, entry.size, w, h, rgba);
                }
            }
            return mods::FindTexture(hash, w, h, rgba);
        });
    mods::Init();
}

}

// Record the game's 4:3 view window; keep cam->viewWindow at 4:3 outside BeginUpdate
// so the battle camera distance calculation (sub_00100AF0) doesn't zoom in and drop low.
EE_FUNC(sub_00286030) {
    const uint32_t cam = ctx.gpr[4].u32[0];
    const uint32_t vw_ptr = ctx.gpr[5].u32[0];
    if (cam == 0u || vw_ptr == 0u) {
        __imp__sub_00286030(ctx);
        return;
    }

    const float base_vx = nexus::ReadGuestF32(ctx, vw_ptr + 0u);
    auto& state = nexus::g_cam_views[cam];
    state.base_vx = base_vx;

    __imp__sub_00286030(ctx);
    state.synced_widen = 1.0f;

    if (state.in_begin_update) {
        const float widen = nexus::WindowWiden(ctx, cam);
        if (widen > 1.0f + 1e-4f) {
            nexus::WriteCameraViewX(ctx, cam, base_vx * widen);
            nexus::UpdateParentFrame(ctx, cam, 0x00286080u);
            state.synced_widen = widen;
        }
    }
}

// Parallel (HUD) cameras keep the 4:3 view window.
EE_FUNC(sub_00286098) {
    const uint32_t cam = ctx.gpr[4].u32[0];
    if (cam != 0u && ctx.gpr[5].u32[0] == nexus::kRwParallel) {
        auto it = nexus::g_cam_views.find(cam);
        if (it != nexus::g_cam_views.end() && it->second.synced_widen != 1.0f) {
            nexus::WriteCameraViewX(ctx, cam, it->second.base_vx);
            it->second.synced_widen = 1.0f;
        }
    }
    __imp__sub_00286098(ctx);
}

// Widen 3D camera horizontal view window during BeginUpdate so RenderWare builds a Hor+ projection.
EE_FUNC(sub_002865F8) {
    const uint32_t cam = ctx.gpr[4].u32[0];
    if (cam != 0u) {
        auto it = nexus::g_cam_views.find(cam);
        if (it == nexus::g_cam_views.end()) {
            const float vx = nexus::ReadGuestF32(ctx, cam + 104u);
            it = nexus::g_cam_views.emplace(cam, nexus::CameraViewState{vx, 1.0f, false}).first;
        }
        auto& state = it->second;
        if (!state.in_begin_update) {
            state.base_vx = nexus::ReadGuestF32(ctx, cam + 104u);
        }
        const float widen = nexus::WindowWiden(ctx, cam);
        if (widen > 1.0f + 1e-4f || std::fabs(widen - state.synced_widen) > 1e-4f) {
            nexus::WriteCameraViewX(ctx, cam, state.base_vx * widen);
            nexus::UpdateParentFrame(ctx, cam, 0x0028661Cu);
            state.synced_widen = widen;
        }
        state.in_begin_update = true;
    }
    __imp__sub_002865F8(ctx);
}

// Restore 4:3 viewWindow.x after rendering so gameplay queries read the original 4:3 value.
EE_FUNC(sub_002865A0) {
    const uint32_t cam = ctx.gpr[4].u32[0];
    __imp__sub_002865A0(ctx);
    if (cam != 0u) {
        auto it = nexus::g_cam_views.find(cam);
        if (it != nexus::g_cam_views.end() && it->second.in_begin_update) {
            nexus::WriteCameraViewX(ctx, cam, it->second.base_vx);
            it->second.in_begin_update = false;
        }
    }
}

// Anchor title menu and in-game battle HUD clusters to the widescreen edges.
EE_FUNC(sub_00105508) {
    const uint32_t group = ctx.gpr[4].u32[0];
    ps2::Runtime* rt = app::ActiveRuntime();
    if (nexus::g_cheat_unlock_all) {
        nexus::ApplyUnlockAll(rt);
    }
    const float k = (rt && rt->gif_gs) ? rt->gif_gs->widescreen_2d() : 1.0f;
    if (group == 0u || k >= 0.999f) {
        __imp__sub_00105508(ctx);
        return;
    }

    const std::string gname = nexus::ReadGuestString(ctx, group, 16u);
    enum class AnchorMode { None, Title, BattleHud, TagHud, FightHits, NightHud, Deusel };
    AnchorMode mode = AnchorMode::None;
    if (gname == "ckp_title") {
        mode = AnchorMode::Title;
    } else if (gname == "ckp_nexus" || gname == "ckp_nexus1" || gname == "ckp_nexus2" ||
               gname == "ckp_vs" || gname == "ckp_vs1" || gname == "ckp_vs2" ||
               gname == "ckp_1pbt" || gname == "ckp_bt1" || gname == "ckp_bt2") {
        mode = AnchorMode::BattleHud;
    } else if (gname == "ckp_tag" || gname == "ckp_tag1" || gname == "ckp_tag2") {
        mode = AnchorMode::TagHud;
    } else if (gname == "ckp_fgt_nxs" || gname == "ckp_fgt_vs" ||
               gname == "ckp_fgt_tag" || gname == "ckp_fgt_1pbt") {
        mode = AnchorMode::FightHits;
    } else if (gname == "ckp_night") {
        mode = AnchorMode::NightHud;
    } else if (gname == "ckp_deusel") {
        mode = AnchorMode::Deusel;
    }

    if (mode == AnchorMode::None) {
        __imp__sub_00105508(ctx);
        return;
    }

    const float dx_norm = 0.5f * (1.0f / k - 1.0f);
    std::vector<std::pair<uint32_t, uint32_t>> saved;
    saved.reserve(64);

    uint32_t item = ps2::mem::read32(ctx, nexus::kSpriteListHead);
    for (uint32_t n = 0u; item != 0u && n < 2048u; ++n, item = ps2::mem::read32(ctx, item + 252u)) {
        if (ps2::mem::read32(ctx, item) != group) continue;
        if ((ps2::mem::read8(ctx, item + 64u) & 1u) != 0u) continue;

        const std::string name = nexus::ReadGuestString(ctx, item + 4u, 32u);
        const float norm_w = nexus::ReadGuestF32(ctx, item + 140u);
        const float scale_x = nexus::ReadGuestF32(ctx, item + 156u);
        const float signed_w = norm_w * scale_x;
        if (std::fabs(signed_w) >= 0.9f) continue;

        const uint32_t orig_bits = ps2::mem::read32(ctx, item + 132u);
        float x = 0.0f;
        std::memcpy(&x, &orig_bits, sizeof(float));
        const float pivot_x = nexus::ReadGuestF32(ctx, item + 148u);
        const float cx = x + (0.5f - pivot_x) * signed_w;

        float shift = 0.0f;
        switch (mode) {
            case AnchorMode::Title:
                if (name == "title_bak" || name == "title_bak1" || name == "ita" || name == "ita1") continue;
                shift = (name == "maru_c") ? -dx_norm : dx_norm;
                break;
            case AnchorMode::TagHud:
                if (nexus::StartsWith(name, "ene1_")) continue;
                shift = (cx < 0.5f) ? -dx_norm : dx_norm;
                break;
            case AnchorMode::BattleHud:
                shift = (cx < 0.5f) ? -dx_norm : dx_norm;
                break;
            case AnchorMode::FightHits:
                if (nexus::StartsWith(name, "1p_hit")) shift = -dx_norm;
                else if (nexus::StartsWith(name, "2p_hit")) shift = dx_norm;
                break;
            case AnchorMode::NightHud:
                if (nexus::StartsWith(name, "time") || nexus::StartsWith(name, "game") ||
                    nexus::StartsWith(name, "result") || nexus::StartsWith(name, "waku") ||
                    nexus::StartsWith(name, "cursor") || name == "ita" || name == "raider06") {
                    continue;
                }
                if (nexus::StartsWith(name, "memory") || nexus::StartsWith(name, "ene") ||
                    nexus::StartsWith(name, "weapon") || name == "raider12") {
                    shift = dx_norm;
                } else {
                    shift = -dx_norm;
                }
                break;
            case AnchorMode::Deusel:
                if (name == "d_sel00" || name == "d_sel01") {
                    shift = dx_norm;
                } else if (name == "comon" || name == "senjyu" || name == "himeya") {
                    const float extra = 1.0f / k - 1.0f;
                    if (x < -0.05f) {
                        shift = (x + 0.05f) * extra;
                    } else if (x > 0.35f) {
                        shift = (x - 0.35f) * extra;
                    }
                }
                break;
            case AnchorMode::None:
                break;
        }

        if (shift != 0.0f) {
            saved.emplace_back(item, orig_bits);
            nexus::WriteGuestF32(ctx, item + 132u, x + shift);
        }
    }

    __imp__sub_00105508(ctx);

    for (const auto& [addr, orig_bits] : saved) {
        ps2::mem::write32(ctx, addr + 132u, orig_bits);
    }
}

// Squeeze depth-tested 2D UI quads/sprites because DepthTestedIs3D() skips them in GifGs.
EE_FUNC(sub_00102C98) {
    nexus::ScopedSqueeze2dCmd guard(ctx, ctx.gpr[4].u32[0], true);
    __imp__sub_00102C98(ctx);
}

EE_FUNC(sub_00103848) {
    nexus::ScopedSqueeze2dCmd guard(ctx, ctx.gpr[4].u32[0], false);
    __imp__sub_00103848(ctx);
}

namespace nexus {
namespace {

void ShiftGaugeMaskVerts(ps2::CpuContext& ctx, uint32_t obj, const uint32_t* offsets, size_t count,
                         void (*orig_fn)(ps2::CpuContext&)) {
    ps2::Runtime* rt = app::ActiveRuntime();
    const float k = (rt && rt->gif_gs) ? rt->gif_gs->widescreen_2d() : 1.0f;
    if (obj == 0u || k >= 0.999f || static_cast<int32_t>(ps2::mem::read32(ctx, obj)) < 0) {
        orig_fn(ctx);
        return;
    }

    float sum_x = 0.0f;
    uint32_t saved_bits[8]{};
    for (size_t i = 0; i < count; ++i) {
        saved_bits[i] = ps2::mem::read32(ctx, obj + offsets[i]);
        float x = 0.0f;
        std::memcpy(&x, &saved_bits[i], sizeof(float));
        sum_x += x;
    }
    const float avg_x = sum_x / static_cast<float>(count);
    const float dx_norm = 0.5f * (1.0f / k - 1.0f);
    const float shift = (avg_x < 0.5f) ? -dx_norm : dx_norm;

    for (size_t i = 0; i < count; ++i) {
        float x = 0.0f;
        std::memcpy(&x, &saved_bits[i], sizeof(float));
        WriteGuestF32(ctx, obj + offsets[i], x + shift);
    }

    orig_fn(ctx);

    for (size_t i = 0; i < count; ++i) {
        ps2::mem::write32(ctx, obj + offsets[i], saved_bits[i]);
    }
}

}
}

// Keep HP bar drain/damage Z-mask parallelograms aligned with the shifted battle HUD.
EE_FUNC(sub_001D6480) {
    static constexpr uint32_t kHpVertOffsets[8] = {40u, 48u, 56u, 64u, 72u, 80u, 88u, 96u};
    nexus::ShiftGaugeMaskVerts(ctx, ctx.gpr[4].u32[0], kHpVertOffsets, 8u, __imp__sub_001D6480);
}

// Keep SP bar Z-mask parallelogram aligned with the shifted battle HUD.
EE_FUNC(sub_001D75E8) {
    static constexpr uint32_t kSpVertOffsets[4] = {96u, 104u, 112u, 120u};
    nexus::ShiftGaugeMaskVerts(ctx, ctx.gpr[4].u32[0], kSpVertOffsets, 4u, __imp__sub_001D75E8);
}

// Archive lookup: out gets sector, size and compressed flag. Character models with an active mod point to the mod instead.
EE_FUNC(sub_0020F7B0) {
    const uint32_t path = ctx.gpr[4].u32[0];
    const uint32_t out = ctx.gpr[5].u32[0];
    __imp__sub_0020F7B0(ctx);
    if (ctx.gpr[2].u32[0] == 0u) return;
    if (const auto file = mods::Redirect(nexus::ReadGuestString(ctx, path, 56u))) {
        ps2::mem::write32(ctx, out, file->lsn);
        ps2::mem::write32(ctx, out + 4u, file->size);
        ps2::mem::write32(ctx, out + 8u, 0u);
    }
}

// Keep Player 1 HP at max when the Unlimited HP cheat is enabled.
EE_FUNC(sub_0017D3F8) {
    if (nexus::g_cheat_unlimited_hp) {
        const uint32_t fighter = ctx.gpr[4].u32[0];
        if (fighter != 0u && ps2::mem::read32(ctx, fighter) == 0u) {
            const uint32_t max_hp = ps2::mem::read32(ctx, fighter + 1164u);
            if (max_hp != 0u) {
                ps2::mem::write32(ctx, fighter + 828u, max_hp);
            }
        }
    }
    __imp__sub_0017D3F8(ctx);
}

#if defined(__ANDROID__)
extern "C" {

JNIEXPORT jbooleanArray JNICALL Java_com_ps2recomp_android_GameMenuExtensions_nativeGetCheats(JNIEnv* env, jclass) {
    jbooleanArray out = env->NewBooleanArray(2);
    if (!out) return nullptr;
    const jboolean vals[2] = {
        static_cast<jboolean>(nexus::g_cheat_unlimited_hp ? JNI_TRUE : JNI_FALSE),
        static_cast<jboolean>(nexus::g_cheat_unlock_all ? JNI_TRUE : JNI_FALSE),
    };
    env->SetBooleanArrayRegion(out, 0, 2, vals);
    return out;
}

JNIEXPORT void JNICALL Java_com_ps2recomp_android_GameMenuExtensions_nativeSetCheats(
    JNIEnv*, jclass, jboolean unlimited_hp, jboolean unlock_all) {
    nexus::g_cheat_unlimited_hp = (unlimited_hp == JNI_TRUE);
    nexus::g_cheat_unlock_all = (unlock_all == JNI_TRUE);
    if (nexus::g_cheat_unlock_all) {
        nexus::ApplyUnlockAll(app::ActiveRuntime());
    }
    app::Save();
}

}
#endif
