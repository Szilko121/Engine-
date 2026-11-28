#include "SzEditor/ProjectPanel.h"
#include "SzEditor/EditorActions.h"
#include "SzEditor/Icons.h"
#include "SzPlatform/Paths.h"
#include "Scene/TextureImage.hpp"
#include <cmath>
#include <algorithm>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <unordered_map>

namespace sz::editor {
namespace {
const char* kFilters[] = {"All", "Folders", "Scenes", "Textures", "Models", "Materials", "Audio", "Scripts", "Shaders"};
bool PassFilter(int f, const AssetEntry& e) {
    switch (f) {
    case 1: return e.isFolder; case 2: return e.type == AssetType::Scene; case 3: return e.type == AssetType::Texture;
    case 4: return e.type == AssetType::Model; case 5: return e.type == AssetType::Material; case 6: return e.type == AssetType::Audio;
    case 7: return e.type == AssetType::Script; case 8: return e.type == AssetType::Shader; default: return true;
    }
}
ImU32 TypeColor(AssetType t) {
    switch (t) {
    case AssetType::Scene: return IM_COL32(120, 140, 170, 255); case AssetType::Prefab: return IM_COL32(90, 150, 230, 255);
    case AssetType::Material: return IM_COL32(170, 110, 200, 255); case AssetType::Texture: return IM_COL32(90, 175, 110, 255);
    case AssetType::Model: return IM_COL32(230, 150, 70, 255); case AssetType::Audio: return IM_COL32(70, 180, 180, 255);
    case AssetType::Script: return IM_COL32(220, 200, 80, 255); case AssetType::Shader: return IM_COL32(220, 100, 150, 255);
    default: return IM_COL32(130, 130, 136, 255);
    }
}
std::string Truncate(std::string s, float maxW) {
    if (ImGui::CalcTextSize(s.c_str()).x <= maxW) return s;
    while (!s.empty()) {
        do { s.pop_back(); } while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80);
        if (ImGui::CalcTextSize((s + "...").c_str()).x <= maxW) break;
    }
    return s + "...";
}
std::string Stem(const AssetEntry& e) { return e.isFolder ? e.name : PathToUtf8(PathFromUtf8(e.name).stem()); }
std::string SizeText(u64 b) { if (b < 1024) return std::to_string(b) + " B"; if (b < 1024 * 1024) return std::to_string(b / 1024) + " KB"; return std::to_string(b / (1024 * 1024)) + " MB"; }
std::string TimeText(i64 unix) { std::time_t t = (std::time_t)unix; std::tm tm{}; localtime_s(&tm, &t); char b[32]; std::strftime(b, sizeof b, "%Y-%m-%d %H:%M", &tm); return b; }
std::string LastSegment(const std::string& p) { size_t k = p.rfind('/'); return k == std::string::npos ? p : p.substr(k + 1); }

Json MakePrefabDocument(const std::string& name, Json objects) {
    Json prefab = Json::MakeObject();
    prefab.Set("format", "szprefab"); prefab.Set("version", 1); prefab.Set("name", name);
    prefab.Set("objects", std::move(objects));
    return prefab;
}

Json MakeBuiltinPrefab(EditorContext& c, const std::string& name, BuiltinMesh mesh, int lightType, bool camera) {
    Scene prefabScene(&c.registry);
    GameObject* object = prefabScene.Create(name);
    if (mesh != BuiltinMesh::Count) {
        static_cast<MeshFilter*>(prefabScene.AddComponent(object, "MeshFilter"))->mesh = mesh;
        prefabScene.AddComponent(object, "MeshRenderer");
    }
    if (lightType >= 0) {
        auto* light = static_cast<Light*>(prefabScene.AddComponent(object, "Light"));
        light->type = static_cast<LightType>(lightType);
        object->GetTransform().localPosition = {0, lightType == 0 ? 3.0f : 0.0f, 0};
        if (lightType == 0) object->GetTransform().localEuler = {50, -30, 0};
    }
    if (name == "FPS Character") { object->tag = "Player"; prefabScene.AddComponent(object,"CharacterController"); }
    if (camera) prefabScene.AddComponent(object, "Camera");
    return MakePrefabDocument(name, SerializeObjects({object}));
}

struct MaterialPreviewData {
    struct Maps { std::array<u32,64*64> albedo, normal, mask; };
    std::shared_ptr<Maps> maps;
    int roughnessChannel = 0, occlusionChannel = 0;
    float normalStrength = 1, contrast = 1, floor = 0.06f;
    float color[3]{0.32f, 0.38f, 0.48f};
    float roughness = 0.42f;
    float metallic = 0.15f;
    float opacity = 1.0f;
    float emission[3]{};
    float clearCoat = 0.0f;
    float coatRoughness = 0.18f;
    std::string albedoTexture, normalTexture, roughnessTexture, metallicTexture, occlusionTexture;
    std::string surfacePack;
    int packSlot = 0, packSize = 4096;
    bool useAlbedo = true;
    bool hasMetallicMap = false;
};

bool LoadPackedMaps(MaterialPreviewData& data, const fs::path& materialFile, const std::string& pack, int slot, int size) {
    if (pack.empty() || slot < 0 || (size != 1024 && size != 2048 && size != 4096)) return false;
    const i64 stride=size==1024 ? 5592448LL : (4LL*((4LL*size*size-1)/3)+15)&~15LL;
    const i64 mip=16LL*(size*size-64*64)/3;
    std::ifstream pixels(materialFile.parent_path()/PathFromUtf8(pack),std::ios::binary);
    if (!pixels) return false;
    auto maps=std::make_shared<MaterialPreviewData::Maps>();
    int i=0;
    for (auto* map : {&maps->albedo,&maps->normal,&maps->mask}) {
        pixels.seekg((3LL*slot+i++)*stride+mip);
        pixels.read(reinterpret_cast<char*>(map->data()),sizeof(*map));
    }
    if (!pixels) return false;
    data.maps=std::move(maps);
    data.hasMetallicMap=true;
    return true;
}

bool LoadTexturePreview64(const fs::path& file, std::array<u32,64*64>& out) {
    struct CachedTexture { fs::file_time_type::duration::rep stamp{}; std::array<u32,64*64> pixels{}; };
    static std::unordered_map<std::string, CachedTexture> cache;
    const std::string extension=ToLowerAscii(PathToUtf8(file.extension()));
    if (extension!=".bgra" && extension!=".png" && extension!=".jpg" && extension!=".jpeg" &&
        extension!=".bmp" && extension!=".tif" && extension!=".tiff" && extension!=".gif") return false;
    std::error_code ec;
    const auto stamp = fs::last_write_time(file, ec).time_since_epoch().count();
    if (ec) return false;
    const std::string key = PathToUtf8(file.lexically_normal());
    if (auto it=cache.find(key); it!=cache.end() && it->second.stamp==stamp) { out=it->second.pixels; return true; }
    MyEngine::TextureImageBGRA source;
    if (!MyEngine::ReadTextureImageBGRA(file,source)) return false;
    for (u32 y=0;y<64;++y) for (u32 x=0;x<64;++x)
        out[y*64+x]=source.pixels[(y*source.height/64)*source.width+(x*source.width/64)];
    cache[key]={stamp,out};
    return true;
}

void ApplyTextureMaps(MaterialPreviewData& data, const fs::path& materialFile) {
    const bool any = (data.useAlbedo && !data.albedoTexture.empty()) || !data.normalTexture.empty() || !data.roughnessTexture.empty() ||
                     !data.metallicTexture.empty() || !data.occlusionTexture.empty();
    if (!data.maps && any) {
        data.maps = std::make_shared<MaterialPreviewData::Maps>();
        data.maps->albedo.fill(0xffffffffu);
        data.maps->normal.fill(0xff8080ffu);
        data.maps->mask.fill(0xffff8000u);
    } else if (data.maps && (any || !data.useAlbedo)) {
        data.maps = std::make_shared<MaterialPreviewData::Maps>(*data.maps);
    }
    if (data.maps && !data.useAlbedo) data.maps->albedo.fill(0xffffffffu);
    if (!any) return;
    std::array<u32,64*64> image{};
    const auto load = [&](const std::string& relative, auto&& apply) {
        if (!relative.empty() && LoadTexturePreview64(materialFile.parent_path()/PathFromUtf8(relative),image))
            for (size_t i=0;i<image.size();++i) apply(i,image[i]);
    };
    if (data.useAlbedo) load(data.albedoTexture,[&](size_t i,u32 p){ data.maps->albedo[i]=p; });
    load(data.normalTexture,[&](size_t i,u32 p){ data.maps->normal[i]=p; });
    load(data.roughnessTexture,[&](size_t i,u32 p){ data.maps->mask[i]=(data.maps->mask[i]&0xffff00ffu)|(((p>>16)&255u)<<8); });
    data.hasMetallicMap = data.hasMetallicMap || !data.metallicTexture.empty();
    load(data.metallicTexture,[&](size_t i,u32 p){ data.maps->mask[i]=(data.maps->mask[i]&0xffffff00u)|((p>>16)&255u); });
    load(data.occlusionTexture,[&](size_t i,u32 p){ data.maps->mask[i]=(data.maps->mask[i]&0xff00ffffu)|(((p>>16)&255u)<<16); });
}

MaterialPreviewData LoadMaterialPreview(const AssetEntry& entry, const fs::path& file, bool includeSeparateTextures = true) {
    struct CachedPreview { u64 size{}; i64 modified{}; fs::file_time_type::duration::rep stamp{}; MaterialPreviewData data; };
    static std::unordered_map<std::string, CachedPreview> cache;
    auto& cached = cache[entry.path];
    std::error_code ec;
    const auto stamp = fs::last_write_time(file, ec).time_since_epoch().count();
    if (includeSeparateTextures && cached.size == entry.size && cached.modified == entry.modifiedUnix && cached.stamp == stamp) return cached.data;

    MaterialPreviewData data;
    std::ifstream in(file);
    std::string format, name;
    if (in >> format >> std::quoted(name)
           >> data.color[0] >> data.color[1] >> data.color[2]
           >> data.roughness >> data.metallic) {
        float unusedAsphalt = 0.0f;
        in >> data.opacity >> data.emission[0] >> data.emission[1] >> data.emission[2] >> data.clearCoat >> data.coatRoughness >> unusedAsphalt;
        if (format == "MYENGINE_MATERIAL_2" || format == "MYENGINE_MATERIAL_3") {
            float wet, scale, use, uv[4], cutoff, transmission;
            int layer, occlusion, twoSided, vertexCoverage;
            if (in >> wet >> scale >> use >> uv[0] >> uv[1] >> uv[2] >> uv[3] >> layer >> cutoff >> transmission
                   >> data.roughnessChannel >> occlusion >> twoSided >> vertexCoverage >> std::quoted(data.surfacePack)
                   >> data.packSlot >> data.packSize >> data.normalStrength >> data.contrast >> data.floor) {
                data.useAlbedo=use>0.5f; data.occlusionChannel=occlusion;
            }
            if (format == "MYENGINE_MATERIAL_3")
                in >> std::quoted(data.albedoTexture) >> std::quoted(data.normalTexture)
                   >> std::quoted(data.roughnessTexture) >> std::quoted(data.metallicTexture)
                   >> std::quoted(data.occlusionTexture);
        } else if (format != "MYENGINE_MATERIAL_1") data = MaterialPreviewData{};
    }
    if (!data.occlusionTexture.empty()) data.occlusionChannel=1;
    if (!data.surfacePack.empty()) LoadPackedMaps(data,file,data.surfacePack,data.packSlot,data.packSize);
    if (includeSeparateTextures) ApplyTextureMaps(data,file);
    for (float& c : data.color) c = std::clamp(c, 0.0f, 1.0f);
    data.roughness = std::clamp(data.roughness, 0.06f, 1.0f);
    data.metallic = std::clamp(data.metallic, 0.0f, 1.0f);
    data.opacity = std::clamp(data.opacity, 0.02f, 1.0f);
    for (float& c : data.emission) c = std::clamp(c, 0.0f, 32.0f);
    data.clearCoat = std::clamp(data.clearCoat, 0.0f, 1.0f);
    data.coatRoughness = std::clamp(data.coatRoughness, 0.06f, 1.0f);
    if (includeSeparateTextures) cached = {entry.size, entry.modifiedUnix, stamp, data};
    return data;
}

float LinearToSrgb(float x) {
    x = std::max(0.0f, x);
    return x <= 0.0031308f ? x * 12.92f : 1.055f * std::pow(x, 1.0f / 2.4f) - 0.055f;
}

ImU32 PreviewColor(float r, float g, float b, float alpha = 1.0f) {
    auto byte = [](float x) { return (int)std::lround(std::clamp(x, 0.0f, 1.0f) * 255.0f); };
    return IM_COL32(byte(LinearToSrgb(r)), byte(LinearToSrgb(g)), byte(LinearToSrgb(b)), byte(alpha));
}

void DrawMaterialSphere(ImDrawList* draw, ImVec2 center, float radius, const MaterialPreviewData& material) {
    struct V3 { float x, y, z; };
    constexpr int longitudeSegments = 64;
    constexpr int latitudeSegments = 40;
    constexpr int vertexCount = (longitudeSegments + 1) * (latitudeSegments + 1);
    constexpr int indexCount = longitudeSegments * latitudeSegments * 6;
    const float rough = std::clamp(material.roughness * (1.0f - 0.58f * material.clearCoat), 0.06f, 1.0f);
    const float exponent = 5.0f + (1.0f - rough) * (1.0f - rough) * 260.0f;
    const float coatExponent = 6.0f + (1.0f - material.coatRoughness) * (1.0f - material.coatRoughness) * 300.0f;
    const V3 light{-0.46f, 0.56f, 0.69f};
    const V3 half{-0.24f, 0.30f, 0.92f};
    // ImGui's primitive shader samples its texture for every vertex; use the atlas white texel.
    const ImVec2 uv = ImGui::GetIO().Fonts->TexUvWhitePixel;

    // A small contact shadow gives the thumbnail a grounded studio-render look.
    draw->AddEllipseFilled(ImVec2(center.x + radius * 0.08f, center.y + radius * 0.86f),
        ImVec2(radius * 0.72f, radius * 0.16f), IM_COL32(0, 0, 0, 46), 0.0f, 32);
    draw->AddCircleFilled(center, radius, IM_COL32(27, 32, 41, 255), 64);

    auto shade = [&](float nx, float ny, float nz, int texel) {
        float tint[3]{1,1,1};
        float power = exponent;
        float metallic = material.metallic;
        float occlusion = 1.0f;
        if (material.maps) {
            const auto albedo = material.maps->albedo[texel], normal = material.maps->normal[texel];
            for (int k=0;k<3;++k) tint[k]=std::pow(float((albedo>>(16-8*k))&255)/255,2.2f);
            if (material.hasMetallicMap) metallic=float(material.maps->mask[texel]&255u)/255.0f;
            if (material.occlusionChannel>=1 && material.occlusionChannel<=4) {
                const int shifts[]{16,8,0,24};
                occlusion=float((material.maps->mask[texel]>>shifts[material.occlusionChannel-1])&255u)/255.0f;
            }
            const float tx = (float((normal>>16)&255)/127.5f-1)*material.normalStrength;
            const float ty = (float((normal>>8)&255)/127.5f-1)*material.normalStrength;
            float radial = std::max(0.001f,std::hypot(nx,nz));
            float x = nx + tx*nz/radial - ty*nx*ny/radial;
            float y = ny + ty*radial;
            float z = nz - tx*nx/radial - ty*nz*ny/radial;
            float len = std::max(0.001f,std::sqrt(x*x+y*y+z*z));
            nx=x/len; ny=y/len; nz=z/len;
            if (material.roughnessChannel>=1 && material.roughnessChannel<=4) {
                const int shifts[]{16,8,0,24};
                float mask=float((material.maps->mask[texel]>>shifts[material.roughnessChannel-1])&255)/255;
                float r=std::clamp(rough+(mask-0.5f)*material.contrast,material.floor,1.0f);
                power=5+(1-r)*(1-r)*260;
            }
        }
        const float ndotl = std::max(0.0f, nx * light.x + ny * light.y + nz * light.z);
        const float ndoth = std::max(0.0f, nx * half.x + ny * half.y + nz * half.z);
        const float viewFresnel = std::pow(1.0f - std::clamp(nz, 0.0f, 1.0f), 5.0f);
        const float specular = std::pow(ndoth, power) * (1.15f - rough * 0.35f);
        const float coat = material.clearCoat * std::pow(ndoth, coatExponent) * 1.45f;
        float out[3];
        for (int channel = 0; channel < 3; ++channel) {
            const float base = material.color[channel] * tint[channel];
            const float f0 = 0.04f * (1.0f - metallic) + base * metallic;
            const float diffuse = base * (0.095f + ndotl * 0.43f) * (1.0f - metallic) * (0.35f + 0.65f * occlusion);
            const float environment = base * (0.035f + viewFresnel * 0.055f) * metallic * (0.35f + 0.65f * occlusion);
            out[channel] = diffuse + environment + f0 * (0.045f + specular) + coat * 0.9f + material.emission[channel];
        }
        return PreviewColor(out[0], out[1], out[2], material.opacity);
    };

    draw->PrimReserve(indexCount, vertexCount);
    const unsigned int baseIndex = draw->_VtxCurrentIdx;
    for (int lat = 0; lat <= latitudeSegments; ++lat) {
        const float phi = -0.5f * kPi + kPi * static_cast<float>(lat) / latitudeSegments;
        const float cp = std::cos(phi), ny = std::sin(phi);
        for (int lon = 0; lon <= longitudeSegments; ++lon) {
            const float theta = -0.5f * kPi + kPi * static_cast<float>(lon) / longitudeSegments;
            const float nx = cp * std::sin(theta), nz = cp * std::cos(theta);
            const ImVec2 p(center.x + nx * radius, center.y - ny * radius);
            draw->PrimWriteVtx(p, uv, shade(nx, ny, nz, (lon%64)+64*((40-lat)*63/40)));
        }
    }
    for (int lat = 0; lat < latitudeSegments; ++lat) {
        for (int lon = 0; lon < longitudeSegments; ++lon) {
            const unsigned int a = baseIndex + lat * (longitudeSegments + 1) + lon;
            const unsigned int b = a + 1;
            const unsigned int d = a + longitudeSegments + 1;
            const unsigned int c = d + 1;
            // Keep the triangles clockwise in screen space for the DX12 GUI backend.
            draw->PrimWriteIdx(static_cast<ImDrawIdx>(a)); draw->PrimWriteIdx(static_cast<ImDrawIdx>(c)); draw->PrimWriteIdx(static_cast<ImDrawIdx>(b));
            draw->PrimWriteIdx(static_cast<ImDrawIdx>(a)); draw->PrimWriteIdx(static_cast<ImDrawIdx>(d)); draw->PrimWriteIdx(static_cast<ImDrawIdx>(c));
        }
    }
    draw->AddCircle(center, radius, IM_COL32(179, 200, 223, 178), 64, 1.0f);
}

void DrawScenePreview(ImDrawList* draw, ImVec2 center, ImVec2 size, bool isBMW, bool isSunset) {
    const ImVec2 lo(center.x - size.x * 0.5f, center.y - size.y * 0.5f);
    const ImVec2 hi(center.x + size.x * 0.5f, center.y + size.y * 0.5f);
    draw->PushClipRect(lo, hi, true);
    if (isSunset) {
        draw->AddRectFilledMultiColor(lo, hi, IM_COL32(71, 103, 151, 255), IM_COL32(71, 103, 151, 255), IM_COL32(246, 149, 85, 255), IM_COL32(246, 149, 85, 255));
    } else {
        draw->AddRectFilledMultiColor(lo, hi, IM_COL32(76, 129, 181, 255), IM_COL32(76, 129, 181, 255), IM_COL32(194, 207, 215, 255), IM_COL32(194, 207, 215, 255));
    }
    const float horizon = lo.y + size.y * 0.59f;
    const ImVec2 sun(center.x - size.x * 0.29f, lo.y + size.y * (isSunset ? 0.51f : 0.33f));
    if (isSunset) {
        draw->AddCircleFilled(sun, size.y * 0.23f, IM_COL32(255, 179, 96, 28), 32);
        draw->AddCircleFilled(sun, size.y * 0.15f, IM_COL32(255, 192, 118, 45), 32);
    }
    draw->AddCircleFilled(sun, size.y * (isSunset ? 0.10f : 0.075f), isSunset ? IM_COL32(255, 226, 164, 255) : IM_COL32(255, 247, 218, 255), 32);

    // Layered cloud silhouettes make a scene card readable at asset-grid size.
    const ImU32 cloud = isSunset ? IM_COL32(255, 206, 185, 132) : IM_COL32(245, 249, 252, 154);
    const ImVec2 clouds[] = {{lo.x + size.x * .58f, lo.y + size.y * .20f}, {lo.x + size.x * .79f, lo.y + size.y * .31f}, {lo.x + size.x * .30f, lo.y + size.y * .13f}};
    for (const ImVec2& p : clouds) {
        const float r = size.y * .075f;
        draw->AddEllipseFilled(p, ImVec2(r * 1.8f, r * .65f), cloud, 0.0f, 20);
        draw->AddCircleFilled(ImVec2(p.x - r * .48f, p.y - r * .13f), r * .58f, cloud, 16);
        draw->AddCircleFilled(ImVec2(p.x + r * .25f, p.y - r * .25f), r * .72f, cloud, 16);
    }

    const ImVec2 hillA[] = {{lo.x, horizon + size.y * .025f}, {lo.x + size.x * .18f, horizon - size.y * .05f}, {lo.x + size.x * .34f, horizon + size.y * .01f}, {lo.x + size.x * .52f, horizon - size.y * .065f}, {hi.x, horizon + size.y * .005f}};
    draw->AddConvexPolyFilled(hillA, IM_ARRAYSIZE(hillA), IM_COL32(72, 92, 105, 255));
    draw->AddRectFilled(ImVec2(lo.x, horizon), ImVec2(hi.x, hi.y), IM_COL32(57, 65, 72, 255));

    // Parking-lot lights, perimeter and wet highlights add recognizable depth cues.
    draw->AddRectFilled(ImVec2(lo.x, horizon - size.y * .015f), ImVec2(hi.x, horizon + size.y * .075f), IM_COL32(81, 88, 91, 255));
    const float lampX[] = {lo.x + size.x * .14f, lo.x + size.x * .86f};
    for (float x : lampX) {
        draw->AddLine(ImVec2(x, horizon - size.y * .31f), ImVec2(x, horizon + size.y * .025f), IM_COL32(27, 35, 42, 245), 1.5f);
        draw->AddLine(ImVec2(x - size.x * .035f, horizon - size.y * .30f), ImVec2(x + size.x * .035f, horizon - size.y * .30f), IM_COL32(31, 38, 44, 255), 1.8f);
        draw->AddCircleFilled(ImVec2(x, horizon - size.y * .30f), size.y * .025f, isSunset ? IM_COL32(255, 191, 121, 255) : IM_COL32(244, 232, 190, 230), 12);
    }

    const ImVec2 road[] = {{center.x - size.x * .43f, hi.y}, {center.x - size.x * .25f, horizon + size.y * .02f}, {center.x + size.x * .25f, horizon + size.y * .02f}, {center.x + size.x * .43f, hi.y}};
    draw->AddConvexPolyFilled(road, IM_ARRAYSIZE(road), IM_COL32(47, 53, 59, 255));
    draw->AddLine(ImVec2(center.x, horizon + size.y * .13f), ImVec2(center.x, hi.y - size.y * .025f), IM_COL32(229, 213, 171, 220), 1.2f);
    draw->AddLine(ImVec2(lo.x + size.x * .13f, hi.y - size.y * .05f), ImVec2(lo.x + size.x * .29f, horizon + size.y * .04f), IM_COL32(211, 210, 194, 190), 1.0f);
    draw->AddLine(ImVec2(hi.x - size.x * .13f, hi.y - size.y * .05f), ImVec2(hi.x - size.x * .29f, horizon + size.y * .04f), IM_COL32(211, 210, 194, 190), 1.0f);
    draw->AddEllipseFilled(ImVec2(center.x + size.x * .30f, horizon + size.y * .27f), ImVec2(size.x * .095f, size.y * .027f), IM_COL32(151, 184, 197, 100), 0.0f, 24);
    draw->AddEllipseFilled(ImVec2(center.x - size.x * .28f, horizon + size.y * .34f), ImVec2(size.x * .11f, size.y * .022f), isSunset ? IM_COL32(241, 158, 92, 110) : IM_COL32(138, 167, 181, 90), 0.0f, 24);

    if (isBMW) {
        const float carY = lo.y + size.y * .69f;
        const float carW = size.x * .43f, carH = size.y * .18f;
        const ImVec2 carLo(center.x - carW * .5f, carY), carHi(center.x + carW * .5f, carY + carH);
        draw->AddRectFilled(carLo, carHi, IM_COL32(24, 40, 58, 255), 4.0f);
        const ImVec2 roof[] = {{center.x - carW * .31f, carY + carH * .10f}, {center.x - carW * .17f, carY - carH * .42f}, {center.x + carW * .13f, carY - carH * .42f}, {center.x + carW * .32f, carY + carH * .10f}};
        draw->AddConvexPolyFilled(roof, IM_ARRAYSIZE(roof), IM_COL32(26, 45, 65, 255));
        const ImVec2 glass[] = {{center.x - carW * .13f, carY - carH * .31f}, {center.x + carW * .10f, carY - carH * .31f}, {center.x + carW * .24f, carY + carH * .04f}, {center.x - carW * .23f, carY + carH * .04f}};
        draw->AddConvexPolyFilled(glass, IM_ARRAYSIZE(glass), IM_COL32(130, 169, 194, 245));
        draw->AddLine(ImVec2(center.x - carW * .03f, carY - carH * .31f), ImVec2(center.x - carW * .025f, carY + carH * .04f), IM_COL32(190, 207, 218, 235), 1.0f);
        draw->AddLine(ImVec2(center.x - carW * .40f, carY + carH * .34f), ImVec2(center.x + carW * .40f, carY + carH * .34f), IM_COL32(115, 154, 179, 220), 1.0f);
        draw->AddRectFilled(ImVec2(center.x + carW * .11f, carY + carH * .30f), ImVec2(center.x + carW * .27f, carY + carH * .62f), IM_COL32(15, 20, 26, 245), 2.0f);
        draw->AddCircleFilled(ImVec2(center.x - carW * .39f, carY + carH * .32f), carH * .11f, IM_COL32(250, 220, 156, 255), 12);
        draw->AddCircleFilled(ImVec2(center.x - carW * .29f, carY + carH * .78f), carH * .30f, IM_COL32(19, 22, 26, 255), 20);
        draw->AddCircleFilled(ImVec2(center.x + carW * .30f, carY + carH * .78f), carH * .30f, IM_COL32(19, 22, 26, 255), 20);
        draw->AddCircle(ImVec2(center.x - carW * .29f, carY + carH * .78f), carH * .15f, IM_COL32(157, 174, 185, 230), 20, 1.0f);
        draw->AddCircle(ImVec2(center.x + carW * .30f, carY + carH * .78f), carH * .15f, IM_COL32(157, 174, 185, 230), 20, 1.0f);
        draw->AddLine(ImVec2(carLo.x + 3, carHi.y - 2), ImVec2(carHi.x - 3, carHi.y - 2), IM_COL32(202, 215, 222, 255), 1.0f);
    } else {
        const float cube = size.y * .22f;
        const ImVec2 front[] = {{center.x - cube * .43f, horizon + size.y * .12f}, {center.x, horizon + size.y * .18f}, {center.x, horizon + size.y * .18f + cube}, {center.x - cube * .43f, horizon + size.y * .12f + cube}};
        draw->AddConvexPolyFilled(front, IM_ARRAYSIZE(front), IM_COL32(146, 160, 174, 255));
        const ImVec2 side[] = {{center.x, horizon + size.y * .18f}, {center.x + cube * .43f, horizon + size.y * .12f}, {center.x + cube * .43f, horizon + size.y * .12f + cube}, {center.x, horizon + size.y * .18f + cube}};
        draw->AddConvexPolyFilled(side, IM_ARRAYSIZE(side), IM_COL32(101, 119, 139, 255));
        const ImVec2 top[] = {{center.x - cube * .43f, horizon + size.y * .12f}, {center.x, horizon + size.y * .18f}, {center.x + cube * .43f, horizon + size.y * .12f}, {center.x, horizon + size.y * .06f}};
        draw->AddConvexPolyFilled(top, IM_ARRAYSIZE(top), IM_COL32(184, 197, 208, 255));
    }
    draw->PopClipRect();
    draw->AddRect(lo, hi, IM_COL32(180, 202, 220, 175), 4.0f, 0, 1.0f);
}

void DrawPrefabPreview(ImDrawList* draw, ImVec2 center, float size, const std::string& name) {
    const std::string lower = ToLowerAscii(name);
    if (lower.find("sphere") != std::string::npos) {
        MaterialPreviewData material; material.color[0] = 0.28f; material.color[1] = 0.57f; material.color[2] = 0.82f;
        DrawMaterialSphere(draw, center, size * 0.41f, material);
    } else if (lower.find("plane") != std::string::npos) {
        const ImVec2 points[] = {{center.x-size*.40f,center.y-size*.12f},{center.x+size*.40f,center.y-size*.12f},
            {center.x+size*.28f,center.y+size*.27f},{center.x-size*.28f,center.y+size*.27f}};
        draw->AddConvexPolyFilled(points, IM_ARRAYSIZE(points), IM_COL32(101, 139, 174, 255));
        for (int i=1;i<4;++i) {
            const float t=i/4.0f;
            draw->AddLine(ImVec2(center.x-size*.40f+t*size*.80f,center.y-size*.12f),
                ImVec2(center.x-size*.28f+t*size*.56f,center.y+size*.27f),IM_COL32(184,207,225,120),1.0f);
        }
        draw->AddLine(points[0],points[1],IM_COL32(194,218,236,180),1.0f);
    } else if (lower.find("light") != std::string::npos) {
        draw->AddCircleFilled(center, size*.20f, IM_COL32(255, 193, 83, 235), 28);
        draw->AddCircle(center, size*.34f, IM_COL32(255, 196, 92, 125), 32, 1.5f);
        draw->AddLine(ImVec2(center.x,center.y+size*.20f),ImVec2(center.x,center.y+size*.40f),IM_COL32(238,195,120,220),2.0f);
    } else if (lower.find("camera") != std::string::npos) {
        draw->AddRectFilled(ImVec2(center.x-size*.30f,center.y-size*.18f),ImVec2(center.x+size*.18f,center.y+size*.18f),IM_COL32(103,123,148,255),4.0f);
        const ImVec2 lens[]={{center.x+size*.18f,center.y-size*.16f},{center.x+size*.42f,center.y-size*.30f},{center.x+size*.42f,center.y+size*.30f},{center.x+size*.18f,center.y+size*.16f}};
        draw->AddConvexPolyFilled(lens,IM_ARRAYSIZE(lens),IM_COL32(73,91,113,255));
        draw->AddCircleFilled(ImVec2(center.x-size*.05f,center.y),size*.105f,IM_COL32(36,50,67,255),24);
    } else {
        const ImVec2 front[]={{center.x-size*.34f,center.y-size*.15f},{center.x,center.y-size*.29f},{center.x,center.y+size*.26f},{center.x-size*.34f,center.y+size*.12f}};
        const ImVec2 side[]={{center.x,center.y-size*.29f},{center.x+size*.34f,center.y-size*.15f},{center.x+size*.34f,center.y+size*.12f},{center.x,center.y+size*.26f}};
        const ImVec2 top[]={{center.x-size*.34f,center.y-size*.15f},{center.x,center.y-size*.42f},{center.x+size*.34f,center.y-size*.15f},{center.x,center.y-size*.29f}};
        draw->AddConvexPolyFilled(front,IM_ARRAYSIZE(front),IM_COL32(103,149,193,255));
        draw->AddConvexPolyFilled(side,IM_ARRAYSIZE(side),IM_COL32(70,111,152,255));
        draw->AddConvexPolyFilled(top,IM_ARRAYSIZE(top),IM_COL32(157,192,222,255));
    }
}
}

