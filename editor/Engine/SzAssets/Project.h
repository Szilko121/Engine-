#pragma once
// <ProjectName>.szproj (JSON): {"format":"szproj","version":1,"name":...,"engineVersion":...}
// Layout: Assets/  Packages/  ProjectSettings/  Library/ (cache, safe to delete)
#include "SzCore/FileUtil.h"

namespace sz {
constexpr int kProjectFormatVersion = 1;
constexpr const char* kEngineVersion = "0.1.0";

struct ProjectInfo { std::string name; fs::path root; };
Result<ProjectInfo> CreateProject(const fs::path& directory, const std::string& name);
Result<ProjectInfo> LoadProject(const fs::path& directoryOrFile);   // directory containing exactly one .szproj, or the file
Result<void> SaveProject(const ProjectInfo& project);
} // namespace sz
