#include "SzEditor/InspectorPanel.h"
#include "SzEditor/Icons.h"
#include "SzEditor/ProjectPanel.h"
#include "SzEditor/ImGuiInclude.h"
#include "SzEditor/EditorActions.h"
#include "Scene/MaterialAsset.hpp"
#include <cmath>
#include <cstring>
#include <algorithm>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace sz::editor {
namespace {
struct InspectorStyle {
    InspectorStyle() {
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.045f,0.055f,0.067f,1));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.095f,0.11f,0.13f,1));
        ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.12f,0.14f,0.16f,1));
        ImGui::PushStyleColor(ImGuiCol_TabSelected, ImVec4(0.30f,0.19f,0.09f,1));
        ImGui::PushStyleColor(ImGuiCol_TabSelectedOverline, ImVec4(1,0.65f,0.21f,1));
        ImGui::PushStyleColor(ImGuiCol_CheckMark, ImVec4(1,0.70f,0.28f,1));
        ImGui::PushStyleColor(ImGuiCol_SliderGrab, ImVec4(0.91f,0.70f,0.41f,1));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6,4));
    }
    ~InspectorStyle() { ImGui::PopStyleVar(2); ImGui::PopStyleColor(7); }
};
const char* DisplayName(const std::string& value) {
    static const std::unordered_map<std::string, const char*> labels = {
        {"Transform", "Transzformáció"},
        {"MeshFilter", "Geometria"},
        {"MeshRenderer", "Hálómegjelenítő"},
        {"NativeSurface", "Natív felület"},
        {"CharacterController", "Karaktervezérlő"},
        {"GameScript", "Szkript"},
        {"Camera", "Kamera"},
        {"Light", "Fény"},
        {"Position", "Pozíció"},
        {"Rotation", "Forgatás"},
        {"Scale", "Méretarány"},
        {"Mesh asset", "Hálófájl"},
        {"Mesh", "Háló"},
        {"Material asset", "Anyag"},
        {"Base Color", "Alapszín"},
        {"Native mesh", "Natív háló"},
        {"Roughness", "Érdesség"},
        {"Metallic", "Fémesség"},
        {"Asphalt", "Aszfalt"},
        {"Wetness", "Nedvesség"},
        {"Texture scale", "Textúralépték"},
        {"BMW section", "BMW-alkatrész"},
        {"Walk speed", "Járási sebesség"},
        {"Sprint speed", "Futási sebesség"},
        {"Ground acceleration", "Gyorsulás a talajon"},
        {"Air acceleration", "Gyorsulás a levegőben"},
        {"Gravity", "Gravitáció"},
        {"Jump speed", "Ugrási sebesség"},
        {"Eye height", "Szemmagasság"},
        {"Body height", "Testmagasság"},
        {"Body half-width", "Test félszélessége"},
        {"Mouse sensitivity", "Egérérzékenység"},
        {"Script class / DLL", "Szkriptosztály / DLL"},
        {"Native C++", "Natív C++"},
        {"Field of View", "Látószög"},
        {"Near Clip", "Közeli vágósík"},
        {"Far Clip", "Távoli vágósík"},
        {"Orthographic", "Ortografikus"},
        {"Ortho Size", "Nézetméret"},
        {"Type", "Típus"},
        {"Color", "Szín"},
        {"Intensity", "Intenzitás"},
        {"Sun diameter (deg)", "Napátmérő (fok)"},
        {"Range", "Hatótáv"},
        {"Spot Angle", "Kúpszög"},
        {"Rendering", "Megjelenítés"},
        {"Gameplay", "Játékmenet"},
        {"Scripting", "Szkriptek"},
        {"Cube", "Kocka"},
        {"Sphere", "Gömb"},
        {"Plane", "Sík"},
        {"Cylinder", "Henger"},
        {"Standard", "Alap"},
        {"All", "Mind"},
        {"Body", "Karosszéria"},
        {"Windows", "Ablakok"},
        {"Lights", "Lámpák"},
        {"Interior", "Utastér"},
        {"Directional", "Irányfény"},
        {"Point", "Pontfény"},
        {"Spot", "Reflektor"},
        {"Untagged", "Címkézetlen"},
        {"Default", "Alapértelmezett"},
    };
    const auto it = labels.find(value);
    return it == labels.end() ? value.c_str() : it->second;
}
const char* kTags[] = {"Untagged", "Respawn", "Finish", "EditorOnly", "MainCamera", "Player", "GameController"};
const char* kLayers[] = {"Default", "TransparentFX", "Ignore Raycast", "", "Water", "UI"};
std::string LayerName(int i) { return (i >= 0 && i < 6 && kLayers[i][0]) ? DisplayName(kLayers[i]) : "Réteg " + std::to_string(i); }
}

