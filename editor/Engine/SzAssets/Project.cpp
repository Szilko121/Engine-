#include "SzAssets/Project.h"
#include "SzCore/Json.h"
#include <format>

namespace sz {
static Result<void> WriteProjectFile(const ProjectInfo& p) {
    Json j = Json::MakeObject();
    j.Set("format", "szproj"); j.Set("version", kProjectFormatVersion); j.Set("name", p.name); j.Set("engineVersion", kEngineVersion);
    return WriteTextFileAtomic(p.root / PathFromUtf8(p.name + ".szproj"), j.Dump(2));
}

Result<ProjectInfo> CreateProject(const fs::path& dir, const std::string& name) {
    if (name.empty() || name.find_first_of("<>:\"/\\|?*") != std::string::npos) return Error{"Invalid project name"};
    std::error_code ec;
    for (const char* sub : {"Assets", "Assets/Scenes", "Assets/Models", "Assets/Materials", "Assets/Textures",
             "Assets/Shaders", "Assets/Environment", "Assets/Prefabs", "Packages", "ProjectSettings", "Library"}) {
        fs::create_directories(dir / sub, ec);
        if (ec) return Error{std::format("Cannot create '{}': {}", sub, ec.message())};
    }
    ProjectInfo p{name, dir};
    if (auto r = WriteProjectFile(p); !r) return Error{r.error()};
    return p;
}

Result<ProjectInfo> LoadProject(const fs::path& input) {
    std::error_code ec;
    fs::path file = input;
    if (fs::is_directory(input, ec)) {
        std::vector<fs::path> found;
        for (auto& e : fs::directory_iterator(input, ec)) if (e.is_regular_file() && e.path().extension() == ".szproj") found.push_back(e.path());
        if (found.empty()) return Error{"No .szproj file in " + PathToUtf8(input)};
        if (found.size() > 1) return Error{"Multiple .szproj files in " + PathToUtf8(input)};
        file = found[0];
    }
    auto text = ReadTextFile(file);
    if (!text) return Error{text.error()};
    auto j = Json::Parse(text.value());
    if (!j) return Error{PathToUtf8(file) + ": " + j.error()};
    if (j.value().Get("format").AsString() != "szproj") return Error{"Not a .szproj file"};
    int ver = j.value().Get("version").AsInt(0);
    if (ver < 1 || ver > kProjectFormatVersion) return Error{std::format("Unsupported project version {}", ver)};
    ProjectInfo p{j.value().Get("name").AsString(), file.parent_path()};
    if (p.name.empty()) p.name = PathToUtf8(file.stem());
    for (const char* sub : {"Assets", "Packages"}) fs::create_directories(p.root / sub, ec);
    return p;
}

Result<void> SaveProject(const ProjectInfo& p) { return WriteProjectFile(p); }
} // namespace sz
