#include "Editor/MaterialRegistry.hpp"
#include "Scene/MaterialAsset.hpp"

#include <algorithm>
#include <stdexcept>

namespace MyEngine
{

// ─────────────────────────────────────────────────────────────────────────────
// Built-in presets
// ─────────────────────────────────────────────────────────────────────────────
const std::vector<MaterialRegistry::Preset>& MaterialRegistry::GetPresets()
{
    static std::vector<Preset> s_Presets = []()
    {
        std::vector<Preset> p;

        // ── Default ────────────────────────────────────────────────────────
        {
            Preset pr;
            pr.Name = "Default";
            pr.Asset.Name        = "New Material";
            pr.Asset.Color       = {1.0f, 1.0f, 1.0f};
            pr.Asset.Roughness   = 0.55f;
            pr.Asset.Metallic    = 0.0f;
            pr.Asset.Opacity     = 1.0f;
            p.push_back(pr);
        }
        // ── Metal ──────────────────────────────────────────────────────────
        {
            Preset pr;
            pr.Name = "Metal";
            pr.Asset.Name        = "New Metal";
            pr.Asset.Color       = {0.72f, 0.72f, 0.72f};
            pr.Asset.Roughness   = 0.25f;
            pr.Asset.Metallic    = 1.0f;
            pr.Asset.ClearCoat   = 0.0f;
            pr.Asset.Opacity     = 1.0f;
            p.push_back(pr);
        }
        // ── Car Paint ──────────────────────────────────────────────────────
        {
            Preset pr;
            pr.Name = "Car Paint";
            pr.Asset.Name        = "New Car Paint";
            pr.Asset.Color       = {0.08f, 0.18f, 0.65f};
            pr.Asset.Roughness   = 0.08f;
            pr.Asset.Metallic    = 0.0f;
            pr.Asset.ClearCoat   = 1.0f;
            pr.Asset.CoatRoughness = 0.04f;
            pr.Asset.Opacity     = 1.0f;
            p.push_back(pr);
        }
        // ── Leaf ───────────────────────────────────────────────────────────
        {
            Preset pr;
            pr.Name = "Leaf";
            pr.Asset.Name            = "New Leaf";
            pr.Asset.Color           = {0.08f, 0.35f, 0.06f};
            pr.Asset.Roughness       = 0.65f;
            pr.Asset.Metallic        = 0.0f;
            pr.Asset.LeafTransmission = 0.4f;
            pr.Asset.AlphaCutoff     = 0.4f;
            pr.Asset.TwoSided        = true;
            pr.Asset.VertexCoverage  = true;
            pr.Asset.Opacity         = 1.0f;
            p.push_back(pr);
        }
        // ── Asphalt ────────────────────────────────────────────────────────
        {
            Preset pr;
            pr.Name = "Asphalt";
            pr.Asset.Name        = "New Asphalt";
            pr.Asset.Color       = {0.08f, 0.08f, 0.08f};
            pr.Asset.Roughness   = 0.85f;
            pr.Asset.Metallic    = 0.0f;
            pr.Asset.Asphalt     = true;
            pr.Asset.Wetness     = 0.0f;
            pr.Asset.TextureScale = 2.0f;
            p.push_back(pr);
        }
        // ── Glass / Lens ───────────────────────────────────────────────────
        {
            Preset pr;
            pr.Name = "Glass";
            pr.Asset.Name        = "New Glass";
            pr.Asset.Color       = {0.95f, 0.97f, 1.0f};
            pr.Asset.Roughness   = 0.02f;
            pr.Asset.Metallic    = 0.0f;
            pr.Asset.Opacity     = 0.15f;
            pr.Asset.ClearCoat   = 1.0f;
            pr.Asset.CoatRoughness = 0.0f;
            pr.Asset.Lens        = true;
            p.push_back(pr);
        }
        // ── Emissive ───────────────────────────────────────────────────────
        {
            Preset pr;
            pr.Name = "Emissive";
            pr.Asset.Name        = "New Emissive";
            pr.Asset.Color       = {1.0f, 0.6f, 0.1f};
            pr.Asset.Roughness   = 0.5f;
            pr.Asset.Metallic    = 0.0f;
            pr.Asset.Emission    = {4.0f, 2.4f, 0.4f};
            p.push_back(pr);
        }
        // ── Skin ───────────────────────────────────────────────────────────
        {
            Preset pr;
            pr.Name = "Skin";
            pr.Asset.Name              = "New Skin";
            pr.Asset.Color             = {0.78f, 0.56f, 0.46f};
            pr.Asset.Roughness         = 0.72f;
            pr.Asset.Metallic          = 0.0f;
            pr.Asset.LeafTransmission  = 0.12f; // sub-surface proxy
            p.push_back(pr);
        }
        // ── Wood ───────────────────────────────────────────────────────────
        {
            Preset pr;
            pr.Name = "Wood";
            pr.Asset.Name        = "New Wood";
            pr.Asset.Color       = {0.42f, 0.26f, 0.12f};
            pr.Asset.Roughness   = 0.78f;
            pr.Asset.Metallic    = 0.0f;
            pr.Asset.TextureScale = 1.0f;
            p.push_back(pr);
        }
        // ── Concrete ───────────────────────────────────────────────────────
        {
            Preset pr;
            pr.Name = "Concrete";
            pr.Asset.Name        = "New Concrete";
            pr.Asset.Color       = {0.55f, 0.53f, 0.50f};
            pr.Asset.Roughness   = 0.90f;
            pr.Asset.Metallic    = 0.0f;
            pr.Asset.TextureScale = 1.6f;
            p.push_back(pr);
        }

        return p;
    }();

    return s_Presets;
}

// ─────────────────────────────────────────────────────────────────────────────
// Singleton
// ─────────────────────────────────────────────────────────────────────────────
MaterialRegistry& MaterialRegistry::Get()
{
    static MaterialRegistry s_Instance;
    return s_Instance;
}

// ─────────────────────────────────────────────────────────────────────────────
// Refresh
// ─────────────────────────────────────────────────────────────────────────────
void MaterialRegistry::Refresh(const std::filesystem::path& assetsRoot)
{
    m_Entries.clear();
    m_NextId = 0;

    std::filesystem::path matDir = assetsRoot / "Materials";
    if (!std::filesystem::exists(matDir))
        return;

    for (auto& p : std::filesystem::recursive_directory_iterator(matDir))
    {
        if (p.is_regular_file() && p.path().extension() == ".mat")
            LoadEntry(p.path());
    }
}

void MaterialRegistry::LoadEntry(const std::filesystem::path& file)
{
    MaterialEntry entry;
    entry.Id          = m_NextId++;
    entry.Asset.File  = file;
    entry.Asset.Name  = file.stem().string();

    if (!ReadMaterialAsset(entry.Asset))
    {
        // If the file is unreadable or empty use defaults – still register it
        entry.Asset.Name = file.stem().string();
    }

    m_Entries.push_back(std::move(entry));
}

// ─────────────────────────────────────────────────────────────────────────────
// Accessors
// ─────────────────────────────────────────────────────────────────────────────
MaterialEntry* MaterialRegistry::EntryAt(int id)
{
    if (id < 0 || id >= static_cast<int>(m_Entries.size()))
        return nullptr;
    for (auto& e : m_Entries)
        if (e.Id == id) return &e;
    return nullptr;
}

int MaterialRegistry::FindByName(const std::string& name) const
{
    for (auto& e : m_Entries)
        if (e.Asset.Name == name) return e.Id;
    return -1;
}

int MaterialRegistry::FindByPath(const std::filesystem::path& path) const
{
    for (auto& e : m_Entries)
        if (e.Asset.File == path) return e.Id;
    return -1;
}

// ─────────────────────────────────────────────────────────────────────────────
// Creation
// ─────────────────────────────────────────────────────────────────────────────
int MaterialRegistry::CreateNew(const std::string& name,
                                const std::filesystem::path& folder)
{
    std::filesystem::path dir = std::filesystem::path("assets") / "Materials";
    if (!folder.empty()) dir /= folder;

    std::filesystem::create_directories(dir);

    // Unique stem
    std::filesystem::path stem = name;
    std::filesystem::path file = dir / (stem.string() + ".mat");
    int suffix = 1;
    while (std::filesystem::exists(file))
        file = dir / (name + " " + std::to_string(suffix++) + ".mat");

    MaterialEntry entry;
    entry.Id          = m_NextId++;
    entry.Asset.Name  = file.stem().string();
    entry.Asset.File  = file;
    entry.Dirty       = false;

    SaveMaterialAsset(entry.Asset);

    m_Entries.push_back(entry);
    return entry.Id;
}

int MaterialRegistry::CreateFromPreset(const std::string& presetName,
                                       const std::filesystem::path& folder)
{
    for (auto& pr : GetPresets())
    {
        if (pr.Name == presetName)
        {
            int id = CreateNew(pr.Asset.Name, folder);
            if (auto* e = EntryAt(id))
            {
                std::filesystem::path savedFile = e->Asset.File;
                e->Asset       = pr.Asset;
                e->Asset.File  = savedFile;
                e->Asset.Name  = savedFile.stem().string();
                SaveMaterialAsset(e->Asset);
                e->Dirty = false;
            }
            return id;
        }
    }
    // Preset not found – create default
    return CreateNew("New Material", folder);
}

// ─────────────────────────────────────────────────────────────────────────────
// Saving
// ─────────────────────────────────────────────────────────────────────────────
void MaterialRegistry::Save(int id)
{
    if (auto* e = EntryAt(id))
    {
        SaveMaterialAsset(e->Asset);
        e->Dirty = false;
    }
}

void MaterialRegistry::SaveAll()
{
    for (auto& e : m_Entries)
    {
        if (e.Dirty)
        {
            SaveMaterialAsset(e.Asset);
            e.Dirty = false;
        }
    }
}

} // namespace MyEngine