void DrawTextureThumbnail(const fs::path& file, float size, std::streamoff offset, int side) {
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(size,size));
    if (!ImGui::IsItemVisible()) return;
    auto* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(origin, origin + ImVec2(size,size), IM_COL32(35,40,48,255), 3);
    std::array<u32,64*64> pixels;
    bool loaded = false;
    if (!file.empty() && offset >= 0) {
        struct Tile { fs::file_time_type stamp; std::array<u32,4096> pixels; };
        static std::unordered_map<std::string,Tile> tiles;
        const auto key = PathToUtf8(file) + "#" + std::to_string(offset) + "/" + std::to_string(side);
        std::error_code ec;
        const auto stamp = fs::last_write_time(file,ec);
        auto it = tiles.find(key);
        if (!ec && (it == tiles.end() || it->second.stamp != stamp)) {
            std::vector<u32> source(side*side);
            std::ifstream input(file,std::ios::binary);
            input.seekg(offset);
            if (input.read(reinterpret_cast<char*>(source.data()),source.size()*sizeof(u32))) {
                Tile tile{stamp,{}};
                for (int y=0;y<64;++y) for (int x=0;x<64;++x)
                    tile.pixels[y*64+x] = source[(y*side/64)*side+x*side/64];
                it = tiles.insert_or_assign(key,std::move(tile)).first;
            }
        }
        if (!ec && it != tiles.end() && it->second.stamp == stamp) { pixels=it->second.pixels; loaded=true; }
    } else if (!file.empty()) loaded=LoadTexturePreview64(file,pixels);
    if (!loaded) {
        DrawIcon(draw, Icon::File, origin + ImVec2(size/2,size/2), size*0.56f, IM_COL32(125,136,150,255));
        return;
    }
    constexpr int samples = 16;
    const float step = size/samples;
    for (int y=0; y<samples; ++y) for (int x=0; x<samples; ++x) {
        const u32 pixel = pixels[(y*4)*64 + x*4];
        draw->AddRectFilled(origin + ImVec2(x*step,y*step), origin + ImVec2((x+1)*step,(y+1)*step),
                            IM_COL32((pixel>>16)&255,(pixel>>8)&255,pixel&255,255));
    }
}

