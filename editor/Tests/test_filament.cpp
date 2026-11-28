#ifdef _WIN32
#include "TestFramework.h"
#include "../../src/Scene/MaterialAsset.hpp"
#include "../../src/Renderer/DX12/PhysicalLighting.hpp"
#include <fstream>
#include <filesystem>

SZ_TEST(Filament_PhysicalExposureStops) {
    const float base=MyEngine::PhysicalExposureEV(8,.008f,100,0);
    CHECK(std::abs(MyEngine::PhysicalExposureEV(8,.008f,200,0)-base-1)<.0001f);
    CHECK(std::abs(MyEngine::PhysicalExposureEV(8,.016f,100,0)-base-1)<.0001f);
    CHECK(std::abs(MyEngine::PhysicalExposureEV(8,.008f,100,-2)-base+2)<.0001f);
    CHECK(std::isfinite(MyEngine::PhysicalExposureEV(0,0,0,0)));
}
SZ_TEST(Filament_MaterialExtensionRoundTrip) {
    MyEngine::MaterialAsset a;
    a.File=std::filesystem::current_path()/"filament-material-test.mat";
    a.Reflectance=.7f; a.AmbientOcclusion=.4f; a.EmissiveIntensity=12;
    a.Anisotropy=-.65f; a.AnisotropyRotation=1.4f;
    a.DetailScale=8; a.DetailAlbedoStrength=.3f; a.DetailNormalStrength=.7f;
    a.CoatNormalStrength=.6f;
    a.coatNormalTexture="coat.png";a.detailNormalTexture="normal.png";a.detailAlbedoTexture="detail.png";
    MyEngine::SaveMaterialAsset(a);
    MyEngine::MaterialAsset b; b.File=a.File;
    CHECK(MyEngine::ReadMaterialAsset(b));
    CHECK(std::abs(b.Reflectance-a.Reflectance)<.00001f);
    CHECK(std::abs(b.Anisotropy-a.Anisotropy)<.00001f);
    CHECK(b.coatNormalTexture==a.coatNormalTexture);
    CHECK(b.detailAlbedoTexture==a.detailAlbedoTexture);
    CHECK(b.EmissiveIntensity==12);
    std::filesystem::remove(a.File);
}

#endif
