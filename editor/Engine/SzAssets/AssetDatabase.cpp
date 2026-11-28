#include "SzAssets/AssetDatabase.h"
#include "SzCore/Json.h"
#include <algorithm>
#include <chrono>
#include <format>
#include <iomanip>
#include <sstream>

namespace sz {
const char* AssetTypeName(AssetType t) {
    switch (t) {
    case AssetType::Folder: return "Folder"; case AssetType::Scene: return "Scene"; case AssetType::Prefab: return "Prefab";
    case AssetType::Material: return "Material"; case AssetType::Texture: return "Texture"; case AssetType::Model: return "Model";
    case AssetType::Audio: return "Audio"; case AssetType::Shader: return "Shader"; case AssetType::Script: return "Script";
    default: return "Unknown";
    }
}
AssetType AssetTypeFromExtension(std::string_view e) {
    if (e == ".szscene") return AssetType::Scene;
    if (e == ".szprefab") return AssetType::Prefab;
    if (e == ".szmat") return AssetType::Material;
    if (e == ".png" || e == ".jpg" || e == ".jpeg" || e == ".bmp" || e == ".tif" || e == ".tiff" || e == ".gif" ||
        e == ".tga" || e == ".hdr" || e == ".exr" || e == ".dds" || e == ".ktx2" || e == ".sztex" || e == ".bgra" || e == ".mips" || e == ".rgbe") return AssetType::Texture;
    if (e == ".glb" || e == ".gltf" || e == ".fbx" || e == ".obj" || e == ".szmesh" || e == ".meshpack") return AssetType::Model;
    if (e == ".mat") return AssetType::Material;
    if (e == ".wav" || e == ".ogg") return AssetType::Audio;
    if (e == ".hlsl" || e == ".hlsli" || e == ".szshader") return AssetType::Shader;
    if (e == ".szscript" || e == ".cs" || e == ".cpp" || e == ".h") return AssetType::Script;
    return AssetType::Unknown;
}
bool AssetDatabase::IsValidName(std::string_view n) {
    return !n.empty() && n != "." && n != ".." && n.find_first_of("<>:\"/\\|?*") == std::string_view::npos && n.back() != '.' && n.back() != ' ';
}

namespace {
std::string RelOf(const fs::path& root, const fs::path& abs) { return PathToUtf8(abs.lexically_relative(root)); }
fs::path MetaOf(const fs::path& p) { fs::path m = p; m += ".meta"; return m; }
Result<void> WriteMeta(const fs::path& assetAbs, const Guid& g, AssetType t) {
    Json j = Json::MakeObject();
    j.Set("format", "szmeta"); j.Set("version", kMetaFormatVersion); j.Set("guid", g.ToString()); j.Set("type", AssetTypeName(t));
    return WriteTextFileAtomic(MetaOf(assetAbs), j.Dump(2));
}
std::string ParentOf(const std::string& rel) { size_t p = rel.rfind('/'); return p == std::string::npos ? std::string() : rel.substr(0, p); }
}

Result<void> AssetDatabase::Open(const fs::path& root) {
    std::error_code ec;
    if (!fs::is_directory(root, ec)) return Error{"Project folder does not exist: " + PathToUtf8(root)};
    m_root = root;
    fs::create_directories(m_root / "Assets", ec); fs::create_directories(m_root / "Packages", ec);
    return Refresh();
}

Result<void> AssetDatabase::Refresh(std::vector<std::string>* warn) {
    auto w = [&](std::string m) { if (warn) warn->push_back(std::move(m)); };
    m_byPath.clear(); m_byGuid.clear(); m_orphans.clear();
    std::error_code ec;
    for (const char* top : {"Assets", "Packages"}) {
        fs::path base = m_root / top;
        AssetEntry rootEntry; rootEntry.path = top; rootEntry.name = top; rootEntry.type = AssetType::Folder; rootEntry.isFolder = true;
        m_byPath[rootEntry.path] = rootEntry;      // top folders carry no meta
        for (fs::recursive_directory_iterator it(base, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
            if (ec) break;
            const fs::path& abs = it->path();
            std::string fname = PathToUtf8(abs.filename());
            if (fname.empty() || fname[0] == '.') { if (it->is_directory(ec)) it.disable_recursion_pending(); continue; }
            if (abs.extension() == ".meta") {
                fs::path asset = abs; asset.replace_extension();
                if (!fs::exists(asset, ec)) m_orphans.push_back(RelOf(m_root, abs));
                continue;
            }
            if (abs.extension() == ".tmp") continue;
            AssetEntry e; e.path = RelOf(m_root, abs); e.name = fname; e.isFolder = it->is_directory(ec);
            e.type = e.isFolder ? AssetType::Folder : AssetTypeFromExtension(ToLowerAscii(PathToUtf8(abs.extension())));
            if (!e.isFolder) {
                e.size = (u64)fs::file_size(abs, ec);
                auto ft = fs::last_write_time(abs, ec);
                e.modifiedUnix = std::chrono::duration_cast<std::chrono::seconds>(ft.time_since_epoch()).count();
            }
            bool needWrite = false; Guid g;
            auto text = ReadTextFile(MetaOf(abs));
            if (!text) needWrite = true;
            else {
                auto j = Json::Parse(text.value());
                auto parsed = j ? Guid::Parse(j.value().Get("guid").AsString()) : std::nullopt;
                if (!parsed) { w(std::format("Corrupt .meta for '{}': new GUID assigned (references to the old GUID are lost)", e.path)); needWrite = true; }
                else g = *parsed;
            }
            if (!needWrite && m_byGuid.count(g)) { w(std::format("Duplicate GUID on '{}' (copied with its .meta?): new GUID assigned", e.path)); needWrite = true; }
            if (needWrite) { g = Guid::New(); if (auto r = WriteMeta(abs, g, e.type); !r) w(r.error()); }
            e.guid = g;
            m_byGuid[g] = e.path;
            m_byPath[e.path] = std::move(e);
        }
    }
    return {};
}

const AssetEntry* AssetDatabase::FindByGuid(const Guid& g) const { auto it = m_byGuid.find(g); return it == m_byGuid.end() ? nullptr : FindByPath(it->second); }
const AssetEntry* AssetDatabase::FindByPath(const std::string& rel) const { auto it = m_byPath.find(rel); return it == m_byPath.end() ? nullptr : &it->second; }

std::vector<const AssetEntry*> AssetDatabase::ListFolder(const std::string& rel) const {
    std::vector<const AssetEntry*> v;
    for (auto& [p, e] : m_byPath) if (p != rel && ParentOf(p) == rel) v.push_back(&e);
    std::sort(v.begin(), v.end(), [](auto* a, auto* b) { if (a->isFolder != b->isFolder) return a->isFolder; return ToLowerAscii(a->name) < ToLowerAscii(b->name); });
    return v;
}
std::vector<std::string> AssetDatabase::SubFolders(const std::string& rel) const {
    std::vector<std::string> v;
    for (auto* e : ListFolder(rel)) if (e->isFolder) v.push_back(e->path);
    return v;
}
std::vector<const AssetEntry*> AssetDatabase::Search(std::string_view q) const {
    std::vector<const AssetEntry*> v; std::string lq = ToLowerAscii(q);
    for (auto& [p, e] : m_byPath) if (p.find('/') != std::string::npos && ToLowerAscii(e.name).find(lq) != std::string::npos) v.push_back(&e);
    return v;
}

std::string AssetDatabase::UniqueRel(const std::string& folder, const std::string& stem, const std::string& ext) const {
    for (int i = 0;; ++i) {
        std::string n = i == 0 ? stem + ext : std::format("{} {}{}", stem, i, ext);
        std::string rel = folder + "/" + n;
        std::error_code ec;
        if (!fs::exists(AbsPath(rel), ec)) return rel;
    }
}

static bool UnderEditableRoot(const std::string& rel) { return rel.rfind("Assets/", 0) == 0 || rel.rfind("Packages/", 0) == 0 || rel == "Assets"; }

Result<std::string> AssetDatabase::CreateFolder(const std::string& parent, const std::string& name) {
    if (!IsValidName(name) || !FindByPath(parent) || !FindByPath(parent)->isFolder) return Error{"Invalid folder name or parent"};
    std::string rel = UniqueRel(parent, name, "");
    std::error_code ec; fs::create_directory(AbsPath(rel), ec);
    if (ec) return Error{"Cannot create folder: " + ec.message()};
    Refresh(); return rel;
}

Result<std::string> AssetDatabase::CreateTextAsset(const std::string& parent, const std::string& base, const std::string& ext, std::string_view content) {
    if (!IsValidName(base) || !FindByPath(parent) || !FindByPath(parent)->isFolder) return Error{"Invalid asset name or parent folder"};
    std::string rel = UniqueRel(parent, base, ext);
    if (auto r = WriteTextFileAtomic(AbsPath(rel), content); !r) return Error{r.error()};
    Refresh(); return rel;
}

Result<std::string> AssetDatabase::CreateMaterial(const std::string& parent, const std::string& base) {
    std::ostringstream material;
    material << "MYENGINE_MATERIAL_1\n" << std::quoted(base) << '\n'
        << "0.20 0.34 0.62\n0.28 0.00 1.00\n0.00 0.00 0.00\n"
        << "0.00 0.18 0.00\n0.00 1.00 0\n1.00 1.00 0.00 0.00\n0\n";
    return CreateTextAsset(parent, base, ".mat", material.str());
}

Result<std::string> AssetDatabase::Rename(const std::string& rel, const std::string& newBase) {
    const AssetEntry* e = FindByPath(rel);
    if (!e || !UnderEditableRoot(rel) || rel == "Assets" || rel == "Packages") return Error{"Asset cannot be renamed"};
    if (!IsValidName(newBase)) return Error{"Invalid name"};
    std::string ext = e->isFolder ? "" : PathToUtf8(fs::path(PathFromUtf8(e->name)).extension());
    std::string dest = ParentOf(rel) + "/" + newBase + ext;
    if (dest == rel) return rel;
    std::error_code ec;
    if (fs::exists(AbsPath(dest), ec)) return Error{"An asset with that name already exists"};
    fs::rename(AbsPath(rel), AbsPath(dest), ec);
    if (ec) return Error{"Rename failed: " + ec.message()};
    if (fs::exists(MetaOf(AbsPath(rel)), ec)) fs::rename(MetaOf(AbsPath(rel)), MetaOf(AbsPath(dest)), ec);
    Refresh(); return dest;
}

Result<std::string> AssetDatabase::Move(const std::string& rel, const std::string& destFolder) {
    const AssetEntry* e = FindByPath(rel); const AssetEntry* d = FindByPath(destFolder);
    if (!e || !d || !d->isFolder || rel == "Assets" || rel == "Packages") return Error{"Invalid move"};
    if (destFolder == rel || destFolder.rfind(rel + "/", 0) == 0) return Error{"Cannot move a folder into itself"};
    std::string dest = destFolder + "/" + e->name;
    if (dest == rel) return rel;
    std::error_code ec;
    if (fs::exists(AbsPath(dest), ec)) return Error{"The destination already contains an asset with that name"};
    fs::rename(AbsPath(rel), AbsPath(dest), ec);
    if (ec) return Error{"Move failed: " + ec.message()};
    if (fs::exists(MetaOf(AbsPath(rel)), ec)) fs::rename(MetaOf(AbsPath(rel)), MetaOf(AbsPath(dest)), ec);
    Refresh(); return dest;
}

static void CopyNoMeta(const fs::path& from, const fs::path& to, std::error_code& ec) {
    if (fs::is_directory(from, ec)) {
        fs::create_directories(to, ec);
        for (auto& c : fs::directory_iterator(from, ec)) { if (c.path().extension() == ".meta") continue; CopyNoMeta(c.path(), to / c.path().filename(), ec); }
    } else fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);
}

Result<std::string> AssetDatabase::Duplicate(const std::string& rel) {
    const AssetEntry* e = FindByPath(rel);
    if (!e || rel == "Assets" || rel == "Packages") return Error{"Asset cannot be duplicated"};
    fs::path nm = PathFromUtf8(e->name);
    std::string dest = UniqueRel(ParentOf(rel), PathToUtf8(e->isFolder ? nm : nm.stem()), e->isFolder ? "" : PathToUtf8(nm.extension()));
    std::error_code ec; CopyNoMeta(AbsPath(rel), AbsPath(dest), ec);
    if (ec) return Error{"Duplicate failed: " + ec.message()};
    Refresh(); return dest;                                           // copy gets a fresh GUID (no .meta copied)
}

Result<std::string> AssetDatabase::Import(const fs::path& src, const std::string& destFolder) {
    std::error_code ec;
    if (!fs::exists(src, ec)) return Error{"Source does not exist: " + PathToUtf8(src)};
    const AssetEntry* d = FindByPath(destFolder);
    if (!d || !d->isFolder) return Error{"Invalid destination folder"};
    fs::path nm = src.filename();
    std::string dest = UniqueRel(destFolder, PathToUtf8(fs::is_directory(src, ec) ? nm : nm.stem()), fs::is_directory(src, ec) ? "" : PathToUtf8(nm.extension()));
    CopyNoMeta(src, AbsPath(dest), ec);
    if (ec) return Error{"Import failed: " + ec.message()};
    Refresh(); return dest;
}

Result<void> AssetDatabase::Delete(const std::string& rel) {
    if (!FindByPath(rel) || rel == "Assets" || rel == "Packages") return Error{"Asset cannot be deleted"};
    std::error_code ec;
    fs::remove_all(AbsPath(rel), ec);
    if (ec) return Error{"Delete failed: " + ec.message()};
    fs::remove(MetaOf(AbsPath(rel)), ec);
    Refresh(); return {};
}
} // namespace sz