void DrawInspectorMaterialPreview(const AssetEntry& asset, const fs::path& file, const MaterialPreviewConfig& material) {
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float diameter = std::min(132.0f, ImGui::GetContentRegionAvail().x);
    MaterialPreviewData preview = LoadMaterialPreview(asset,file,false);
    std::copy_n(material.color,3,preview.color);
    preview.roughness=material.roughness; preview.metallic=material.metallic;
    preview.opacity=material.opacity;
    std::copy_n(material.emission,3,preview.emission);
    preview.clearCoat=material.clearCoat; preview.coatRoughness=material.coatRoughness;
    preview.normalStrength=material.normalStrength; preview.contrast=material.roughnessContrast;
    preview.floor=material.roughnessFloor; preview.roughnessChannel=material.roughnessChannel;
    preview.occlusionChannel=material.occlusionChannel;
    preview.useAlbedo=material.useAlbedo;
    if (preview.surfacePack!=material.surfacePack || preview.packSlot!=material.packSlot || preview.packSize!=material.packSize) {
        preview.maps.reset();
        preview.hasMetallicMap=false;
        if (!material.surfacePack.empty()) LoadPackedMaps(preview,file,material.surfacePack,material.packSlot,material.packSize);
    }
    preview.surfacePack=material.surfacePack; preview.packSlot=material.packSlot; preview.packSize=material.packSize;
    preview.albedoTexture=material.albedoTexture; preview.normalTexture=material.normalTexture;
    preview.roughnessTexture=material.roughnessTexture; preview.metallicTexture=material.metallicTexture;
    preview.occlusionTexture=material.occlusionTexture;
    const bool hasSeparateMaps = (material.useAlbedo && !material.albedoTexture.empty()) || !material.normalTexture.empty() ||
        !material.roughnessTexture.empty() || !material.metallicTexture.empty() || !material.occlusionTexture.empty();
    if (!material.useAlbedo && material.surfacePack.empty() && !hasSeparateMaps) preview.maps.reset();
    ApplyTextureMaps(preview,file);
    DrawMaterialSphere(ImGui::GetWindowDrawList(), ImVec2(origin.x+diameter/2,origin.y+diameter/2), diameter*0.46f, preview);
    ImGui::Dummy(ImVec2(diameter,diameter));
}

