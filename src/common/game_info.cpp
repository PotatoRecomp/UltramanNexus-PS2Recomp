#include "app/app.h"
#include "app/keys.h"
#include "app/menu.h"
#include "mods/menu.h"
#include "mods/mods.h"

namespace nexus {
void OnGameLoaded();
bool IsPicture43();
extern bool g_cheat_unlimited_hp;
extern bool g_cheat_unlock_all;
}

namespace {

constexpr app::CompilerColours kNexusCompilerColours = {
    .bg        = 0x090B0F,
    .panel     = 0x161924,
    .border    = 0xD93838,
    .text      = 0xEBEEF2,
    .dim       = 0x99A3B3,
    .accent    = 0xD93838,
    .accent_hi = 0xFF6B6B,
};

}

const app::GameInfo app::kGame = {
    .title = L"Ultraman Nexus",
    .short_title = L"Ultraman Nexus",
    .name = L"UltramanNexus",
    .log = "nexus",
    .settings = "settings.toml",
    .splash = L"splash",
    .missing = L"Put Ultraman Nexus disc image (.iso, .chd, .bin/.cue) and SLPS_204.20 in the assets folder.",
    .images = {{"SLPS_204.20", "UltramanNexus"}},
    .options = {
        {"cheat_unlimited_hp", &nexus::g_cheat_unlimited_hp, nullptr},
        {"cheat_unlock_all", &nexus::g_cheat_unlock_all, nullptr},
    },
    .load = app::keys::Load,
    .save = app::keys::Save,
    .init = nullptr,
    .loaded = nexus::OnGameLoaded,
    .window = nullptr,
    .message = app::menu::HandleMessage,
    .ui = app::menu::Draw,
    .pad = app::menu::ApplyPad,
    .rumble = nullptr,
    .compiler_colours = &kNexusCompilerColours,
    .widescreen_2d = true,
    .hold_unfinished_frames = mods::Active,
    .picture_4_3 = nexus::IsPicture43,
    .storage_folder = "UltramanNexus",
#if defined(_WIN32)
    .menu_mods = mods::DrawMenu,
#endif
};
