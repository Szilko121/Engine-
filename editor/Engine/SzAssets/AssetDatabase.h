#pragma once
// GUID-based asset database. Every file/folder under Assets/ and Packages/ has a "<name>.meta" sidecar
// (JSON: format, version, guid). Rename/move keep the sidecar next to the asset, so the GUID - and every
// reference to it - survives. Paths are project-relative, UTF-8, '/'-separated ("Assets/Scenes/Main.szscene").
#include "SzCore/FileUtil.h"
#include "SzCore/Guid.h"
#include <map>
#include <unordered_map>

namespace sz {
constexpr int kMetaFormatVersion = 1;
enum class AssetType { Folder, Scene, Prefab, Material, Texture, Model, Audio, Shader, Script, Unknown };
const char* AssetTypeName(AssetType t);
AssetType AssetTypeFromExtension(std::string_view lowerExt);

struct AssetEntry {
    Guid guid;
    std::string path, name;      // path relative to project root; name = file name with extension
    AssetType type = AssetType::Unknown;
    bool isFolder = false;
    u64 size = 0;
    i64 modifiedUnix = 0;
};

class AssetDatabase {
public:
    Result<void> Open(const fs::path& projectRoot);
    Result<void> Refresh(std::vector<std::string>* warnings = nullptr);   // rescans disk, creates/repairs .meta files
    const fs::path& Root() const { return m_root; }
    fs::path AbsPath(const std::string& rel) const { return m_root / PathFromUtf8(rel); }

    const AssetEntry* FindByGuid(const Guid& g) const;
    const AssetEntry* FindByPath(const std::string& rel) const;
    std::vector<const AssetEntry*> ListFolder(const std::string& rel) const;       // folders first, then by name
    std::vector<std::string> SubFolders(const std::string& rel) const;
    std::vector<const AssetEntry*> Search(std::string_view query) const;           // case-insensitive name match
    const std::vector<std::string>& OrphanMetas() const { return m_orphans; }      // .meta files without an asset ("missing assets")

    Result<std::string> CreateFolder(const std::string& parentRel, const std::string& name);
    Result<std::string> CreateTextAsset(const std::string& parentRel, const std::string& baseName, const std::string& ext, std::string_view content);
    Result<std::string> CreateMaterial(const std::string& parentRel, const std::string& baseName = "New Material");
    Result<std::string> Rename(const std::string& rel, const std::string& newBaseName);   // keeps the extension
    Result<std::string> Move(const std::string& rel, const std::string& destFolderRel);
    Result<std::string> Duplicate(const std::string& rel);
    Result<std::string> Import(const fs::path& externalPath, const std::string& destFolderRel);   // copy from outside the project
    Result<void> Delete(const std::string& rel);

    static bool IsValidName(std::string_view name);
private:
    std::string UniqueRel(const std::string& folderRel, const std::string& stem, const std::string& ext) const;
    fs::path m_root;
    std::map<std::string, AssetEntry> m_byPath;
    std::unordered_map<Guid, std::string, GuidHash> m_byGuid;
    std::vector<std::string> m_orphans;
};
} // namespace sz