void ProjectPanel::RenameSelected(EditorContext& c) { if (m_selected.size() == 1) if (const AssetEntry* e = c.assets.FindByPath(m_selected[0])) BeginRename(e->path, Stem(*e)); }
void ProjectPanel::DuplicateSelected(EditorContext& c) { for (auto p : m_selected) Report(c.assets.Duplicate(p), "Duplicate"); }
void ProjectPanel::DeleteSelected() { if (!m_selected.empty()) m_deleteTarget = m_selected[0]; }   // one at a time (confirmation dialog)
void ProjectPanel::ShowSelectedInExplorer(EditorContext& c) { ShowInExplorer(c.assets.AbsPath(m_selected.empty() ? c.currentFolder : m_selected[0])); }

void ProjectPanel::Report(const Result<std::string>& r, const char* what) { if (!r) SZ_ERROR("Project", "{} failed: {}", what, r.error()); }

void ProjectPanel::BeginRename(const std::string& path, const std::string& name) {
    m_renaming = path; m_focusRename = true;
    std::strncpy(m_renameBuf, name.c_str(), sizeof(m_renameBuf) - 1); m_renameBuf[sizeof(m_renameBuf) - 1] = 0;
}

void ProjectPanel::EnsureObjectLibrary(EditorContext& c) {
    if (m_objectLibraryProject == c.project.root) return;
    m_objectLibraryProject = c.project.root;
    auto ensureFolder = [&](const std::string& path, const std::string& parent, const std::string& name) {
        if (!c.assets.FindByPath(path)) {
            auto result = c.assets.CreateFolder(parent, name);
            if (!result) SZ_WARN("Assets", "Could not create object library folder '{}': {}", path, result.error());
        }
    };
    ensureFolder("Assets/Objects", "Assets", "Objects");
    ensureFolder("Assets/Objects/Primitives", "Assets/Objects", "Primitives");
    ensureFolder("Assets/Objects/Lights", "Assets/Objects", "Lights");
    ensureFolder("Assets/Objects/Cameras", "Assets/Objects", "Cameras");
    ensureFolder("Assets/Objects/Characters","Assets/Objects","Characters");
    struct Builtin { const char* folder; const char* name; BuiltinMesh mesh; int light; bool camera; };
    const Builtin builtins[] = {
        {"Assets/Objects/Characters", "FPS Character", BuiltinMesh::Count, -1, true},
        {"Assets/Objects/Primitives", "Cube", BuiltinMesh::Cube, -1, false},
        {"Assets/Objects/Primitives", "Sphere", BuiltinMesh::Sphere, -1, false},
        {"Assets/Objects/Primitives", "Plane", BuiltinMesh::Plane, -1, false},
        {"Assets/Objects/Primitives", "Cylinder", BuiltinMesh::Cylinder, -1, false},
        {"Assets/Objects/Lights", "Directional Light", BuiltinMesh::Count, 0, false},
        {"Assets/Objects/Lights", "Point Light", BuiltinMesh::Count, 1, false},
        {"Assets/Objects/Lights", "Spot Light", BuiltinMesh::Count, 2, false},
        {"Assets/Objects/Cameras", "Camera", BuiltinMesh::Count, -1, true},
    };
    for (const auto& entry : builtins) {
        const std::string path = std::string(entry.folder) + "/" + entry.name + ".szprefab";
        if (c.assets.FindByPath(path)) continue;
        const Json doc = MakeBuiltinPrefab(c, entry.name, entry.mesh, entry.light, entry.camera);
        auto result = c.assets.CreateTextAsset(entry.folder, entry.name, ".szprefab", doc.Dump(2));
        if (!result) SZ_WARN("Assets", "Could not create built-in object '{}': {}", entry.name, result.error());
    }
}



