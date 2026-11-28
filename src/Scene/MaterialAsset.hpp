#pragma once

#include <filesystem>
#include <string>
#include <glm/glm.hpp>

namespace MyEngine
{

struct MaterialAsset
{
    std::string Name = "New Material";
    std::filesystem::path File;
    glm::vec3 Color{1.0f};
    glm::vec3 Emission{};
    glm::vec4 UVTransform{1.0f, 1.0f, 0.0f, 0.0f};
    unsigned AlbedoLayer = 0;
    float Roughness = 0.55f;
    float Metallic = 0.0f;
    float Opacity = 1.0f;
    float ClearCoat = 0.0f;
    float CoatRoughness = 0.16f;
    float Wetness = 0.0f;
    float TextureScale = 1.35f;
    bool Asphalt = false;
    bool UseAlbedo = true;
    float AlphaCutoff = 0.3333f;
    float LeafTransmission = 0.0f;
    int RoughnessChannel = 0, OcclusionChannel = 0;
    bool TwoSided = false;
    bool VertexCoverage = false;
    std::string surfacePack;
    // Optional standalone image maps, stored relative to the material asset.
    // They override the corresponding channel in surfacePack when present.
    std::string albedoTexture;
    std::string normalTexture;
    std::string roughnessTexture;
    std::string metallicTexture;
    std::string occlusionTexture;
    int packSlot = 0, packSize = 4096;
    float normalStrength = 1, roughnessContrast = 1, roughnessFloor = 0.06f;
    float rustAmount = 0.0f;
    float Reflectance = 0.5f;
    float AmbientOcclusion = 1.0f;
    float EmissiveIntensity = 10000.0f; // cd/m2, preserving legacy pre-exposed emission
    float Anisotropy = 0.0f;
    float AnisotropyRotation = 0.0f;
    float DetailScale = 4.0f;
    float DetailAlbedoStrength = 1.0f;
    float DetailNormalStrength = 1.0f;
    float CoatNormalStrength = 1.0f;
    std::string coatNormalTexture, detailNormalTexture, detailAlbedoTexture;
    bool Lens = false;
    // Closed shell geometry (car body, chrome trim) renders its back faces so
    // panel gaps show the dark interior instead of the sky behind the mesh.
    bool Shell = false;
};

bool ReadMaterialAsset(MaterialAsset& material);
void SaveMaterialAsset(const MaterialAsset& material);

}
