#include "Scene/MaterialAsset.hpp"

#include <windows.h>
#include <fstream>
#include <iomanip>
#include <stdexcept>

namespace MyEngine
{

bool ReadMaterialAsset(MaterialAsset& material)
{
    std::ifstream in(material.File);
    if (!in) return false;
    MaterialAsset value;
    value.File = material.File;
    // Procedural/imported properties that the .mat format does not store are
    // carried over from the caller (BMW mesh sections set these before loading
    // their slot material).  The file still wins whenever it has a value.
    value.AlbedoLayer = material.AlbedoLayer;
    value.Lens = material.Lens;
    value.Shell = material.Shell;
    value.TwoSided = material.TwoSided;
    std::string format;
    in >> format >> std::quoted(value.Name)
       >> value.Color.x >> value.Color.y >> value.Color.z
       >> value.Roughness >> value.Metallic >> value.Opacity
       >> value.Emission.x >> value.Emission.y >> value.Emission.z
       >> value.ClearCoat >> value.CoatRoughness >> value.Asphalt
       >> value.Wetness >> value.TextureScale >> value.UseAlbedo
       >> value.UVTransform.x >> value.UVTransform.y >> value.UVTransform.z >> value.UVTransform.w;
    if (!in || (format != "MYENGINE_MATERIAL_1" && format != "MYENGINE_MATERIAL_2" && format != "MYENGINE_MATERIAL_3") || value.Name.empty() || value.Name.size() > 127)
        return false;
    unsigned layer{};
    if (in >> layer) value.AlbedoLayer = layer;
    in >> value.AlphaCutoff >> value.LeafTransmission >> value.RoughnessChannel >> value.OcclusionChannel;
    value.VertexCoverage = false;
    if (format == "MYENGINE_MATERIAL_2" || format == "MYENGINE_MATERIAL_3") {
        if (!(in >> value.TwoSided >> value.VertexCoverage)) return false;
    }
    if (format == "MYENGINE_MATERIAL_2" || format == "MYENGINE_MATERIAL_3") {
        in >> std::quoted(value.surfacePack) >> value.packSlot >> value.packSize >> value.normalStrength >> value.roughnessContrast >> value.roughnessFloor;
        if (!in) return false;
    }
    if (format == "MYENGINE_MATERIAL_3" &&
        !(in >> std::quoted(value.albedoTexture) >> std::quoted(value.normalTexture)
             >> std::quoted(value.roughnessTexture) >> std::quoted(value.metallicTexture)
             >> std::quoted(value.occlusionTexture))) return false;
    if (format == "MYENGINE_MATERIAL_3") in >> value.rustAmount;
    std::string extension;
    if (in >> extension && extension == "FILAMENT_PBR_1") {
        if (!(in >> value.Reflectance >> value.AmbientOcclusion >> value.EmissiveIntensity
                 >> value.Anisotropy >> value.AnisotropyRotation >> value.DetailScale
                 >> value.DetailAlbedoStrength >> value.DetailNormalStrength >> value.CoatNormalStrength
                 >> std::quoted(value.coatNormalTexture) >> std::quoted(value.detailNormalTexture)
                 >> std::quoted(value.detailAlbedoTexture))) return false;
    }
    material = std::move(value);
    return true;
}

void SaveMaterialAsset(const MaterialAsset& material)
{
    if (material.File.has_parent_path())
        std::filesystem::create_directories(material.File.parent_path());
    auto pending = material.File;
    pending += L".tmp";
    std::ofstream out(pending);
    out << std::setprecision(9) << "MYENGINE_MATERIAL_3\n" << std::quoted(material.Name) << '\n'
        << material.Color.x << ' ' << material.Color.y << ' ' << material.Color.z << '\n'
        << material.Roughness << ' ' << material.Metallic << ' ' << material.Opacity << '\n'
        << material.Emission.x << ' ' << material.Emission.y << ' ' << material.Emission.z << '\n'
        << material.ClearCoat << ' ' << material.CoatRoughness << ' ' << material.Asphalt << '\n'
        << material.Wetness << ' ' << material.TextureScale << ' ' << material.UseAlbedo << '\n'
        << material.UVTransform.x << ' ' << material.UVTransform.y << ' '
        << material.UVTransform.z << ' ' << material.UVTransform.w << '\n'
        << material.AlbedoLayer << '\n' << material.AlphaCutoff << ' ' << material.LeafTransmission << ' ' << material.RoughnessChannel << ' ' << material.OcclusionChannel << '\n'
        << material.TwoSided << ' ' << material.VertexCoverage << '\n';
    out << std::quoted(material.surfacePack) << ' ' << material.packSlot << ' ' << material.packSize << ' ' << material.normalStrength << ' ' << material.roughnessContrast << ' ' << material.roughnessFloor << '\n';
    out << std::quoted(material.albedoTexture) << ' ' << std::quoted(material.normalTexture) << ' '
        << std::quoted(material.roughnessTexture) << ' ' << std::quoted(material.metallicTexture) << ' '
        << std::quoted(material.occlusionTexture) << '\n' << material.rustAmount << '\n';
    out << "FILAMENT_PBR_1\n" << material.Reflectance << ' ' << material.AmbientOcclusion << ' '
        << material.EmissiveIntensity << ' ' << material.Anisotropy << ' ' << material.AnisotropyRotation << ' '
        << material.DetailScale << ' ' << material.DetailAlbedoStrength << ' ' << material.DetailNormalStrength << ' '
        << material.CoatNormalStrength << '\n' << std::quoted(material.coatNormalTexture) << ' '
        << std::quoted(material.detailNormalTexture) << ' ' << std::quoted(material.detailAlbedoTexture) << '\n';
    out.close();
    if (!out || !MoveFileExW(pending.c_str(), material.File.c_str(), MOVEFILE_REPLACE_EXISTING))
        throw std::runtime_error("Could not save material file.");
}

}