void ProjectPanel::CreatePrefabFromSelection(EditorContext& c) {
    const auto selected = FilterTopLevel(SelectedObjects(c));
    if (selected.empty()) return;
    EnsureObjectLibrary(c);
    std::vector<const GameObject*> roots(selected.begin(), selected.end());
    std::string base = c.Active() ? c.Active()->name : selected.front()->name;
    for (char& ch : base) if (std::string_view("<>:\"/\\|?*").find(ch) != std::string_view::npos) ch = '_';
    if (!AssetDatabase::IsValidName(base)) base = "New Prefab";
    auto result = c.assets.CreateTextAsset("Assets/Objects", base, ".szprefab", MakePrefabDocument(base, SerializeObjects(roots)).Dump(2));
    if (!result) { SZ_ERROR("Assets", "Could not create prefab: {}", result.error()); return; }
    m_selected.assign(1, result.value());
    c.selectedAssetPath.clear();
    c.currentFolder = "Assets/Objects";
}

void ProjectPanel::SelectItem(EditorContext& c, const AssetEntry& e, const std::vector<const AssetEntry*>& order, int index) {
    const ImGuiIO& io = ImGui::GetIO();
    if (io.KeyShift && m_anchorIndex >= 0 && m_anchorIndex < (int)order.size()) {
        if (!io.KeyCtrl) m_selected.clear();
        for (int i = std::min(m_anchorIndex, index); i <= std::max(m_anchorIndex, index); ++i) if (!IsSelected(order[i]->path)) m_selected.push_back(order[i]->path);
    } else if (io.KeyCtrl) {
        auto it = std::find(m_selected.begin(), m_selected.end(), e.path);
        if (it != m_selected.end()) m_selected.erase(it); else m_selected.push_back(e.path);
        m_anchorIndex = index;
    } else { m_selected.assign(1, e.path); m_anchorIndex = index; }
    SyncAssetInspector(c);
}