void InspectorPanel::DrawHeader(EditorContext& c, GameObject* o) {
    ImGui::PushID("hdr");
    bool active = o->active;
    if (ImGui::Checkbox("##active", &active)) {
        c.undo.SealTop(); c.undo.Push(MakeSetObjectFieldCommand(*c.scene, o->id, ObjectField::Active, o->active, active)); o->active = active;
    }
    ImGui::SameLine();
    if (m_nameFor != o->id) { std::strncpy(m_nameBuf, o->name.c_str(), sizeof(m_nameBuf) - 1); m_nameBuf[sizeof(m_nameBuf) - 1] = 0; m_nameFor = o->id; }
    ImGui::SetNextItemWidth(-FLT_MIN);
    bool edited = ImGui::InputText("##name", m_nameBuf, sizeof(m_nameBuf));
    if (ImGui::IsItemActivated()) c.undo.SealTop();
    if (edited && m_nameBuf[0]) {
        std::string before = o->name; o->name = m_nameBuf;
        c.undo.Push(MakeSetObjectFieldCommand(*c.scene, o->id, ObjectField::Name, before, o->name));   // consecutive keystrokes merge
    }
    if (!ImGui::IsItemActive() && o->name != m_nameBuf) m_nameFor = 0;          // refresh after undo/redo/rename elsewhere

    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Címke"); ImGui::SameLine(50);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.5f - 6);
    if (ImGui::BeginCombo("##tag", DisplayName(o->tag))) {
        for (const char* t : kTags) if (ImGui::Selectable(DisplayName(t), o->tag == t) && o->tag != t) {
            c.undo.Push(MakeSetObjectFieldCommand(*c.scene, o->id, ObjectField::Tag, o->tag, std::string(t))); o->tag = t;
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine(); ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Réteg"); ImGui::SameLine();
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::BeginCombo("##layer", LayerName(o->layer).c_str())) {
        for (int i = 0; i < 32; ++i) if (ImGui::Selectable(LayerName(i).c_str(), o->layer == i) && o->layer != i) {
            c.undo.Push(MakeSetObjectFieldCommand(*c.scene, o->id, ObjectField::Layer, o->layer, i)); o->layer = i;
        }
        ImGui::EndCombo();
    }
    ImGui::PopID();
}

void InspectorPanel::DrawProperty(EditorContext& c, GameObject* o, int ci, Component& comp, const PropertyInfo& p) {
    PropValue cur = p.get(comp), val = cur; bool changed = false;
    const std::string id = "##" + p.name;
    ImGui::SetNextItemWidth(-FLT_MIN);
    switch (p.type) {
    case PropType::Bool: { bool b = std::get<bool>(cur); changed = ImGui::Checkbox(id.c_str(), &b); val = b; break; }
    case PropType::Int: { int i = std::get<int>(cur); changed = ImGui::DragInt(id.c_str(), &i, 1.0f); val = i; break; }
    case PropType::Float: {
        float f = std::get<float>(cur);
        changed = p.hasRange ? ImGui::DragFloat(id.c_str(), &f, p.speed, p.minValue, p.maxValue, "%.3f") : ImGui::DragFloat(id.c_str(), &f, p.speed, 0.0f, 0.0f, "%.3f");
        val = f; break; }
    case PropType::String: {
        const std::string current = std::get<std::string>(cur);
        if (comp.typeInfo->name == "MeshRenderer" && p.name == "materialAsset") {
            const AssetEntry* currentAsset = current.empty() ? nullptr : c.assets.FindByPath(current);
            const bool validCurrent = currentAsset && currentAsset->type == AssetType::Material && PathFromUtf8(currentAsset->path).extension() == ".mat";
            std::string inherited = "Alapértelmezett felület";
            if (const auto* surface = o->Get<NativeSurface>(); c.renderer && surface && surface->enabled && surface->mesh == NativeMesh::BMW) {
                size_t count = 0;
                const bool body = surface->carPart==1 || surface->carPart==0;
                for (const auto& slot : c.renderer->BMWSlotsFor(c.scene->name)) {
                    if (surface->carPart > 0 && surface->carPart <= 8 && !(slot.parts & (1u << (surface->carPart-1)))) continue;
                    if (body && !slot.bodyPaint) continue;
                    if (!count++) inherited = slot.name;
                }
                if (count > 1) inherited += " (+" + std::to_string(count-1) + ")";
            }
            const std::string preview = current.empty() ? inherited : validCurrent ? PathToUtf8(PathFromUtf8(currentAsset->name).stem()) : "Hiányzó anyag";
            if (ImGui::BeginCombo(id.c_str(), preview.c_str())) {
                if (ImGui::Selectable(inherited.c_str(), current.empty()) && !current.empty()) { val = std::string{}; changed = true; }
                for (const AssetEntry* asset : c.assets.Search("")) {
                    if (asset->type != AssetType::Material || PathFromUtf8(asset->path).extension() != ".mat") continue;
                    const std::string label = PathToUtf8(PathFromUtf8(asset->name).stem());
                    ImGui::PushID(asset->path.c_str());
                    if (ImGui::Selectable(label.c_str(), current == asset->path)) { val = asset->path; changed = current != asset->path; }
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", asset->path.c_str());
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered() && !current.empty()) ImGui::SetTooltip("%s", current.c_str());
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("SZ_ATTACH_ASSET")) {
                    const auto* asset = c.assets.FindByPath(static_cast<const char*>(payload->Data));
                    if (asset && asset->type == AssetType::Material && PathFromUtf8(asset->path).extension() == ".mat") {
                        val = asset->path; changed = current != asset->path;
                    }
                }
                ImGui::EndDragDropTarget();
            }
        } else {
            char buf[256]; std::strncpy(buf, current.c_str(), sizeof(buf) - 1); buf[sizeof(buf) - 1] = 0;
            changed = ImGui::InputText(id.c_str(), buf, sizeof(buf)); val = std::string(buf);
        }
        break;
    }
    case PropType::Vec3: { Vec3 v = std::get<Vec3>(cur); float a[3] = {v.x, v.y, v.z}; changed = ImGui::DragFloat3(id.c_str(), a, p.speed, 0.0f, 0.0f, "%.3f"); val = Vec3{a[0], a[1], a[2]}; break; }
    case PropType::Color: { Vec4 v = std::get<Vec4>(cur); float a[4] = {v.x, v.y, v.z, v.w}; changed = ImGui::ColorEdit4(id.c_str(), a, ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_Float); val = Vec4{a[0], a[1], a[2], a[3]}; break; }
    case PropType::Enum: {
        int i = std::get<int>(cur); const char* preview = (i >= 0 && i < (int)p.enumNames.size()) ? DisplayName(p.enumNames[i]) : "?";
        if (ImGui::BeginCombo(id.c_str(), preview)) {
            for (int k = 0; k < (int)p.enumNames.size(); ++k) if (ImGui::Selectable(DisplayName(p.enumNames[k]), k == i) && k != i) { changed = true; val = k; }
            ImGui::EndCombo();
        }
        break; }
    }
    if ((dynamic_cast<AgriculturalTerrain*>(&comp) || dynamic_cast<AgriculturalPlowComponent*>(&comp))
        && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
        const char* hint=p.label.c_str();
        if(p.name=="depth") hint="Vertical soil cut in metres. Working range is 0.10 to 0.40 m.";
        if(p.name=="width") hint="Lateral working width of one plow body in metres.";
        if(p.name=="lowered") hint="Allow soil contact while travelling. Press P in Play to toggle.";
        if(p.name=="density") hint="Fraction of standing stalks retained in each terrain tile.";
        if(p.name=="moisture") hint="Default water content. Wetter soil darkens and yields more under wheels.";
        if(p.name=="strawAmount") hint="Coverage of loose straw fragments after harvest.";
        if(p.name=="clodDensity") hint="Coverage of raised earth aggregates in plowed soil.";
        if(p.name=="minHeight" || p.name=="maxHeight") hint="Stalk heights vary between the two limits, in metres.";
        ImGui::SetTooltip("%s",hint);
    }
    if (ImGui::IsItemActivated()) c.undo.SealTop();
    if (changed) {
        p.set(comp, val);
        if (c.runtimeScene) {
            if (auto* runtime = c.runtimeScene->Find(o->id)) {
                for (auto& component : runtime->components)
                    if (component->typeInfo == comp.typeInfo) p.set(*component, val);
            }
        }
        c.undo.Push(MakeSetPropertiesCommand(*c.scene, o->id, ci, {{p.name, cur, val}}, "Change " + p.label));
    }
}

