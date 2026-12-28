#if defined(_WIN32)

#include "mods/menu.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>

#include <imgui.h>

#include "app/app.h"
#include "mods/mods.h"

namespace mods {

namespace {

std::filesystem::path PickFile() {
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
    std::filesystem::path result;
    IFileOpenDialog* dlg = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) {
        static constexpr COMDLG_FILTERSPEC kFilters[] = {
            {L"Mods and models",
             L"*.zip;*.glb;*.gltf;*.vrm;*.fbx;*.obj;*.pmx;*.mesh;*.xps;*.ascii"},
            {L"All files", L"*.*"}};
        dlg->SetFileTypes(2, kFilters);
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->Show(static_cast<HWND>(app::Window()))) && SUCCEEDED(dlg->GetResult(&item))) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                result = path;
                CoTaskMemFree(path);
            }
            item->Release();
        }
        dlg->Release();
    }
    if (com) CoUninitialize();
    return result;
}

void DrawMod(ModInfo mod) {
    ImGui::PushID(mod.id.c_str());
    bool changed = ImGui::Checkbox(mod.name.c_str(), &mod.enabled);
    std::string info = mod.author;
    if (!mod.version.empty()) info += (info.empty() ? "v" : ", v") + mod.version;
    if (mod.check == Check::Ok) info += info.empty() ? "Verified" : ", verified";
    if (!info.empty()) ImGui::TextDisabled("%s", info.c_str());
    if (mod.check == Check::Changed) {
        ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.35f, 1.0f), "Not verified: %s", mod.check_problem.c_str());
    }
    if (mod.failed) ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), "%s", mod.status.c_str());
    const char* current = mod.character.c_str();
    for (const Character& c : Characters()) {
        if (mod.character == c.id) current = c.name;
    }
    if (ImGui::BeginCombo("Replace", current)) {
        for (const Character& c : Characters()) {
            if (ImGui::Selectable(c.name, mod.character == c.id) && mod.character != c.id) {
                mod.character = c.id;
                changed = true;
            }
        }
        ImGui::EndCombo();
    }
    if (ImGui::Button("Remove")) ImGui::OpenPopup("Remove this mod?");
    if (ImGui::BeginPopupModal("Remove this mod?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("%s and its files will be deleted from the mods folder.", mod.name.c_str());
        if (ImGui::Button("Remove")) {
            Remove(mod.id);
            changed = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (changed) Change(mod);
    ImGui::PopID();
}

}

void DrawMenu() {
    ImGui::SeparatorText("Character Models");
    ImGui::BeginDisabled(Busy());
    if (ImGui::Button("Install Mod")) {
        if (const auto path = PickFile(); !path.empty()) InstallAsync(path);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Open Folder")) {
        std::error_code ec;
        std::filesystem::create_directories(Folder(), ec);
        ShellExecuteW(nullptr, L"open", Folder().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
    if (const std::string message = Message(); !message.empty()) ImGui::TextWrapped("%s", message.c_str());
    const std::vector<ModInfo> list = List();
    if (list.empty()) ImGui::TextDisabled("Install a mod ZIP, or open a GLB, glTF, VRM, FBX, OBJ, PMX or XPS model");
    for (const ModInfo& mod : list) {
        ImGui::Separator();
        DrawMod(mod);
    }
    if (!list.empty()) {
        ImGui::Separator();
        ImGui::TextDisabled("Changes show the next time the character loads");
    }
}

}

#endif