void ProjectPanel::SyncAssetInspector(EditorContext& c) {
    if (m_selected.size() == 1) {
        const AssetEntry* asset = c.assets.FindByPath(m_selected.front());
        if (asset && asset->type == AssetType::Material) c.selectedAssetPath = asset->path;
    }
}

void ProjectPanel::HandleDrop(EditorContext& c, const std::string& dest) {
    if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload("SZ_ASSETS")) {
        std::vector<std::string> paths; const char* d = static_cast<const char*>(p->Data); size_t n = p->DataSize, i = 0;
        while (i < n) { std::string s(d + i); i += s.size() + 1; if (!s.empty()) paths.push_back(s); }
        for (auto& a : paths) { if (LastSegment(a).empty()) continue; auto r = c.assets.Move(a, dest); if (!r) SZ_WARN("Project", "Move '{}' -> '{}': {}", a, dest, r.error()); }
        m_selected.clear();
        c.selectedAssetPath.clear();
    }
}

void ProjectPanel::DrawCreateMenu(EditorContext& c, const std::string& folder) {
    if (ImGui::MenuItem("Folder")) Report(c.assets.CreateFolder(folder, "New Folder"), "Create folder");
    if (ImGui::MenuItem("Scene")) {
        Scene tmp(&c.registry); BuildDefaultScene(tmp); tmp.name = "New Scene";
        Report(c.assets.CreateTextAsset(folder, "New Scene", ".szscene", SceneToJson(tmp).Dump(2)), "Create scene");
    }
    if (ImGui::MenuItem("Material")) Report(c.assets.CreateMaterial(folder), "Create material");
    if (ImGui::MenuItem("Prefab from Selection", nullptr, false, !c.selection.ids.empty())) CreatePrefabFromSelection(c);
}

void ProjectPanel::DrawFolderTree(EditorContext& c, const std::string& rel, bool defaultOpen) {
    auto subs = c.assets.SubFolders(rel);
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanFullWidth;
    if (subs.empty()) flags |= ImGuiTreeNodeFlags_Leaf;
    if (c.currentFolder == rel && !m_search[0]) flags |= ImGuiTreeNodeFlags_Selected;
    if (defaultOpen || c.currentFolder.rfind(rel + "/", 0) == 0) ImGui::SetNextItemOpen(true, ImGuiCond_Once);
    bool nodeOpen = ImGui::TreeNodeEx(rel.c_str(), flags, "%s", LastSegment(rel).c_str());
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen()) { c.currentFolder = rel; m_search[0] = 0; m_selected.clear(); }
    if (ImGui::BeginDragDropTarget()) { HandleDrop(c, rel); ImGui::EndDragDropTarget(); }
    if (ImGui::BeginPopupContextItem("##treectx")) {
        if (ImGui::BeginMenu("Create")) { DrawCreateMenu(c, rel); ImGui::EndMenu(); }
        if (ImGui::MenuItem("Show in Explorer")) ShowInExplorer(c.assets.AbsPath(rel));
        if (ImGui::MenuItem("Add to Favorites") && std::find(m_favorites.begin(), m_favorites.end(), rel) == m_favorites.end()) m_favorites.push_back(rel);
        ImGui::EndPopup();
    }
    if (nodeOpen) { for (auto& s : subs) DrawFolderTree(c, s, false); ImGui::TreePop(); }
}