void InspectorPanel::DrawComponent(EditorContext& c, GameObject* o, int ci) {
    Component& comp = *o->components[ci];
    ImGui::PushID(ci);
    bool isOpen;
    if (ci > 0) {
        bool en = comp.enabled;
        if (ImGui::Checkbox("##en", &en)) { c.undo.SealTop(); c.undo.Push(MakeComponentEnabledCommand(*c.scene, o->id, ci, comp.enabled, en)); comp.enabled = en; }
        ImGui::SameLine(0, 4);
    }
    const bool controller=comp.typeInfo->name=="CharacterController";
    const auto* script=dynamic_cast<const GameScript*>(&comp);
    const bool live=controller && c.playingCharacter==o->id && comp.enabled;
    std::string title=DisplayName(comp.typeInfo->name);
    if (controller) title=live ? "FPS-vezérlő  |  C++  |  Élő" : "FPS-vezérlő  |  C++";
    if (script) title=script->className + (script->native ? "  |  C++" : "  |  C#");
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.10f,0.12f,0.15f,1));
    const float iconSize = ImGui::GetFontSize();
    const auto& style = ImGui::GetStyle();
    {
        const float spaceWidth = ImGui::CalcTextSize(" ").x;
        title.insert(0, static_cast<size_t>(std::ceil((iconSize + style.ItemInnerSpacing.x) / spaceWidth)), ' ');
    }
    isOpen = ImGui::CollapsingHeader((title+"###component").c_str(), ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_AllowOverlap);
    {
        ImGui::PopStyleColor();
        if (ImGui::IsItemVisible()) {
            const ImVec2 min = ImGui::GetItemRectMin();
            const float x = min.x + 2.0f * style.FramePadding.x + ImGui::GetFontSize();
            const float y = (min.y + ImGui::GetItemRectMax().y) * 0.5f;
            const Icon icon = controller ? Icon::ScriptController : script ? (script->native ? Icon::ScriptCpp : Icon::ScriptCSharp) :
                ci == 0 ? Icon::Move : comp.typeInfo->name == "Camera" ? Icon::Camera :
                comp.typeInfo->name == "Light" ? Icon::Light : comp.typeInfo->name == "MeshRenderer" ? Icon::Material : Icon::Cube;
            DrawIcon(ImGui::GetWindowDrawList(), icon, ImVec2(x + iconSize * 0.5f, y),
                     iconSize, comp.enabled ? (controller ? IM_COL32(157, 225, 238, 255) : IM_COL32(255, 181, 76, 255)) : ImGui::GetColorU32(ImGuiCol_TextDisabled));
        }
    }
    if (ImGui::BeginPopupContextItem("##compctx")) {
        if (ImGui::MenuItem("Alaphelyzet")) {
            auto fresh = comp.typeInfo->create(); std::vector<PropChange> ch;
            for (auto& p : comp.typeInfo->props) { PropValue a = p.get(comp), b = p.get(*fresh); if (!(a == b)) { ch.push_back({p.name, a, b}); p.set(comp, b); } }
            if (!ch.empty()) c.undo.Push(MakeSetPropertiesCommand(*c.scene, o->id, ci, std::move(ch), "Reset " + comp.typeInfo->name));
        }
        if (ImGui::MenuItem("Komponens másolása")) { c.componentClipboard = SerializeComponent(comp); c.hasComponentClipboard = true; }
        bool canPaste = c.hasComponentClipboard && c.componentClipboard.Get("type").AsString() == comp.typeInfo->name;
        if (ImGui::MenuItem("Értékek beillesztése", nullptr, false, canPaste)) {
            std::vector<std::string> warn; Json before = SerializeComponent(comp);
            ApplyComponentJson(comp, c.componentClipboard, &warn);
            std::vector<PropChange> ch;
            for (auto& p : comp.typeInfo->props) { auto a = PropFromJson(p, before.Get("props").Get(p.name)); PropValue b = p.get(comp); if (a && !(*a == b)) ch.push_back({p.name, *a, b}); }
            if (!ch.empty()) c.undo.Push(MakeSetPropertiesCommand(*c.scene, o->id, ci, std::move(ch), "Értékek beillesztése"));
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Komponens eltávolítása", nullptr, false, ci > 0)) { ImGui::EndPopup(); ImGui::PopID(); RemoveComponentFromObject(c, o, ci); return; }
        ImGui::EndPopup();
    }
    const auto* surface = o->Get<NativeSurface>();
    const bool bmw = surface && surface->enabled && surface->mesh == NativeMesh::BMW;
    if (isOpen && comp.typeInfo->name == "MeshFilter" && c.renderer) {
        const auto& filter = static_cast<const MeshFilter&>(comp);
        std::vector<const std::vector<Vec3>*> geometry;
        if (bmw) {
            c.renderer->BMWSlots();
            for (int part=0;part<8;++part)
                if (!surface->carPart || surface->carPart == part+1) geometry.push_back(&c.renderer->BMWPreview(part));
        } else geometry.push_back(&c.renderer->MeshPreview(filter));
        ImGui::TextUnformatted(bmw ? "BMW.meshpack" : filter.meshAsset.empty() ?
            DisplayName(BuiltinMeshName(filter.mesh)) : filter.meshAsset.c_str());
        ImGui::TextDisabled("%s", o->name.c_str());
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const ImVec2 size(std::max(1.0f,ImGui::GetContentRegionAvail().x),100);
        ImGui::Dummy(size);
        if (ImGui::IsItemVisible()) {
            auto* draw = ImGui::GetWindowDrawList();
            draw->AddRectFilled(p,p+size,IM_COL32(16,21,29,255),5);
            const auto project = [](Vec3 v) { return ImVec2(v.z*0.87f+v.x*0.5f,-v.y+v.x*0.32f-v.z*0.18f); };
            ImVec2 lo(FLT_MAX,FLT_MAX), hi(-FLT_MAX,-FLT_MAX);
            for (const auto* mesh : geometry) {
                for (Vec3 vertex : *mesh) {
                    const auto v = project(vertex);
                    lo = ImVec2(std::min(lo.x,v.x),std::min(lo.y,v.y));
                    hi = ImVec2(std::max(hi.x,v.x),std::max(hi.y,v.y));
                }
            }
            if (hi.x >= lo.x) {
                const float scale = std::min(size.x/std::max(0.01f,hi.x-lo.x),size.y/std::max(0.01f,hi.y-lo.y))*0.86f;
                const ImVec2 center = p+size*0.5f-(hi+lo)*(scale*0.5f);
                for (const auto* mesh : geometry) {
                    const auto& edges = *mesh;
                    for (size_t i=0; i+2<edges.size(); i+=3)
                        draw->AddTriangle(center+project(edges[i])*scale,center+project(edges[i+1])*scale,
                            center+project(edges[i+2])*scale,IM_COL32(152,184,210,150));
                }
            }
        }
        if (bmw) { ImGui::PopID(); return; }
    }
    const bool stacked = ImGui::GetContentRegionAvail().x < 250;
    if (isOpen && ImGui::BeginTable("props", stacked ? 1 : 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("l", ImGuiTableColumnFlags_WidthStretch, 0.38f);
        if (!stacked) ImGui::TableSetupColumn("v", ImGuiTableColumnFlags_WidthStretch, 0.62f);
        for (auto& p : comp.typeInfo->props) {
            if (controller) {
                const char* group=p.name=="walk" ? "Mozgás" : p.name=="gravity" ? "Ugrás és gravitáció" : p.name=="eye" ? "Test és nézet" : nullptr;
                if (group) {
                    ImGui::TableNextRow(); ImGui::TableSetColumnIndex(0);
                    ImGui::TextColored(ImVec4(0.45f,0.85f,0.88f,1),"%s",group);
                }
            }
            ImGui::TableNextRow(); ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(DisplayName(p.label));
            if (stacked) ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(stacked ? 0 : 1);
            ImGui::BeginDisabled(ci > 0 && !comp.enabled);
            DrawProperty(c, o, ci, comp, p);
            ImGui::EndDisabled();
        }
        ImGui::EndTable();
    }
    ImGui::PopID();
}

void InspectorPanel::DrawAddComponent(EditorContext& c, GameObject* o) {
    ImGui::Spacing();
    if (ImGui::Button("Komponens hozzáadása", ImVec2(-FLT_MIN, 0))) { ImGui::OpenPopup("##addcomp"); m_componentSearch[0] = 0; }
    if (ImGui::BeginPopup("##addcomp")) {
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::InputTextWithHint("##cs", "Keresés", m_componentSearch, sizeof(m_componentSearch));
        ImGui::Separator();
        std::string q = ToLowerAscii(m_componentSearch);
        for (auto& t : c.registry.All()) {
            if (!t->addable || (ToLowerAscii(t->name).find(q) == std::string::npos && ToLowerAscii(DisplayName(t->name)).find(q) == std::string::npos)) continue;
            bool has = false; for (auto& comp : o->components) has = has || comp->typeInfo == t.get();
            if (ImGui::MenuItem((std::string(DisplayName(t->category)) + " / " + DisplayName(t->name)).c_str(), nullptr, false, !has)) { AddComponentToObject(c, o, t->name); ImGui::CloseCurrentPopup(); }
        }
        ImGui::EndPopup();
    }
}

bool InspectorPanel::LoadMaterialAsset(const fs::path& path, MaterialAssetState& state) {
    state = {};
    std::ifstream in(path);
    std::string format;
    if (!(in >> format >> std::quoted(state.name)
             >> state.color[0] >> state.color[1] >> state.color[2]
             >> state.roughness >> state.metallic >> state.opacity
             >> state.emission[0] >> state.emission[1] >> state.emission[2]
             >> state.clearCoat >> state.coatRoughness >> state.asphalt
             >> state.wetness >> state.textureScale >> state.useAlbedo
             >> state.uv[0] >> state.uv[1] >> state.uv[2] >> state.uv[3])) return false;
    in >> state.albedoLayer >> state.alphaCutoff >> state.leafTransmission >> state.roughnessChannel >> state.occlusionChannel;
    if (format == "MYENGINE_MATERIAL_2" || format == "MYENGINE_MATERIAL_3") in >> state.twoSided >> state.vertexCoverage;
    if ((format == "MYENGINE_MATERIAL_2" || format == "MYENGINE_MATERIAL_3") && in)
        in >> std::quoted(state.surfacePack) >> state.packSlot >> state.packSize >> state.normalStrength >> state.roughnessContrast >> state.roughnessFloor;
    if (format == "MYENGINE_MATERIAL_3" && in)
        in >> std::quoted(state.albedoTexture) >> std::quoted(state.normalTexture)
           >> std::quoted(state.roughnessTexture) >> std::quoted(state.metallicTexture)
           >> std::quoted(state.occlusionTexture);
    if (format == "MYENGINE_MATERIAL_3" && !in) return false;
    if (format == "MYENGINE_MATERIAL_3") in >> state.rustAmount;
    std::string extension;
    if (in >> extension && extension == "FILAMENT_PBR_1") {
        if (!(in >> state.Reflectance >> state.AmbientOcclusion >> state.EmissiveIntensity
            >> state.Anisotropy >> state.AnisotropyRotation >> state.DetailScale
            >> state.DetailAlbedoStrength >> state.DetailNormalStrength >> state.CoatNormalStrength
            >> std::quoted(state.coatNormalTexture) >> std::quoted(state.detailNormalTexture)
            >> std::quoted(state.detailAlbedoTexture))) return false;
    }
    if (!state.roughnessTexture.empty()) state.roughnessChannel = 2;
    if (!state.occlusionTexture.empty()) state.occlusionChannel = 1;
    return !state.name.empty() && state.name.size() <= 127 &&
        (format == "MYENGINE_MATERIAL_1" || format == "MYENGINE_MATERIAL_2" || format == "MYENGINE_MATERIAL_3");
}

bool InspectorPanel::SaveMaterialAsset(const fs::path& path, const MaterialAssetState& state) {
    std::ostringstream out;
    out << std::setprecision(9) << "MYENGINE_MATERIAL_3\n" << std::quoted(state.name) << '\n'
        << state.color[0] << ' ' << state.color[1] << ' ' << state.color[2] << '\n'
        << state.roughness << ' ' << state.metallic << ' ' << state.opacity << '\n'
        << state.emission[0] << ' ' << state.emission[1] << ' ' << state.emission[2] << '\n'
        << state.clearCoat << ' ' << state.coatRoughness << ' ' << state.asphalt << '\n'
        << state.wetness << ' ' << state.textureScale << ' ' << state.useAlbedo << '\n'
        << state.uv[0] << ' ' << state.uv[1] << ' ' << state.uv[2] << ' ' << state.uv[3] << '\n'
        << state.albedoLayer << '\n' << state.alphaCutoff << ' ' << state.leafTransmission << ' ' << state.roughnessChannel << ' ' << state.occlusionChannel << '\n';
    out << state.twoSided << ' ' << state.vertexCoverage << '\n';
    out << std::quoted(state.surfacePack) << ' ' << state.packSlot << ' ' << state.packSize << ' ' << state.normalStrength << ' ' << state.roughnessContrast << ' ' << state.roughnessFloor << '\n';
    out << std::quoted(state.albedoTexture) << ' ' << std::quoted(state.normalTexture) << ' '
        << std::quoted(state.roughnessTexture) << ' ' << std::quoted(state.metallicTexture) << ' '
        << std::quoted(state.occlusionTexture) << '\n' << state.rustAmount << '\n';
    out << "FILAMENT_PBR_1\n" << state.Reflectance << ' ' << state.AmbientOcclusion << ' '
        << state.EmissiveIntensity << ' ' << state.Anisotropy << ' ' << state.AnisotropyRotation << ' '
        << state.DetailScale << ' ' << state.DetailAlbedoStrength << ' ' << state.DetailNormalStrength << ' '
        << state.CoatNormalStrength << '\n' << std::quoted(state.coatNormalTexture) << ' '
        << std::quoted(state.detailNormalTexture) << ' ' << std::quoted(state.detailAlbedoTexture) << '\n';
    return WriteTextFileAtomic(path, out.str()).ok();
}

MyEngine::MaterialAsset InspectorPanel::ToRuntimeMaterial(const fs::path& file) const {
    MyEngine::MaterialAsset value;
    value.Reflectance = m_material.Reflectance;
    value.AmbientOcclusion = m_material.AmbientOcclusion;
    value.EmissiveIntensity = m_material.EmissiveIntensity;
    value.Anisotropy = m_material.Anisotropy;
    value.AnisotropyRotation = m_material.AnisotropyRotation;
    value.DetailScale = m_material.DetailScale;
    value.DetailAlbedoStrength = m_material.DetailAlbedoStrength;
    value.DetailNormalStrength = m_material.DetailNormalStrength;
    value.CoatNormalStrength = m_material.CoatNormalStrength;
    value.coatNormalTexture = m_material.coatNormalTexture;
    value.detailNormalTexture = m_material.detailNormalTexture;
    value.detailAlbedoTexture = m_material.detailAlbedoTexture;
    value.Name = m_material.name;
    value.File = file;
    value.Color = {m_material.color[0], m_material.color[1], m_material.color[2]};
    value.Emission = {m_material.emission[0], m_material.emission[1], m_material.emission[2]};
    value.Roughness = m_material.roughness; value.Metallic = m_material.metallic; value.Opacity = m_material.opacity;
    value.ClearCoat = m_material.clearCoat; value.CoatRoughness = m_material.coatRoughness;
    value.Asphalt = m_material.asphalt > 0.5f; value.Wetness = m_material.wetness;
    value.TextureScale = m_material.textureScale; value.UseAlbedo = m_material.useAlbedo > 0.5f;
    value.UVTransform = {m_material.uv[0], m_material.uv[1], m_material.uv[2], m_material.uv[3]};
    value.AlbedoLayer = m_material.albedoLayer; value.AlphaCutoff = m_material.alphaCutoff;
    value.LeafTransmission = m_material.leafTransmission;
    value.RoughnessChannel = m_material.roughnessTexture.empty() ? m_material.roughnessChannel : 2;
    value.OcclusionChannel = m_material.occlusionTexture.empty() ? m_material.occlusionChannel : 1;
    value.surfacePack = m_material.surfacePack;
    value.albedoTexture = m_material.albedoTexture; value.normalTexture = m_material.normalTexture;
    value.roughnessTexture = m_material.roughnessTexture; value.metallicTexture = m_material.metallicTexture;
    value.occlusionTexture = m_material.occlusionTexture;
    value.packSlot = m_material.packSlot; value.packSize = m_material.packSize;
    value.normalStrength = m_material.normalStrength; value.roughnessContrast = m_material.roughnessContrast;
    value.rustAmount = m_material.rustAmount;
    value.roughnessFloor = m_material.roughnessFloor; value.TwoSided = m_material.twoSided;
    value.VertexCoverage = m_material.vertexCoverage;
    return value;
}

void InspectorPanel::DrawTextureSlot(EditorContext& c, const char* label, std::string& texturePath, bool packedSurface) {
    const fs::path materialDirectory = c.assets.AbsPath(m_materialPath).parent_path();
    const auto compatible = [&](const AssetEntry* entry) {
        if (!entry || entry->type != AssetType::Texture) return false;
        const std::string extension = ToLowerAscii(PathToUtf8(PathFromUtf8(entry->path).extension()));
        if (packedSurface) {
            if (extension != ".bgra") return false;
            const u64 size = static_cast<u64>(m_material.packSize);
            if (size != 1024 && size != 2048 && size != 4096) return false;
            const u64 stride = size == 1024 ? 5592448ull : (4ull*((4ull*size*size-1ull)/3ull)+15ull)&~15ull;
            const u64 slotCount=static_cast<u64>(std::max(0,m_material.packSlot))+1ull;
            return entry->size >= stride*3ull*slotCount;
        }
        if (extension == ".bgra") {
            const u64 pixels=entry->size/4;
            if (entry->size%4 || pixels<256 || entry->size>64ull*1024*1024) return false;
            const u64 side=static_cast<u64>(std::sqrt(static_cast<double>(pixels)));
            return side*side==pixels && side<=4096 && (side&(side-1))==0;
        }
        const bool decodedImage = extension == ".png" || extension == ".jpg" || extension == ".jpeg" ||
            extension == ".bmp" || extension == ".tif" || extension == ".tiff" || extension == ".gif";
        return decodedImage && entry->size > 0 && entry->size <= 256ull*1024*1024;
    };
    auto selectedAsset = [&]() -> const AssetEntry* {
        if (texturePath.empty()) return nullptr;
        const fs::path absolute = (materialDirectory / PathFromUtf8(texturePath)).lexically_normal();
        const auto* asset = c.assets.FindByPath(PathToUtf8(absolute.lexically_relative(c.assets.Root())));
        return compatible(asset) ? asset : nullptr;
    };
    const AssetEntry* current = selectedAsset();
    std::string preview = current ? current->name : (texturePath.empty() ? "Nincs" : "Hiányzó textúra");
    fs::path thumbnail = current ? c.assets.AbsPath(current->path) : fs::path{};
    std::streamoff offset = -1;
    int side = 64;
    if (packedSurface && current) {
        const i64 n = m_material.packSize;
        const i64 stride = n == 1024 ? 5592448LL : (4LL*((4*n*n-1)/3)+15)&~15LL;
        offset = 3LL*m_material.packSlot*stride + 16LL*(n*n-64*64)/3;
    } else if (texturePath.empty() && &texturePath == &m_material.albedoTexture &&
               m_material.surfacePack.empty() && m_material.useAlbedo && m_material.albedoLayer) {
        thumbnail = c.assets.AbsPath("Assets/Textures/MaterialAlbedo.bgra");
        side = 128;
        offset = (static_cast<i64>(m_material.albedoLayer)-1)*side*side*4;
        preview = "Alapszínatlasz · " + std::to_string(m_material.albedoLayer);
    }
    ImGui::BeginGroup();
    DrawTextureThumbnail(thumbnail, ImGui::GetFrameHeight()*1.6f, offset, side);
    ImGui::SameLine(); ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(label);
    if (ImGui::GetWindowWidth() > 240) ImGui::SameLine(140.0f);
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::BeginCombo((std::string("##texture_") + label).c_str(), preview.c_str())) {
        if (ImGui::Selectable("Nincs", texturePath.empty()) && !texturePath.empty()) {
            texturePath.clear(); m_materialDirty = true;
            if (std::strcmp(label,"Érdesség")==0) m_material.roughnessChannel=0;
            if (std::strcmp(label,"Árnyékolás")==0) m_material.occlusionChannel=0;
        }
        for (const AssetEntry* entry : c.assets.Search("")) {
            if (!compatible(entry)) continue;
            const fs::path relative = c.assets.AbsPath(entry->path).lexically_relative(materialDirectory);
            const std::string value = PathToUtf8(relative);
            ImGui::PushID(entry->path.c_str());
            if (ImGui::Selectable(entry->path.c_str(), texturePath == value)) {
                texturePath = value; m_materialDirty = true;
                if (std::strcmp(label,"Érdesség")==0) m_material.roughnessChannel=2;
                if (std::strcmp(label,"Árnyékolás")==0) m_material.occlusionChannel=1;
                if (std::strcmp(label,"Alapszín")==0) m_material.useAlbedo=1.0f;
                if (packedSurface) { m_material.roughnessChannel=2; m_material.occlusionChannel=1; }
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::EndGroup();
    if (ImGui::IsItemHovered() && current) ImGui::SetTooltip("%s", current->path.c_str());
    if (ImGui::BeginDragDropTarget()) {
        const auto acceptTexture = [&](const ImGuiPayload* payload) {
            if (!payload) return false;
            const char* data = static_cast<const char*>(payload->Data);
            size_t offset = 0;
            while (offset < static_cast<size_t>(payload->DataSize)) {
                const size_t remaining = static_cast<size_t>(payload->DataSize) - offset;
                const char* terminator = static_cast<const char*>(std::memchr(data + offset, '\0', remaining));
                if (!terminator) break;
                const size_t length = static_cast<size_t>(terminator - (data + offset));
                const auto* entry = c.assets.FindByPath(std::string(data + offset, length));
                if (compatible(entry)) {
                    texturePath = PathToUtf8(c.assets.AbsPath(entry->path).lexically_relative(materialDirectory));
                    m_materialDirty = true;
                    if (std::strcmp(label,"Érdesség")==0) m_material.roughnessChannel=2;
                    if (std::strcmp(label,"Árnyékolás")==0) m_material.occlusionChannel=1;
                    if (std::strcmp(label,"Alapszín")==0) m_material.useAlbedo=1.0f;
                    if (packedSurface) { m_material.roughnessChannel=2; m_material.occlusionChannel=1; }
                    return true;
                }
                offset += length + 1;
            }
            return false;
        };
        bool accepted = acceptTexture(ImGui::AcceptDragDropPayload("SZ_TEXTURE_ASSET"));
        if (!accepted) accepted = acceptTexture(ImGui::AcceptDragDropPayload("SZ_ASSETS"));
        if (!accepted) acceptTexture(ImGui::AcceptDragDropPayload("SZ_ATTACH_ASSET"));
        ImGui::EndDragDropTarget();
    }
}

void InspectorPanel::DrawMaterialAsset(EditorContext& c, const AssetEntry& asset) {
    const std::string assetPath = asset.path;
    if (m_materialPath != asset.path) {
        if (!m_materialPath.empty() && m_materialDirty) m_materialDrafts[m_materialPath] = m_material;
        m_materialPath = asset.path;
        m_materialError.clear();
        if (auto draft = m_materialDrafts.find(asset.path); draft != m_materialDrafts.end()) {
            m_material = draft->second; m_materialDirty = true; m_materialLoaded = true;
        } else {
            m_materialDirty = false;
            m_materialLoaded = LoadMaterialAsset(c.assets.AbsPath(asset.path), m_material);
        }
        if (!m_materialLoaded) m_materialError = "Nem támogatott anyagfájl.";
    }
    ImGui::PushID(asset.path.c_str());
    ImGui::TextColored(ImVec4(1.0f,0.72f,0.32f,1), "%s", asset.name.c_str());
    if (!m_materialLoaded) {
        if (c.renderer) c.renderer->ClearMaterialPreview();
        ImGui::TextWrapped("%s", m_materialError.c_str()); ImGui::PopID(); return;
    }

    if (ImGui::BeginCombo("Material preset","Choose preset")) {
        struct Preset {
            const char* name;
            float color[3];
            float roughness,metallic,coat;
        };
        const Preset presets[]={
            {"Plastic",{.12f,.28f,.65f},.4f,0,0},
            {"Iron",{.77f,.78f,.79f},.35f,1,0},
            {"Aluminum",{.96f,.96f,.96f},.2f,1,0},
            {"Copper",{.98f,.82f,.76f},.25f,1,0},
            {"Gold",{1,.94f,.78f},.25f,1,0},
            {"Rubber",{.05f,.05f,.05f},.85f,0,0},
            {"Concrete",{.55f,.54f,.52f},.9f,0,0},
            {"Asphalt",{.12f,.12f,.12f},.95f,0,0},
            {"Car Paint",{.92f,.87f,.74f},.3f,0,1}
        };
        for(const auto& preset:presets) {
            if(ImGui::Selectable(preset.name)) {
                std::copy_n(preset.color,3,m_material.color);
                m_material.roughness=preset.roughness;
                m_material.metallic=preset.metallic;
                m_material.clearCoat=preset.coat;
                m_material.coatRoughness=.12f;
                m_material.Reflectance=.5f;
                m_material.useAlbedo=0;
                m_material.roughnessTexture.clear();
                m_material.metallicTexture.clear();
                m_materialDirty=true;
            }
        }
        ImGui::EndCombo();
    }    if (c.renderer) {
        auto material=ToRuntimeMaterial(c.assets.AbsPath(asset.path));
        c.renderer->SetMaterialPreview(asset.path,material);
        auto& target=c.renderer->RenderMaterialSphere(material,m_previewYaw,m_previewPitch);
        ImGui::Image((ImTextureID)target.color->srv.gpu.ptr,ImVec2(256,256));
        if(ImGui::IsItemHovered() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
            m_previewYaw+=ImGui::GetIO().MouseDelta.x*.01f;
            m_previewPitch=std::clamp(m_previewPitch+ImGui::GetIO().MouseDelta.y*.01f,-1.4f,1.4f);
        }
    }
    if (ImGui::GetContentRegionAvail().x > 245.0f) ImGui::SameLine();
    ImGui::BeginGroup();
    ImGui::TextColored(m_materialDirty ? ImVec4(1.0f,0.66f,0.22f,1.0f) : ImVec4(0.43f,0.82f,0.52f,1.0f),
        m_materialDirty ? "Módosítva" : "Mentve");
    ImGui::TextWrapped("%s", asset.path.c_str());
    ImGui::EndGroup();
    char name[128]{};
    std::strncpy(name, m_material.name.c_str(), sizeof(name) - 1);
    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Anyagnév"); ImGui::SameLine();
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::InputText("##anyagnev", name, sizeof(name))) { m_material.name = name; m_materialDirty = true; }
    ImGui::Separator();

    if (ImGui::BeginTabBar("##anyag")) {
        if (ImGui::BeginTabItem("Felület")) {
            const char* surfaceTypes[] = {"Fedő", "Áttetsző"};
            int surface = m_material.opacity < 0.999f ? 1 : 0;
            if (ImGui::Combo("Felülettípus", &surface, surfaceTypes, IM_ARRAYSIZE(surfaceTypes))) {
                m_material.opacity = surface ? std::min(m_material.opacity, 0.7f) : 1.0f; m_materialDirty = true;
            }
            if (surface) m_materialDirty |= ImGui::SliderFloat("Fedettség", &m_material.opacity, 0.02f, 0.98f, "%.2f");
            ImGui::Separator();
            m_materialDirty |= ImGui::ColorEdit3("Alapszín", m_material.color, ImGuiColorEditFlags_Float);
            m_materialDirty |= ImGui::SliderFloat("Fémesség", &m_material.metallic, 0.0f, 1.0f, "%.3f");
            m_materialDirty |= ImGui::SliderFloat("Érdesség", &m_material.roughness, 0.06f, 1.0f, "%.3f");
            m_materialDirty |= ImGui::SliderFloat("Reflectance", &m_material.Reflectance,0,1);
            m_materialDirty |= ImGui::SliderFloat("Ambient Occlusion", &m_material.AmbientOcclusion,0,1);
            m_materialDirty |= ImGui::DragFloat("Emissive luminance (cd/m2)", &m_material.EmissiveIntensity,.1f,0,100000);
            m_materialDirty |= ImGui::SliderFloat("Anisotropy", &m_material.Anisotropy,-.95f,.95f);
            m_materialDirty |= ImGui::SliderAngle("Anisotropy Direction", &m_material.AnisotropyRotation);
            m_materialDirty |= ImGui::DragFloat("Detail Scale", &m_material.DetailScale,.1f,.01f,256);
            m_materialDirty |= ImGui::SliderFloat("Detail Albedo Strength", &m_material.DetailAlbedoStrength,0,1);
            m_materialDirty |= ImGui::SliderFloat("Detail Normal Strength", &m_material.DetailNormalStrength,0,3);
            m_materialDirty |= ImGui::SliderFloat("Clear Coat Normal Strength", &m_material.CoatNormalStrength,0,3);            m_materialDirty |= ImGui::SliderFloat("Normálerősség", &m_material.normalStrength, 0.0f, 3.0f);
            m_materialDirty |= ImGui::SliderFloat("Érdességkontraszt", &m_material.roughnessContrast, 0.0f, 2.0f);
            m_materialDirty |= ImGui::SliderFloat("Legkisebb érdesség", &m_material.roughnessFloor, 0.06f, 1.0f);
            m_materialDirty |= ImGui::ColorEdit3("Fénykibocsátás", m_material.emission, ImGuiColorEditFlags_Float);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Textúrák")) {
            if (ImGui::InputInt("Csomaghely",&m_material.packSlot)) { m_material.packSlot=std::max(0,m_material.packSlot); m_materialDirty=true; }
            const int sizes[]{1024,2048,4096};
            const char* labels[]{"1024","2048","4096"};
            int size=m_material.packSize==1024 ? 0 : m_material.packSize==2048 ? 1 : 2;
            if (ImGui::Combo("Felbontás",&size,labels,3)) { m_material.packSize=sizes[size]; m_materialDirty=true; }
            DrawTextureSlot(c, "Felületcsomag", m_material.surfacePack, true);
            DrawTextureSlot(c, "Alapszín", m_material.albedoTexture);
            DrawTextureSlot(c, "Clear Coat Normal", m_material.coatNormalTexture);
            DrawTextureSlot(c, "Detail Normal", m_material.detailNormalTexture);
            DrawTextureSlot(c, "Detail Albedo", m_material.detailAlbedoTexture);            DrawTextureSlot(c, "Normál", m_material.normalTexture);
            DrawTextureSlot(c, "Érdesség", m_material.roughnessTexture);
            DrawTextureSlot(c, "Fémesség", m_material.metallicTexture);
            DrawTextureSlot(c, "Árnyékolás", m_material.occlusionTexture);
            ImGui::TextDisabled("A textúrákat a Projekt ablakból is idehúzhatod.");
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Bevonat")) {
            m_materialDirty |= ImGui::SliderFloat("Rozsda fedettsége", &m_material.rustAmount, 0.0f, 1.0f, "%.2f");
            m_materialDirty |= ImGui::SliderFloat("Erősség", &m_material.clearCoat, 0.0f, 1.0f, "%.3f");
            m_materialDirty |= ImGui::SliderFloat("Lakk érdessége", &m_material.coatRoughness, 0.06f, 1.0f, "%.3f");
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Részletek")) {
            bool asphalt = m_material.asphalt > 0.5f, albedo = m_material.useAlbedo > 0.5f;
            if (ImGui::Checkbox("Aszfaltfelület", &asphalt)) { m_material.asphalt = asphalt ? 1.0f : 0.0f; m_materialDirty = true; }
            if (ImGui::Checkbox("Alapszíntextúra használata", &albedo)) { m_material.useAlbedo = albedo ? 1.0f : 0.0f; m_materialDirty = true; }
            m_materialDirty |= ImGui::SliderFloat("Nedvesség", &m_material.wetness, 0.0f, 1.0f, "%.3f");
            m_materialDirty |= ImGui::DragFloat("Textúralépték", &m_material.textureScale, 0.02f, 0.01f, 256.0f, "%.3f");
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::InputScalar("Alapszínréteg", ImGuiDataType_U32, &m_material.albedoLayer)) m_materialDirty = true;
            m_materialDirty |= ImGui::DragFloat4("UV-transzformáció", m_material.uv, 0.01f, -100.0f, 100.0f, "%.3f");
            ImGui::Separator();
            m_materialDirty |= ImGui::Checkbox("Kétoldalas felület", &m_material.twoSided);
            m_materialDirty |= ImGui::Checkbox("Fedés csúcspontok alfájából", &m_material.vertexCoverage);
            const char* channels[] = {"Anyagérték", "Vörös", "Zöld", "Kék", "Alfa"};
            m_materialDirty |= ImGui::SliderFloat("Alfaküszöb", &m_material.alphaCutoff, 0.0f, 1.0f);
            m_materialDirty |= ImGui::SliderFloat("Levél fényáteresztése", &m_material.leafTransmission, 0.0f, 1.0f);
            ImGui::BeginDisabled(!m_material.roughnessTexture.empty());
            m_materialDirty |= ImGui::Combo("Érdességmaszk", &m_material.roughnessChannel, channels, IM_ARRAYSIZE(channels));
            ImGui::EndDisabled();
            ImGui::BeginDisabled(!m_material.occlusionTexture.empty());
            m_materialDirty |= ImGui::Combo("Árnyékolási maszk", &m_material.occlusionChannel, channels, IM_ARRAYSIZE(channels));
            ImGui::EndDisabled();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    ImGui::Separator();
    if (m_materialDirty) {
        const float buttonWidth = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        if (ImGui::Button("Mentés", ImVec2(buttonWidth, 0))) {
            if (SaveMaterialAsset(c.assets.AbsPath(assetPath), m_material)) {
                if (c.renderer) c.renderer->ReloadBMWMaterial(assetPath);
                c.assets.Refresh(); m_materialDirty = false; m_materialError.clear();
                m_materialDrafts.erase(assetPath);
                if (c.renderer) c.renderer->ClearMaterialPreview();
                SZ_INFO("Assets", "Saved material '{}'", assetPath);
            } else m_materialError = "Az anyag mentése sikertelen.";
        }
        ImGui::SameLine();
        if (ImGui::Button("Elvetés", ImVec2(buttonWidth, 0))) {
            m_materialLoaded = LoadMaterialAsset(c.assets.AbsPath(assetPath), m_material);
            m_materialDirty = false; m_materialDrafts.erase(assetPath);
            if (c.renderer) c.renderer->ClearMaterialPreview();
            if (!m_materialLoaded) m_materialError = "Az anyag újratöltése sikertelen.";
        }
        if (m_materialDirty && c.renderer) c.renderer->SetMaterialPreview(assetPath, ToRuntimeMaterial(c.assets.AbsPath(assetPath)));
    } else if (c.renderer) {
        c.renderer->ClearMaterialPreview();
    }
    if (!m_materialError.empty()) ImGui::TextWrapped("%s", m_materialError.c_str());
    ImGui::PopID();
}

void InspectorPanel::OnGui(EditorContext& c) {
    InspectorStyle style;
    if (!ImGui::Begin("Inspektor###Inspector", &open)) { ImGui::End(); return; }
    if (!c.selectedAssetPath.empty()) {
        const AssetEntry* asset = c.assets.FindByPath(c.selectedAssetPath);
        if (asset && asset->type == AssetType::Material) {
            DrawMaterialAsset(c, *asset); ImGui::End(); return;
        }
        c.selectedAssetPath.clear();
    }
    GameObject* o = c.Active();
    if (!o) {
        if (c.renderer) c.renderer->ClearMaterialPreview();
        ImGui::TextDisabled("Válassz egy objektumot vagy anyagot."); ImGui::End(); return;
    }
    if (c.selection.ids.size() > 1) ImGui::TextDisabled("%zu kijelölt objektum · az aktív objektum tulajdonságai", c.selection.ids.size());
    DrawHeader(c, o);
    ImGui::Button("Húzz ide szkriptet vagy anyagot", ImVec2(-FLT_MIN, 0));
    if (ImGui::BeginDragDropTarget()) {
        if (const auto* asset = ImGui::AcceptDragDropPayload("SZ_ATTACH_ASSET"))
            AttachScriptAsset(c, o, static_cast<const char*>(asset->Data), asset->DataSize);
        ImGui::EndDragDropTarget();
    }
    ImGui::Separator();
    for (int i = 0; i < (int)o->components.size(); ++i) {
        size_t before = o->components.size();
        DrawComponent(c, o, i);
        if (o->components.size() != before) break;               // a component was removed; redraw next frame
        ImGui::Spacing();
    }
    ImGui::Separator();
    struct SharedMaterial { std::string path, name; std::vector<std::string> users; bool bodyPaint=false; };
    std::vector<SharedMaterial> materials;
    const auto collect = [&](auto&& self, GameObject* node) -> void {
        const auto add = [&](const std::string& path, const std::string& name, bool bodyPaint=false) {
            auto found=std::find_if(materials.begin(),materials.end(),[&](const SharedMaterial& material){return material.path==path;});
            if (found==materials.end()) { materials.push_back({path,name,{node->name},bodyPaint}); }
            else {
                found->bodyPaint |= bodyPaint;
                if (std::find(found->users.begin(),found->users.end(),node->name)==found->users.end()) found->users.push_back(node->name);
            }
        };
        if (const auto* renderer=node->Get<MeshRenderer>()) {
            if (const auto* surf=node->Get<NativeSurface>(); c.renderer && surf && surf->enabled && surf->mesh==NativeMesh::BMW) {
                const bool body=surf->carPart==1 || surf->carPart==0;
                for (const auto& slot : c.renderer->BMWSlotsFor(c.scene->name,body ? renderer->materialAsset : std::string{}))
                    if (surf->carPart < 1 || surf->carPart > 8 || (slot.parts & (1u << (surf->carPart-1))))
                        add(slot.path,slot.name,slot.bodyPaint);
            } else if (!renderer->materialAsset.empty()) {
                add(renderer->materialAsset,PathToUtf8(PathFromUtf8(renderer->materialAsset).stem()));
            }
        }
        for (auto* child:node->children) self(self,child);
    };
    collect(collect,o);
    std::stable_partition(materials.begin(),materials.end(),[](const SharedMaterial& material){return material.bodyPaint;});
    bool showingMaterial = false;
    const std::string heading = "Anyagok (" + std::to_string(materials.size()) + ")###assignedMaterials";
    if (!materials.empty() && ImGui::CollapsingHeader(heading.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
        auto selected = std::find_if(materials.begin(), materials.end(),
            [&](const SharedMaterial& entry) { return entry.path == m_materialPath; });
        if (selected == materials.end()) selected = materials.begin();
        if (materials.size() > 1) {
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::BeginCombo("##assigned", selected->name.c_str())) {
                for (auto it = materials.begin(); it != materials.end(); ++it)
                    if (ImGui::Selectable((it->name+"###"+it->path).c_str(), it == selected)) selected = it;
                ImGui::EndCombo();
            }
        }
        if (const auto* asset = c.assets.FindByPath(selected->path)) {
            ImGui::TextDisabled("%zu objektum használja", selected->users.size());
            if (selected->bodyPaint) ImGui::TextUnformatted("Karosszéria fényezése / Paint Color");
            DrawMaterialAsset(c, *asset);
            showingMaterial = true;
        } else ImGui::TextDisabled("Hiányzó anyag: %s", selected->path.c_str());
    }
    if (!showingMaterial && c.renderer) c.renderer->ClearMaterialPreview();
    DrawAddComponent(c, o);
    ImGui::End();
}
} // namespace sz::editor
