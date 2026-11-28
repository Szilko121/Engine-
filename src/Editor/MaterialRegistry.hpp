#pragma once
/**
 * @file MaterialRegistry.hpp
 * @brief Global material asset registry – scans assets/Materials, 
 *        loads, caches, creates and saves MaterialAsset instances.
 *
 * Usage:
 *   auto& reg = MaterialRegistry::Get();
 *   reg.Refresh();                   // scan disk
 *   int id = reg.FindByName("Leaf"); // -1 if not found
 *   MaterialAsset& mat = reg.At(id);
 *   reg.Save(id);
 */

#include "Scene/MaterialAsset.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace MyEngine
{

struct MaterialEntry
{
    int             Id   = -1;
    MaterialAsset   Asset;
    bool            Dirty = false;   ///< unsaved changes
};

class MaterialRegistry
{
public:
    static MaterialRegistry& Get();

    // ---- lifecycle ------------------------------------------------
    /** Scan assetsRoot for *.mat files and load them all. */
    void Refresh(const std::filesystem::path& assetsRoot = "assets");

    // ---- accessors ------------------------------------------------
    std::vector<MaterialEntry>&       Entries()       { return m_Entries; }
    const std::vector<MaterialEntry>& Entries() const { return m_Entries; }

    /** Returns nullptr if id is out of range. */
    MaterialEntry* EntryAt(int id);

    int FindByName(const std::string& name) const;
    int FindByPath(const std::filesystem::path& path) const;

    // ---- mutation -------------------------------------------------
    /** Create a brand-new .mat file on disk and register it.
     *  @param folder  Relative folder inside assets/Materials  (e.g. "")
     *  @param name    Display name, also used as file stem
     *  @return new id (never -1 on success; throws on disk error)
     */
    int  CreateNew(const std::string& name,
                   const std::filesystem::path& folder = "");

    /** Create from one of the built-in presets. */
    int  CreateFromPreset(const std::string& presetName,
                          const std::filesystem::path& folder = "");

    /** Save a single material back to disk. */
    void Save(int id);

    /** Save all dirty entries. */
    void SaveAll();

    // ---- built-in presets -----------------------------------------
    struct Preset { std::string Name; MaterialAsset Asset; };
    static const std::vector<Preset>& GetPresets();

private:
    MaterialRegistry() = default;
    std::vector<MaterialEntry> m_Entries;
    int m_NextId = 0;

    void LoadEntry(const std::filesystem::path& file);
};

} // namespace MyEngine