void ProjectPanel::DrawItemContextMenu(EditorContext& c, const AssetEntry* e) {
    if (ImGui::BeginMenu("Create")) { DrawCreateMenu(c, e && e->isFolder ? e->path : c.currentFolder); ImGui::EndMenu(); }
    if (e) {
        ImGui::Separator();
        if (ImGui::MenuItem("Open", nullptr, false, e->isFolder || e->type == AssetType::Scene)) {
            if (e->isFolder) { c.currentFolder = e->path; m_search[0] = 0; } else if (c.requestOpenScene) c.requestOpenScene(e->path);
        }
        if (ImGui::MenuItem("Show in Explorer")) ShowInExplorer(c.assets.AbsPath(e->path));
        if (ImGui::MenuItem("Rename", "F2")) BeginRename(e->path, Stem(*e));
        if (ImGui::MenuItem("Duplicate")) Report(c.assets.Duplicate(e->path), "Duplicate");
        if (ImGui::MenuItem("Delete", "Del")) m_deleteTarget = e->path;
        if (e->isFolder && ImGui::MenuItem("Add to Favorites") && std::find(m_favorites.begin(), m_favorites.end(), e->path) == m_favorites.end()) m_favorites.push_back(e->path);
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Refresh")) { std::vector<std::string> w; c.assets.Refresh(&w); for (auto& s : w) SZ_WARN("Assets", "{}", s); }
}

void ProjectPanel::DrawContent(EditorContext& c) {
    // breadcrumb
    if (m_search[0]) ImGui::TextDisabled("Search results for '%s'", m_search);
    else {
        std::string acc; size_t start = 0; const std::string& cur = c.currentFolder;
        while (start <= cur.size()) {
            size_t k = cur.find('/', start); std::string seg = cur.substr(start, k == std::string::npos ? std::string::npos : k - start);
            acc += (acc.empty() ? "" : "/") + seg;
            if (start) { ImGui::SameLine(0, 2); ImGui::TextDisabled(">"); ImGui::SameLine(0, 2); }
            ImGui::PushID(acc.c_str());
            if (ImGui::SmallButton(seg.c_str())) c.currentFolder = acc;
            ImGui::PopID();
            if (k == std::string::npos) break; start = k + 1;
        }
    }
    ImGui::Separator();

    std::vector<const AssetEntry*> items;
    for (auto* e : (m_search[0] ? c.assets.Search(m_search) : c.assets.ListFolder(c.currentFolder))) if (PassFilter(m_typeFilter, *e)) items.push_back(e);

    ImGui::BeginChild("##items", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_None);
    const ImGuiIO& io = ImGui::GetIO();
    if (m_listView) {
        if (ImGui::BeginTable("##list", 5, ImGuiTableFlags_Resizable | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 3.0f); ImGui::TableSetupColumn("Type", 0, 1.0f);
            ImGui::TableSetupColumn("Size", 0, 0.8f); ImGui::TableSetupColumn("Modified", 0, 1.5f); ImGui::TableSetupColumn("Import", 0, 1.2f);
            ImGui::TableSetupScrollFreeze(0, 1); ImGui::TableHeadersRow();
            for (int i = 0; i < (int)items.size(); ++i) {
                const AssetEntry& e = *items[i]; ImGui::PushID(e.path.c_str());
                ImGui::TableNextRow(); ImGui::TableSetColumnIndex(0);
                float h = ImGui::GetFrameHeight(); ImVec2 p = ImGui::GetCursorScreenPos();
                if (m_renaming == e.path) {
                    if (m_focusRename) { ImGui::SetKeyboardFocusHere(); m_focusRename = false; }
                    if (ImGui::InputText("##rn", m_renameBuf, sizeof(m_renameBuf), ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll) || ImGui::IsItemDeactivated()) {
                        if (!ImGui::IsKeyPressed(ImGuiKey_Escape)) Report(c.assets.Rename(e.path, m_renameBuf), "Rename");
                        m_renaming.clear();
                    }
                } else {
                    if (ImGui::Selectable(("    " + e.name).c_str(), IsSelected(e.path), ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick)) {
                        SelectItem(c, e, items, i);
                        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) { if (e.isFolder) { c.currentFolder = e.path; m_search[0] = 0; m_selected.clear(); } else if (e.type == AssetType::Scene && c.requestOpenScene) c.requestOpenScene(e.path); }
                    }
                    DrawIcon(ImGui::GetWindowDrawList(), e.isFolder ? Icon::Folder : Icon::File, ImVec2(p.x + h * 0.45f, p.y + h * 0.5f), h * 0.6f, e.isFolder ? IM_COL32(220, 180, 90, 255) : TypeColor(e.type));
                    if (ImGui::BeginDragDropSource()) {
                        std::string payload; if (!IsSelected(e.path)) { m_selected.assign(1, e.path); SyncAssetInspector(c); }
                        for (auto& s : m_selected) payload += s + '\0';
                        if (const auto ext = PathFromUtf8(e.path).extension(); ext == ".szscript" || ext == ".cs" || ext == ".cpp" || e.type == AssetType::Material)
                            ImGui::SetDragDropPayload("SZ_ATTACH_ASSET", e.path.c_str(), e.path.size()+1);
                        else ImGui::SetDragDropPayload("SZ_ASSETS", payload.data(), payload.size()); ImGui::TextUnformatted(e.name.c_str()); ImGui::EndDragDropSource();
                    }
                    if (e.isFolder && ImGui::BeginDragDropTarget()) { HandleDrop(c, e.path); ImGui::EndDragDropTarget(); }
                    if (ImGui::BeginPopupContextItem("##ictx")) { if (!IsSelected(e.path)) { m_selected.assign(1, e.path); SyncAssetInspector(c); } DrawItemContextMenu(c, &e); ImGui::EndPopup(); }
                }
                ImGui::TableSetColumnIndex(1); ImGui::TextUnformatted(AssetTypeName(e.type));
                ImGui::TableSetColumnIndex(2); if (!e.isFolder) ImGui::TextUnformatted(SizeText(e.size).c_str());
                ImGui::TableSetColumnIndex(3); if (!e.isFolder) ImGui::TextUnformatted(TimeText(e.modifiedUnix).c_str());
                ImGui::TableSetColumnIndex(4); ImGui::TextDisabled(e.isFolder ? "-" : "Registered (no importer yet)");
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
    } else {
        const float cellW = m_iconSize + 22.0f, cellH = m_iconSize + 12.0f + ImGui::GetTextLineHeight() * 2.0f;
        int cols = std::max(1, (int)(ImGui::GetContentRegionAvail().x / cellW));
        for (int i = 0; i < (int)items.size(); ++i) {
            const AssetEntry& e = *items[i]; ImGui::PushID(e.path.c_str());
            if (i % cols != 0) ImGui::SameLine(0, 0);
            ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::InvisibleButton("##cell", ImVec2(cellW, cellH));
            const bool hov = ImGui::IsItemHovered(), sel = IsSelected(e.path);
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) SelectItem(c, e, items, i);
            if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) { if (e.isFolder) { c.currentFolder = e.path; m_search[0] = 0; m_selected.clear(); } else if (e.type == AssetType::Scene && c.requestOpenScene) c.requestOpenScene(e.path); }
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && !sel) { m_selected.assign(1, e.path); SyncAssetInspector(c); }
            if (ImGui::BeginDragDropSource()) {
                std::string payload; if (!IsSelected(e.path)) { m_selected.assign(1, e.path); SyncAssetInspector(c); }
                for (auto& s : m_selected) payload += s + '\0';
                if (const auto ext = PathFromUtf8(e.path).extension(); ext == ".szscript" || ext == ".cs" || ext == ".cpp" || e.type == AssetType::Material)
                            ImGui::SetDragDropPayload("SZ_ATTACH_ASSET", e.path.c_str(), e.path.size()+1);
                        else ImGui::SetDragDropPayload("SZ_ASSETS", payload.data(), payload.size()); ImGui::TextUnformatted(e.name.c_str()); ImGui::EndDragDropSource();
            }
            if (e.isFolder && ImGui::BeginDragDropTarget()) { HandleDrop(c, e.path); ImGui::EndDragDropTarget(); }
            if (ImGui::BeginPopupContextItem("##gctx")) { DrawItemContextMenu(c, &e); ImGui::EndPopup(); }
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 cardMin = p + ImVec2(2.0f, 2.0f), cardMax = p + ImVec2(cellW - 2.0f, cellH - 2.0f);
            dl->AddRectFilled(cardMin, cardMax, sel ? IM_COL32(34, 65, 96, 255) : (hov ? IM_COL32(35, 43, 55, 255) : IM_COL32(25, 30, 39, 255)), 5.0f);
            dl->AddRect(cardMin, cardMax, sel ? IM_COL32(67, 151, 224, 255) : IM_COL32(42, 51, 65, 255), 5.0f, 0, sel ? 1.5f : 1.0f);
            ImVec2 ic = p + ImVec2(cellW * 0.5f, m_iconSize * 0.5f + 7.0f);
            if (e.isFolder) DrawIcon(dl, Icon::Folder, ic, m_iconSize * 0.8f, IM_COL32(224, 177, 89, 255));
            else if (e.type == AssetType::Material) {
                const auto material = LoadMaterialPreview(e, c.assets.AbsPath(e.path));
                DrawMaterialSphere(dl, ic, m_iconSize * 0.41f, material);
            } else if (e.type == AssetType::Scene) {
                const std::string scenePath = c.scenePath.empty() ? std::string() : PathToUtf8(c.scenePath.lexically_relative(c.assets.Root()));
                const bool isActiveScene = scenePath == e.path;
                ViewTarget* scenePreview = isActiveScene ? c.scenePreviewTarget : nullptr;
                if (scenePreview && scenePreview->rendered && scenePreview->color) {
                    const ImVec2 previewMin(p.x + 7.0f, p.y + 6.0f);
                    const ImVec2 previewMax(p.x + cellW - 7.0f, p.y + m_iconSize * 0.76f);
                    dl->PushClipRect(previewMin, previewMax, true);
                    dl->AddRectFilled(previewMin, previewMax, IM_COL32(17, 22, 29, 255), 4.0f);
                    dl->AddImage((ImTextureID)scenePreview->color->srv.gpu.ptr, previewMin, previewMax);
                    dl->PopClipRect();
                    dl->AddRect(previewMin, previewMax, IM_COL32(168, 193, 220, 180), 4.0f, 0, 1.0f);
                    const ImVec2 badgeSize(31.0f, ImGui::GetTextLineHeight() + 5.0f);
                    const ImVec2 badgeMin(previewMax.x - badgeSize.x - 4.0f, previewMin.y + 4.0f);
                    dl->AddRectFilled(badgeMin, badgeMin + badgeSize, IM_COL32(8, 14, 20, 218), 3.0f);
                    dl->AddText(badgeMin + ImVec2(5.0f, 2.0f), IM_COL32(142, 220, 174, 255), isActiveScene ? "LIVE" : "3D");
                } else {
                    const std::string lowerName = ToLowerAscii(e.name);
                    DrawScenePreview(dl, ic, ImVec2(m_iconSize * 0.92f, m_iconSize * 0.68f), lowerName.find("bmw") != std::string::npos, lowerName.find("sunset") != std::string::npos);
                }
            } else if (e.type == AssetType::Script) {
                const auto ext = PathFromUtf8(e.path).extension();
                const Icon icon = ext == ".szscript" ? Icon::ScriptController : ext == ".cs" ? Icon::ScriptCSharp : Icon::ScriptCpp;
                DrawIcon(dl, icon, ic, m_iconSize * .78f, IM_COL32(223,238,249,255));
            } else if (e.type == AssetType::Prefab) {
                DrawPrefabPreview(dl, ic, m_iconSize, Stem(e));
            } else {
                float w = m_iconSize * 0.62f, h = m_iconSize * 0.8f; ImVec2 a = ic - ImVec2(w * 0.5f, h * 0.5f), b = ic + ImVec2(w * 0.5f, h * 0.5f);
                dl->AddRectFilled(a, b, IM_COL32(74, 74, 80, 255), 3.0f);
                dl->AddRectFilled(a, ImVec2(b.x, a.y + h * 0.26f), TypeColor(e.type), 3.0f, ImDrawFlags_RoundCornersTop);
                if (m_iconSize >= 56) { std::string ext = ToLowerAscii(PathToUtf8(PathFromUtf8(e.name).extension())); if (!ext.empty()) ext.erase(0, 1); ImVec2 ts = ImGui::CalcTextSize(ext.c_str()); dl->AddText(ImVec2(ic.x - ts.x * 0.5f, ic.y + h * 0.1f), IM_COL32(200, 200, 205, 255), ext.c_str()); }
            }
            ImVec2 tp = p + ImVec2(3, m_iconSize + 10.0f);
            if (m_renaming == e.path) {
                ImGui::SetCursorScreenPos(tp); ImGui::SetNextItemWidth(cellW - 6);
                if (m_focusRename) { ImGui::SetKeyboardFocusHere(); m_focusRename = false; }
                if (ImGui::InputText("##rn", m_renameBuf, sizeof(m_renameBuf), ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll) || ImGui::IsItemDeactivated()) {
                    if (!ImGui::IsKeyPressed(ImGuiKey_Escape)) Report(c.assets.Rename(e.path, m_renameBuf), "Rename");
                    m_renaming.clear();
                }
            } else {
                std::string t = Truncate(Stem(e), cellW - 8); float tw = ImGui::CalcTextSize(t.c_str()).x;
                dl->AddText(ImVec2(p.x + (cellW - tw) * 0.5f, tp.y), IM_COL32(224, 230, 240, 255), t.c_str());
                const auto ext = PathFromUtf8(e.path).extension();
                const char* type = ext == ".cs" ? "C# Script" : (ext == ".cpp" || ext == ".szscript") ? "C++ Script" : e.isFolder ? "Folder" : AssetTypeName(e.type);
                ImVec2 typeSize = ImGui::CalcTextSize(type);
                dl->AddText(ImVec2(p.x + (cellW - typeSize.x) * 0.5f, tp.y + ImGui::GetTextLineHeight()), IM_COL32(121, 138, 158, 255), type);
            }
            ImGui::PopID();
        }
    }
    if (ImGui::IsWindowHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsAnyItemHovered()) { m_selected.clear(); c.selectedAssetPath.clear(); }
    if (ImGui::BeginPopupContextWindow("##pempty", ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) { DrawItemContextMenu(c, nullptr); ImGui::EndPopup(); }
    if (ImGui::BeginDragDropTarget()) { HandleDrop(c, c.currentFolder); ImGui::EndDragDropTarget(); }

    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !io.WantTextInput && m_renaming.empty() && m_selected.size() == 1) {
        if (const AssetEntry* e = c.assets.FindByPath(m_selected[0])) {
            if (ImGui::IsKeyPressed(ImGuiKey_F2, false)) BeginRename(e->path, Stem(*e));
            if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) m_deleteTarget = e->path;
        }
    }
    ImGui::EndChild();
}

