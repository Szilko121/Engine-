#pragma once
#include "SzEditor/EditorContext.h"
#include <unordered_map>

namespace sz::editor {
class InspectorPanel : public Panel {
public:
    InspectorPanel() : Panel("Inspector") {}
    void OnGui(EditorContext& c) override;
private:
    struct MaterialAssetState {
        std::string name;
        float color[3]{0.2f, 0.34f, 0.62f};
        float roughness = 0.28f, metallic = 0.0f, opacity = 1.0f;
        float emission[3]{};
        float clearCoat = 0.0f, coatRoughness = 0.18f, asphalt = 0.0f;
        float wetness = 0.0f, textureScale = 1.0f, useAlbedo = 1.0f;
        float uv[4]{1.0f, 1.0f, 0.0f, 0.0f};
        float alphaCutoff = 0.3333f, leafTransmission = 0.0f;
        int roughnessChannel = 0, occlusionChannel = 0;
        std::string surfacePack;
        std::string albedoTexture, normalTexture, roughnessTexture, metallicTexture, occlusionTexture;
        int packSlot = 0, packSize = 4096;
        float normalStrength = 1, roughnessContrast = 1, roughnessFloor = 0.06f;
        float rustAmount = 0.0f;
        float Reflectance=.5f, AmbientOcclusion=1, EmissiveIntensity=10000, Anisotropy=0, AnisotropyRotation=0;
        float DetailScale=4, DetailAlbedoStrength=1, DetailNormalStrength=1, CoatNormalStrength=1;
        std::string coatNormalTexture, detailNormalTexture, detailAlbedoTexture;
        unsigned albedoLayer = 0;
        bool twoSided = false, vertexCoverage = false;
    };
    void DrawMaterialAsset(EditorContext& c, const AssetEntry& asset);
    bool LoadMaterialAsset(const fs::path& path, MaterialAssetState& state);
    bool SaveMaterialAsset(const fs::path& path, const MaterialAssetState& state);
    void DrawTextureSlot(EditorContext& c, const char* label, std::string& texturePath, bool packedSurface = false);
    MyEngine::MaterialAsset ToRuntimeMaterial(const fs::path& file) const;
    void DrawHeader(EditorContext& c, GameObject* o);
    void DrawComponent(EditorContext& c, GameObject* o, int index);
    void DrawProperty(EditorContext& c, GameObject* o, int compIndex, Component& comp, const PropertyInfo& p);
    void DrawAddComponent(EditorContext& c, GameObject* o);
    char m_nameBuf[256] = {};
    u64 m_nameFor = 0;
    char m_componentSearch[64] = {};
    std::string m_materialPath, m_materialError;
    MaterialAssetState m_material;
    float m_previewYaw=0, m_previewPitch=.2f;
    bool m_materialLoaded = false, m_materialDirty = false;
    std::unordered_map<std::string, MaterialAssetState> m_materialDrafts;
};
} // namespace sz::editor
