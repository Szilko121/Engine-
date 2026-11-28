#ifdef _WIN32
#include "TestFramework.h"
#include "SzRenderer/SceneRenderer.h"
#include "../../src/Scene/MaterialAsset.hpp"
#include "../../src/Scene/Scene.hpp"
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
    a.Color={.85f,.12f,.33f};
    a.Reflectance=.7f; a.AmbientOcclusion=.4f; a.EmissiveIntensity=12;
    a.Anisotropy=-.65f; a.AnisotropyRotation=1.4f;
    a.DetailScale=8; a.DetailAlbedoStrength=.3f; a.DetailNormalStrength=.7f;
    a.CoatNormalStrength=.6f;
    a.coatNormalTexture="coat.png";a.detailNormalTexture="normal.png";a.detailAlbedoTexture="detail.png";
    MyEngine::SaveMaterialAsset(a);
    MyEngine::MaterialAsset b; b.File=a.File;
    CHECK(MyEngine::ReadMaterialAsset(b));
    CHECK(std::abs(b.Color.x-a.Color.x)<.00001f);
    CHECK(std::abs(b.Color.y-a.Color.y)<.00001f);
    CHECK(std::abs(b.Color.z-a.Color.z)<.00001f);
    CHECK(std::abs(b.Reflectance-a.Reflectance)<.00001f);
    CHECK(std::abs(b.Anisotropy-a.Anisotropy)<.00001f);
    CHECK(b.coatNormalTexture==a.coatNormalTexture);
    CHECK(b.detailAlbedoTexture==a.detailAlbedoTexture);
    CHECK(b.EmissiveIntensity==12);
    std::filesystem::remove(a.File);
}

SZ_TEST(Filament_BMWPaintSlotResolution) {
    using Renderer = sz::SceneRenderer;
    const std::vector<Renderer::BMWSlot> slots{
        {1,"Blue Paint","Assets/Materials/Daylight Blue Paint.mat",7,true},
        {1,"Chrome","Assets/Materials/BMW/Chrome.mat",8,false},
        {2,"Glass","Assets/Materials/BMW/Glass.mat",9,false}
    };
    const auto showcase = Renderer::ApplyBMWPaintOverride(slots,"BMW 2002 - Palm Showcase","");
    CHECK(showcase[0].path=="Assets/Materials/BMW Palm Showcase/Ivory BMW Paint.mat");
    CHECK(showcase[0].material==-1);
    CHECK(showcase[1].path==slots[1].path);
    CHECK(showcase[1].material==8);
    CHECK(showcase[2].material==9);
    const auto custom = Renderer::ApplyBMWPaintOverride(slots,"BMW 2002 - Palm Showcase","Assets/Materials/Red.mat");
    CHECK(custom[0].path=="Assets/Materials/Red.mat");
    CHECK(custom[0].material==-1);
    CHECK(custom[1].material==8);
    const auto daylight = Renderer::ApplyBMWPaintOverride(slots,"BMW Daylight","");
    CHECK(daylight[0].path==slots[0].path);
    CHECK(daylight[0].material==7);
    const auto cinematic = Renderer::ApplyBMWPaintOverride(slots,"Cinematic Car Test","");
    CHECK(cinematic[0].path==showcase[0].path);
}
SZ_TEST(Filament_MaterialSlotsDoNotRepaintChrome) {
    MyEngine::Entity entity;
    entity.Material=10;
    entity.MaterialSlots={11,-1,13,99};
    CHECK(entity.ResolveMaterialSlot(0,1,20)==11);
    CHECK(entity.ResolveMaterialSlot(1,2,20)==2);
    CHECK(entity.ResolveMaterialSlot(2,3,20)==13);
    CHECK(entity.ResolveMaterialSlot(3,4,20)==4);
    CHECK(entity.ResolveMaterialSlot(4,5,20)==5);
    entity.MaterialSlots.clear();
    CHECK(entity.ResolveMaterialSlot(0,1,20)==10);
    entity.Material=99;
    CHECK(entity.ResolveMaterialSlot(0,1,20)==1);
    entity.Material=-1;
    CHECK(entity.ResolveMaterialSlot(0,1,20)==1);
}
#endif