void ProjectPanel::DrawBottomBar(EditorContext& c) {
    ImGui::Separator();
    ImGui::SetNextItemWidth(std::max(40.0f, ImGui::GetContentRegionAvail().x - 330));
    if (ImGui::InputTextWithHint("##psearch", "Search assets", m_search, sizeof(m_search))) m_selected.clear();
    ImGui::SameLine(); ImGui::SetNextItemWidth(90); ImGui::Combo("##pfilter", &m_typeFilter, kFilters, IM_ARRAYSIZE(kFilters));
    ImGui::SameLine(); if (ImGui::Button(m_listView ? "List" : "Grid")) m_listView = !m_listView;
    ImGui::SameLine(); ImGui::SetNextItemWidth(90); ImGui::SliderFloat("##psize", &m_iconSize, 32.0f, 128.0f, "");
    ImGui::SameLine(); ImGui::TextDisabled("%zu missing .meta target(s)", c.assets.OrphanMetas().size());
    if (ImGui::IsItemHovered() && !c.assets.OrphanMetas().empty()) ImGui::SetTooltip("Orphan .meta files (asset deleted outside the editor):\n%s", c.assets.OrphanMetas()[0].c_str());
}

void ProjectPanel::OnGui(EditorContext& c) {
    if (!ImGui::Begin(m_title, &open)) { ImGui::End(); return; }
    ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
    c.projectPanelRect = {wp.x, wp.y, wp.x + ws.x, wp.y + ws.y};
    if (!c.hasProject) { c.selectedAssetPath.clear(); ImGui::TextDisabled("No project open."); ImGui::End(); return; }
    EnsureObjectLibrary(c);
    if (!c.assets.FindByPath(c.currentFolder)) c.currentFolder = "Assets";
    m_selected.erase(std::remove_if(m_selected.begin(), m_selected.end(), [&](const std::string& p) { return !c.assets.FindByPath(p); }), m_selected.end());
    if (!c.selectedAssetPath.empty() && !c.assets.FindByPath(c.selectedAssetPath)) c.selectedAssetPath.clear();

    float barH = ImGui::GetFrameHeightWithSpacing() + 6;
    if (ImGui::BeginTable("##pcols", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_NoSavedSettings)) {
        ImGui::TableSetupColumn("tree", ImGuiTableColumnFlags_WidthFixed, std::min(ImGui::GetFontSize() * 12.5f, ImGui::GetWindowWidth() * 0.3f));
        ImGui::TableSetupColumn("content", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableNextRow(); ImGui::TableSetColumnIndex(0);
        ImGui::BeginChild("##tree", ImVec2(0, -barH), ImGuiChildFlags_None, ImGuiWindowFlags_None);
        ImGui::SetNextItemOpen(true, ImGuiCond_Once);
        if (ImGui::TreeNodeEx("Favorites", ImGuiTreeNodeFlags_SpanFullWidth)) {
            for (size_t i = 0; i < m_favorites.size(); ++i) {
                if (!c.assets.FindByPath(m_favorites[i])) continue;
                ImGui::PushID((int)i);
                if (ImGui::Selectable(LastSegment(m_favorites[i]).c_str(), c.currentFolder == m_favorites[i] && !m_search[0])) { c.currentFolder = m_favorites[i]; m_search[0] = 0; }
                if (ImGui::BeginPopupContextItem()) { if (ImGui::MenuItem("Remove from Favorites")) { m_favorites.erase(m_favorites.begin() + i); ImGui::EndPopup(); ImGui::PopID(); break; } ImGui::EndPopup(); }
                ImGui::PopID();
            }
            if (m_favorites.empty()) ImGui::TextDisabled("(right-click a folder)");
            ImGui::TreePop();
        }
        DrawFolderTree(c, "Assets", true);
        DrawFolderTree(c, "Packages", false);
        if (m_search[0]) { ImGui::Separator(); ImGui::Selectable("Search Results", true); }
        ImGui::EndChild();
        ImGui::TableSetColumnIndex(1);
        ImGui::BeginChild("##content", ImVec2(0, -barH), ImGuiChildFlags_None, ImGuiWindowFlags_None);
        DrawContent(c);
        ImGui::EndChild();
        ImGui::EndTable();
    }
    DrawBottomBar(c);

    if (!m_deleteTarget.empty()) { ImGui::OpenPopup("Delete asset?"); }
    if (ImGui::BeginPopupModal("Delete asset?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Delete '%s'?\nThis removes the file (and its .meta) from disk and cannot be undone.", m_deleteTarget.c_str());
        if (ImGui::Button("Delete", ImVec2(110, 0))) { auto r = c.assets.Delete(m_deleteTarget); if (!r) SZ_ERROR("Project", "Delete failed: {}", r.error()); m_selected.clear(); c.selectedAssetPath.clear(); m_deleteTarget.clear(); ImGui::CloseCurrentPopup(); }
        ImGui::SameLine(); if (ImGui::Button("Cancel", ImVec2(110, 0))) { m_deleteTarget.clear(); ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    }
    ImGui::End();
}
} // namespace sz::editor
